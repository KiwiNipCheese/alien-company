#pragma once
// Level overlays: a packaged level file as pieces of the installed file plus the bytes that are in neither (the appended model,
// rewritten tables). tools/character-assets/LevelOverlay.cs writes them; level_overlay.cpp answers AI.exe's reads from them, so
// a level package is ~11 MB instead of a second copy of the level (7 GB for the 13 levels).
//   "AIMPOVL1" | u64 bytes | u64 installedBytes | u32 pieces | u32 0 | pieces x { u64 at, u64 from, u32 length, u32 own } | own bytes
// Pieces are in file order without gaps. own = 1: `from` counts from the start of the own bytes, else from the installed file's.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace aimp::level_overlay {
constexpr uint32_t HeaderBytes=32,PieceBytes=24,MaxPieces=1u<<20;
struct Piece {uint64_t at=0,from=0;uint32_t length=0;bool own=false;};
struct Map {
    uint64_t bytes=0,installedBytes=0,ownStart=0;std::vector<Piece> pieces;
    // The header's piece count; 0: not an overlay.
    static uint32_t Count(const uint8_t* head,size_t size){
        uint32_t n=0,zero=1;if(size<HeaderBytes||std::memcmp(head,"AIMPOVL1",8))return 0;
        std::memcpy(&n,head+24,4);std::memcpy(&zero,head+28,4);return zero||n>MaxPieces?0:n;}
    // head: the header and all piece rows; overlayBytes: the whole overlay file's size.
    bool Parse(const uint8_t* head,size_t size,uint64_t overlayBytes){
        *this={};const uint32_t n=Count(head,size);if(!n||size<HeaderBytes+size_t(n)*PieceBytes)return false;
        Map m;std::memcpy(&m.bytes,head+8,8);std::memcpy(&m.installedBytes,head+16,8);m.ownStart=HeaderBytes+uint64_t(n)*PieceBytes;
        if(!m.bytes||m.bytes>(1ull<<31)||m.installedBytes>(1ull<<31)||overlayBytes<m.ownStart)return false;
        const uint64_t own=overlayBytes-m.ownStart;uint64_t next=0;m.pieces.resize(n);
        for(uint32_t i=0;i<n;++i){const uint8_t* at=head+HeaderBytes+size_t(i)*PieceBytes;auto& p=m.pieces[i];uint32_t kind=2;
            std::memcpy(&p.at,at,8);std::memcpy(&p.from,at+8,8);std::memcpy(&p.length,at+16,4);std::memcpy(&kind,at+20,4);
            const uint64_t limit=kind==1?own:m.installedBytes;
            if(kind>1||p.at!=next||!p.length||p.from>limit||p.length>limit-p.from)return false;
            p.own=kind==1;next+=p.length;}
        if(next!=m.bytes)return false;
        *this=std::move(m);return true;
    }
    // Up to `count` bytes at `at`, as a read of the whole file gives them. installed/own(offset, buffer, count) read exactly or fail.
    template<class Installed,class Own> bool Read(uint64_t at,uint8_t* to,uint32_t count,uint32_t& got,Installed installed,Own own) const {
        got=0;if(at>=bytes)return true;
        const uint32_t want=uint32_t((std::min<uint64_t>)(count,bytes-at));
        auto p=std::upper_bound(pieces.begin(),pieces.end(),at,[](uint64_t v,const Piece& x){return v<x.at;})-1;
        while(got<want){
            const uint64_t inside=at+got-p->at;const uint32_t n=uint32_t((std::min<uint64_t>)(want-got,p->length-inside));
            if(!(p->own?own(ownStart+p->from+inside,to+got,n):installed(p->from+inside,to+got,n)))return false;
            got+=n;++p;}
        return true;
    }
};
}

namespace aimp {
// Runtime (level_overlay.cpp). `open` is the unhooked CreateFileA.
using CreateFileAFn=void*(__stdcall*)(const char*,unsigned long,unsigned long,void*,unsigned long,unsigned long,void*);
bool LevelOverlayInstall();              // the read, seek, size and close hooks; false: no overlay may be served
// A handle AI.exe reads like the whole packaged file. INVALID_HANDLE_VALUE with the last error set when it cannot be opened.
void* LevelOverlayOpen(CreateFileAFn open,const std::string& overlay,const std::string& installed,unsigned long access,unsigned long share,
    void* security,unsigned long disposition,unsigned long flags,void* model);
struct LevelOverlayCounters {uint32_t opened=0,live=0,reads=0,asyncReads=0,failed=0;uint64_t bytes=0;uint32_t slowestMs=0;};
LevelOverlayCounters LevelOverlayRead();
}
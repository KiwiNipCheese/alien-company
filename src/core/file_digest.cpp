#include "core/file_digest.h"
#include "core/log.h"
#include <windows.h>
#include <bcrypt.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace aimp::file_digest {
namespace {
struct Key {
    DWORD volume=0,indexHigh=0,indexLow=0;uint64_t size=0;int64_t write=0,change=0;
    bool operator==(const Key&)const=default;
};
struct Entry {char path[MAX_PATH]{};Key key{};Digest digest{};bool used=false;};
constexpr unsigned Capacity=256;  // a level package verification alone is up to 32 files (game/level_package.cpp), the next levels' come in advance
SRWLOCK lock=SRWLOCK_INIT;
Entry entries[Capacity];
unsigned nextSlot=0;
Stats stats;

bool ReadKey(HANDLE file,Key& key){
    BY_HANDLE_FILE_INFORMATION info{};FILE_BASIC_INFO basic{};
    if(!GetFileInformationByHandle(file,&info)||!GetFileInformationByHandleEx(file,FileBasicInfo,&basic,sizeof(basic)))return false;
    key.volume=info.dwVolumeSerialNumber;key.indexHigh=info.nFileIndexHigh;key.indexLow=info.nFileIndexLow;
    key.size=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
    key.write=basic.LastWriteTime.QuadPart;key.change=basic.ChangeTime.QuadPart;return true;
}
Entry* Find(const char* path){
    for(auto& e:entries)if(e.used&&!_stricmp(e.path,path))return &e;
    return nullptr;
}
// bcrypt.dll is loaded on demand from System32, as the previous readers did:
// the proxy keeps its static import table minimal.
bool HashStream(HANDLE file,uint64_t size,Digest& out){
    out={};const auto library=LoadLibraryExW(L"bcrypt.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);if(!library)return false;
    auto open=reinterpret_cast<decltype(&BCryptOpenAlgorithmProvider)>(GetProcAddress(library,"BCryptOpenAlgorithmProvider"));
    auto create=reinterpret_cast<decltype(&BCryptCreateHash)>(GetProcAddress(library,"BCryptCreateHash"));
    auto data=reinterpret_cast<decltype(&BCryptHashData)>(GetProcAddress(library,"BCryptHashData"));
    auto finish=reinterpret_cast<decltype(&BCryptFinishHash)>(GetProcAddress(library,"BCryptFinishHash"));
    auto destroy=reinterpret_cast<decltype(&BCryptDestroyHash)>(GetProcAddress(library,"BCryptDestroyHash"));
    auto close=reinterpret_cast<decltype(&BCryptCloseAlgorithmProvider)>(GetProcAddress(library,"BCryptCloseAlgorithmProvider"));
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;bool ok=false;
    if(open&&create&&data&&finish&&destroy&&close&&open(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0){
        if(create(algorithm,&hash,nullptr,0,nullptr,0,0)>=0){
            constexpr DWORD Block=1u<<20;std::unique_ptr<uint8_t[]> buffer(new(std::nothrow) uint8_t[Block]);
            uint64_t total=0;ok=buffer!=nullptr;
            while(ok){
                DWORD got=0;if(!ReadFile(file,buffer.get(),Block,&got,nullptr)){ok=false;break;}
                if(!got)break;
                total+=got;if(total>size||data(hash,buffer.get(),got,0)<0)ok=false;
            }
            ok=ok&&total==size&&finish(hash,out.data(),ULONG(out.size()),0)>=0;
            destroy(hash);
        }
        close(algorithm,0);
    }
    FreeLibrary(library);if(!ok)out={};return ok;
}
struct PrefetchList {std::vector<std::string> paths;uint64_t limit;};
DWORD WINAPI PrefetchThread(LPVOID parameter){
    // Background mode lowers this thread's CPU, I/O and memory priority.
    SetThreadPriority(GetCurrentThread(),THREAD_MODE_BACKGROUND_BEGIN);
    std::unique_ptr<PrefetchList> list(static_cast<PrefetchList*>(parameter));
    for(const auto& path:list->paths){Digest digest{};
        if(Sha256(path,digest,list->limit)){AcquireSRWLockExclusive(&lock);++stats.prefetched;ReleaseSRWLockExclusive(&lock);}}
    SetThreadPriority(GetCurrentThread(),THREAD_MODE_BACKGROUND_END);
    return 0;
}
}

bool Sha256(const std::string& path,Digest& out,uint64_t limit){
    out={};if(path.empty()||path.size()>=MAX_PATH)return false;
    const HANDLE file=CreateFileA(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,
        OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    Key before{};bool ok=ReadKey(file,before)&&before.size>0&&before.size<=limit;
    if(ok){
        AcquireSRWLockShared(&lock);const Entry* hit=Find(path.c_str());const bool same=hit&&hit->key==before;if(same)out=hit->digest;
        ReleaseSRWLockShared(&lock);
        if(same){AcquireSRWLockExclusive(&lock);++stats.hits;ReleaseSRWLockExclusive(&lock);CloseHandle(file);return true;}
    }
    const auto started=GetTickCount();Digest digest{};Key after{};
    ok=ok&&HashStream(file,before.size,digest)&&ReadKey(file,after)&&after==before;
    CloseHandle(file);
    const auto elapsed=GetTickCount()-started;
    AcquireSRWLockExclusive(&lock);
    if(!ok)++stats.refused;
    else{
        ++stats.misses;stats.hashedBytes+=before.size;stats.hashedMs+=elapsed;
        Entry* e=Find(path.c_str());
        if(!e){e=&entries[nextSlot];nextSlot=(nextSlot+1)%Capacity;*e={};strcpy_s(e->path,path.c_str());e->used=true;}
        e->key=before;e->digest=digest;
    }
    ReleaseSRWLockExclusive(&lock);
    if(!ok)return false;
    AIMP_INFO("file digest: hashed %s (%llu bytes) in %lu ms on thread %lu; cached until the file changes",
        path.c_str(),static_cast<unsigned long long>(before.size),static_cast<unsigned long>(elapsed),GetCurrentThreadId());
    out=digest;return true;
}

void Prefetch(const std::string* paths,size_t count,uint64_t limit){
    if(!paths||!count)return;
    auto* list=new(std::nothrow) PrefetchList{{paths,paths+count},limit};if(!list)return;
    if(const HANDLE thread=CreateThread(nullptr,0,&PrefetchThread,list,0,nullptr))CloseHandle(thread);
    else delete list;
}

Stats Read(){AcquireSRWLockShared(&lock);const auto s=stats;ReleaseSRWLockShared(&lock);return s;}

std::string StatsJson(){
    const auto s=Read();char json[192];
    _snprintf_s(json,sizeof(json),_TRUNCATE,"{\"hits\":%u,\"misses\":%u,\"refused\":%u,\"prefetched\":%u,\"hashedBytes\":%llu,\"hashedMs\":%u}",
        s.hits,s.misses,s.refused,s.prefetched,static_cast<unsigned long long>(s.hashedBytes),s.hashedMs);
    return json;
}

void ResetForTest(){AcquireSRWLockExclusive(&lock);for(auto& e:entries)e={};nextSlot=0;stats={};ReleaseSRWLockExclusive(&lock);}
}

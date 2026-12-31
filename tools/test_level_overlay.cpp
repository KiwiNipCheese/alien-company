// game/level_overlay.h: a packaged file put together from the installed one while it is read. Every way AI.exe reads a file is
// compared with an ordinary file of the same content: sequential, seeking, positioned, with an event, in the background.
#include "game/level_overlay.h"
#include "core/hooks.h"
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <random>
using namespace aimp;using namespace aimp::level_overlay;namespace fs=std::filesystem;
// The hooks, called directly instead of through kernel32.
static std::map<void*,void*> detours;static bool hooksWork=false;
namespace aimp {
bool HookFunctionBatch(const FunctionHook* h,size_t n){if(!hooksWork)return false;for(size_t i=0;i<n;++i){*h[i].original=h[i].target;detours[h[i].target]=h[i].detour;}return true;}
void LogWrite(const char*,const char*,...){}
}
template<class F> F Hooked(const char* name,F){return reinterpret_cast<F>(detours.at(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("kernel32.dll"),name))));}
#define H(f) Hooked(#f,&f)
static void Put(std::vector<uint8_t>& o,const void* p,size_t n){o.insert(o.end(),static_cast<const uint8_t*>(p),static_cast<const uint8_t*>(p)+n);}
static std::vector<uint8_t> Encode(const std::vector<Piece>& pieces,uint64_t bytes,uint64_t installed,const std::vector<uint8_t>& own){
    std::vector<uint8_t> o;Put(o,"AIMPOVL1",8);Put(o,&bytes,8);Put(o,&installed,8);uint32_t n=uint32_t(pieces.size()),z=0;Put(o,&n,4);Put(o,&z,4);
    for(const auto& p:pieces){uint32_t k=p.own;Put(o,&p.at,8);Put(o,&p.from,8);Put(o,&p.length,4);Put(o,&k,4);}Put(o,own.data(),own.size());return o;}
static void Save(const fs::path& p,const std::vector<uint8_t>& d){std::ofstream(p,std::ios::binary).write(reinterpret_cast<const char*>(d.data()),std::streamsize(d.size()));}
struct Done {DWORD error=~0u,bytes=~0u;bool called=false;};
static void CALLBACK OnDone(DWORD e,DWORD n,OVERLAPPED* o){auto* d=static_cast<Done*>(o->hEvent);d->error=e;d->bytes=n;d->called=true;}   // hEvent is the caller's own with ReadFileEx
int main(){
    std::mt19937 rng(7);const auto any=[&](uint64_t n){return n?rng()%n:0;};
    std::vector<uint8_t> installed(700001),own,whole;for(auto& b:installed)b=uint8_t(rng());
    std::vector<Piece> pieces;
    for(int i=0;i<400;++i){Piece p;p.at=whole.size();p.own=i%3==1;p.length=uint32_t(1+any(i%5?3000:20000));
        if(p.own){p.from=own.size();for(uint32_t k=0;k<p.length;++k)own.push_back(uint8_t(rng()));Put(whole,own.data()+p.from,p.length);}
        else{p.from=any(installed.size()-p.length);Put(whole,installed.data()+p.from,p.length);}
        pieces.push_back(p);}
    const auto good=Encode(pieces,whole.size(),installed.size(),own);
    Map m;assert(m.Parse(good.data(),good.size(),good.size())&&m.pieces.size()==400&&m.bytes==whole.size());
    assert(Map::Count(good.data(),31)==0&&!m.Parse(good.data(),HeaderBytes+399*PieceBytes,good.size()));
    const auto bad=[&](const std::function<void(std::vector<uint8_t>&)>& f){auto b=good;f(b);Map x;return !x.Parse(b.data(),b.size(),b.size());};
    assert(bad([](auto& b){b[0]^=1;})&&bad([](auto& b){b[8]^=1;})&&bad([](auto& b){b[28]=1;})&&bad([](auto& b){b[HeaderBytes]^=1;})&&   // magic, size, spare, a gap
           bad([](auto& b){b[HeaderBytes+20]=2;})&&bad([](auto& b){b[HeaderBytes+15]=1;})&&bad([](auto& b){b.pop_back();}));            // kind, outside its source, cut short
    const fs::path dir=fs::temp_directory_path()/("aimp-overlay-"+std::to_string(GetCurrentProcessId()));fs::create_directories(dir);
    const auto a=(dir/"installed").string(),o=(dir/"file.ovl").string(),w=(dir/"whole").string(),broken=(dir/"broken.ovl").string();
    Save(a,installed);Save(o,good);Save(w,whole);{auto b=good;b[HeaderBytes]^=1;Save(broken,b);}
    const auto open=reinterpret_cast<CreateFileAFn>(&CreateFileA);
    assert(!LevelOverlayInstall()&&LevelOverlayOpen(open,o,a,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr)==INVALID_HANDLE_VALUE);   // never without the hooks
    hooksWork=true;assert(LevelOverlayInstall()&&LevelOverlayInstall());
    assert(LevelOverlayOpen(open,broken,a,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr)==INVALID_HANDLE_VALUE);
    assert(LevelOverlayOpen(open,o,w,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr)==INVALID_HANDLE_VALUE);       // another installed file
    const auto read=H(ReadFile);const auto seek=H(SetFilePointer);const auto seekEx=H(SetFilePointerEx);const auto close=H(CloseHandle);const auto readEx=H(ReadFileEx);
    for(int kind=0;kind<2;++kind){
        const DWORD flags=kind?FILE_FLAG_OVERLAPPED:FILE_ATTRIBUTE_NORMAL;
        const HANDLE h=LevelOverlayOpen(open,o,a,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,flags,nullptr);
        const HANDLE r=CreateFileA(w.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,flags,nullptr);assert(h!=INVALID_HANDLE_VALUE&&r!=INVALID_HANDLE_VALUE);
        LARGE_INTEGER size{};DWORD high=9;BY_HANDLE_FILE_INFORMATION info{};
        assert(H(GetFileSize)(h,&high)==whole.size()&&!high&&H(GetFileSizeEx)(h,&size)&&size.QuadPart==LONGLONG(whole.size()));
        assert(H(GetFileInformationByHandle)(h,&info)&&info.nFileSizeLow==whole.size()&&GetFileType(h)==FILE_TYPE_DISK);
        std::vector<uint8_t> x(90000),y(90000);
        for(int i=0;i<6000;++i){
            const DWORD n=DWORD(any(i%7?5000:80000));std::fill(x.begin(),x.begin()+n,0xEE);std::fill(y.begin(),y.begin()+n,0xEE);
            if(!kind){DWORD p=0,q=0;
                if(i%4==0){const LONG by=LONG(any(whole.size()+3000));assert(seek(h,by,nullptr,FILE_BEGIN)==SetFilePointer(r,by,nullptr,FILE_BEGIN));}
                if(i%9==0){const LONG by=-LONG(any(2000));const DWORD u=seek(h,by,nullptr,FILE_CURRENT),eu=GetLastError(),v=SetFilePointer(r,by,nullptr,FILE_CURRENT),ev=GetLastError();assert(u==v&&(u!=INVALID_SET_FILE_POINTER||eu==ev));}
                if(i%11==0){LARGE_INTEGER by{},u{},v{};by.QuadPart=-LONGLONG(any(whole.size()));assert(seekEx(h,by,&u,FILE_END)&&SetFilePointerEx(r,by,&v,FILE_END)&&u.QuadPart==v.QuadPart);}
                const BOOL c=read(h,x.data(),n,&p,nullptr),d=ReadFile(r,y.data(),n,&q,nullptr);assert(c==d&&p==q&&!std::memcmp(x.data(),y.data(),n));
            }else{const uint64_t at=any(whole.size()+(i%50?0:4000));
                if(i%2){OVERLAPPED ov{},ow{};ov.Offset=ow.Offset=DWORD(at);ov.hEvent=CreateEventA(nullptr,TRUE,FALSE,nullptr);ow.hEvent=CreateEventA(nullptr,TRUE,FALSE,nullptr);
                    DWORD p=0,q=0;BOOL c=read(h,x.data(),n,nullptr,&ov);if(c||GetLastError()==ERROR_IO_PENDING)c=GetOverlappedResult(h,&ov,&p,TRUE);
                    BOOL d=ReadFile(r,y.data(),n,nullptr,&ow);if(d||GetLastError()==ERROR_IO_PENDING)d=GetOverlappedResult(r,&ow,&q,TRUE);
                    assert(c==d&&p==q&&(!c||!std::memcmp(x.data(),y.data(),n))&&WaitForSingleObject(ov.hEvent,0)==WAIT_OBJECT_0);CloseHandle(ov.hEvent);CloseHandle(ow.hEvent);
                }else{OVERLAPPED ov{};Done done;ov.Offset=DWORD(at);ov.hEvent=&done;const BOOL c=readEx(h,x.data(),n,&ov,&OnDone);
                    if(at>=whole.size())assert(!c&&GetLastError()==ERROR_HANDLE_EOF&&!done.called);
                    else{assert(c&&GetLastError()==0&&!done.called);while(!done.called)SleepEx(1000,TRUE);   // only while the asking thread waits for it
                        const DWORD want=DWORD((std::min<uint64_t>)(n,whole.size()-at));assert(!done.error&&done.bytes==want&&ov.InternalHigh==want&&!ov.Internal&&!std::memcmp(x.data(),whole.data()+at,want));}}
            }}
        assert(LevelOverlayRead().live==1&&close(h)&&LevelOverlayRead().live==0);CloseHandle(r);
    }
    // Many background reads at once come back in order, each its own.
    {const HANDLE h=LevelOverlayOpen(open,o,a,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
     static Done done[200];static OVERLAPPED ov[200]{};static uint8_t to[200][4096];
     for(unsigned i=0;i<200;++i){ov[i].Offset=DWORD(i*3001);ov[i].hEvent=&done[i];assert(readEx(h,to[i],4096,&ov[i],&OnDone));}
     for(unsigned i=0;i<200;++i){while(!done[i].called)SleepEx(1000,TRUE);assert(done[i].bytes==4096&&!std::memcmp(to[i],whole.data()+i*3001,4096));}
     assert(close(h));}
    // An ordinary file is none of its business.
    {const HANDLE r=CreateFileA(w.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);uint8_t b[64];DWORD n=0;
     assert(read(r,b,64,&n,nullptr)&&n==64&&!std::memcmp(b,whole.data(),64)&&H(GetFileSize)(r,nullptr)==whole.size()&&close(r));}
    assert(LevelOverlayRead().failed==0&&!DeleteFileA(a.c_str()));    // its sources cannot be swapped under the process
    std::puts("level overlay PASS: pieces, refusals, 12000 reads as an ordinary file gives them, background reads");std::fflush(stdout);
    TerminateProcess(GetCurrentProcess(),0);
}
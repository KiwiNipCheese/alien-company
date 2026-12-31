#include "game/level_overlay.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

// AI.exe reads level files through CreateFile, GetFileSize(Ex), SetFilePointer, ReadFile, ReadFileEx and GetOverlappedResult only (its
// import table has no file mapping). An overlay handle is a real handle (of the overlay file, opened with the game's own flags), so
// everything not answered here still works on it; these functions answer for the packaged file it stands for. A background read
// (ReadFileEx) is done by one worker thread and completed as Windows completes it: an APC on the thread that asked.
namespace aimp { namespace {
using level_overlay::Map;
using ReadFileFn=BOOL(WINAPI*)(HANDLE,LPVOID,DWORD,LPDWORD,LPOVERLAPPED);
using ReadFileExFn=BOOL(WINAPI*)(HANDLE,LPVOID,DWORD,LPOVERLAPPED,LPOVERLAPPED_COMPLETION_ROUTINE);
using SetFilePointerFn=DWORD(WINAPI*)(HANDLE,LONG,PLONG,DWORD);
using SetFilePointerExFn=BOOL(WINAPI*)(HANDLE,LARGE_INTEGER,PLARGE_INTEGER,DWORD);
using GetFileSizeFn=DWORD(WINAPI*)(HANDLE,LPDWORD);
using GetFileSizeExFn=BOOL(WINAPI*)(HANDLE,PLARGE_INTEGER);
using GetInfoFn=BOOL(WINAPI*)(HANDLE,LPBY_HANDLE_FILE_INFORMATION);
using CloseHandleFn=BOOL(WINAPI*)(HANDLE);
ReadFileFn o_ReadFile=&::ReadFile;ReadFileExFn o_ReadFileEx=&::ReadFileEx;SetFilePointerFn o_SetFilePointer=&::SetFilePointer;
SetFilePointerExFn o_SetFilePointerEx=&::SetFilePointerEx;GetFileSizeFn o_GetFileSize=&::GetFileSize;GetFileSizeExFn o_GetFileSizeEx=&::GetFileSizeEx;
GetInfoFn o_GetInfo=&::GetFileInformationByHandle;CloseHandleFn o_CloseHandle=&::CloseHandle;

// One packaged file, shared by all its handles; its two sources stay open for the life of the process, without write sharing.
struct Source {
    Map map;HANDLE installed=INVALID_HANDLE_VALUE,overlay=INVALID_HANDLE_VALUE;
    static bool Exactly(HANDLE file,uint64_t at,uint8_t* to,uint32_t count){
        while(count){OVERLAPPED o{};o.Offset=DWORD(at);o.OffsetHigh=DWORD(at>>32);DWORD n=0;
            if(!o_ReadFile(file,to,count,&n,&o)||!n)return false;at+=n;to+=n;count-=n;}
        return true;}
    bool Read(uint64_t at,void* to,uint32_t count,uint32_t& got) const {
        return map.Read(at,static_cast<uint8_t*>(to),count,got,[&](uint64_t o,uint8_t* b,uint32_t n){return Exactly(installed,o,b,n);},
            [&](uint64_t o,uint8_t* b,uint32_t n){return Exactly(overlay,o,b,n);});}
};
struct Open {std::shared_ptr<Source> source;std::atomic<uint64_t> position{0};};
SRWLOCK g_lock=SRWLOCK_INIT;std::map<HANDLE,std::shared_ptr<Open>> g_open;std::atomic<uint32_t> g_live{0};
std::map<std::string,std::shared_ptr<Source>> g_sources;bool g_installed=false;
std::atomic<uint32_t> g_opened{0},g_reads{0},g_async{0},g_failed{0},g_slowest{0};std::atomic<uint64_t> g_bytes{0};

std::shared_ptr<Open> Find(HANDLE h){
    if(!g_live.load(std::memory_order_acquire))return {};
    AcquireSRWLockShared(&g_lock);const auto i=g_open.find(h);auto r=i==g_open.end()?nullptr:i->second;ReleaseSRWLockShared(&g_lock);return r;}
bool Fetch(const Source& s,uint64_t at,void* to,uint32_t count,uint32_t& got){
    const auto began=GetTickCount64();const bool ok=s.Read(at,to,count,got);const auto took=uint32_t(GetTickCount64()-began);
    ++g_reads;g_bytes+=got;if(took>g_slowest)g_slowest=took;if(!ok&&++g_failed<=8)AIMP_ERR("level overlay: a read of %u bytes at %llu failed (%lu)",count,static_cast<unsigned long long>(at),GetLastError());
    return ok;}

struct Job {std::shared_ptr<Source> source;uint64_t at=0;void* to=nullptr;DWORD count=0,got=0,error=0;OVERLAPPED* overlapped=nullptr;
    LPOVERLAPPED_COMPLETION_ROUTINE done=nullptr;HANDLE thread=nullptr;};
std::mutex g_jobsLock;std::condition_variable g_jobsReady;std::deque<Job*> g_jobs;bool g_worker=false;
void CALLBACK Complete(ULONG_PTR value){std::unique_ptr<Job> j(reinterpret_cast<Job*>(value));j->done(j->error,j->got,j->overlapped);}
void Work(){
    for(;;){Job* j=nullptr;{std::unique_lock<std::mutex> l(g_jobsLock);g_jobsReady.wait(l,[]{return !g_jobs.empty();});j=g_jobs.front();g_jobs.pop_front();}
        uint32_t got=0;const bool ok=Fetch(*j->source,j->at,j->to,j->count,got);
        j->got=ok?got:0;j->error=ok?0:ERROR_READ_FAULT;j->overlapped->InternalHigh=j->got;j->overlapped->Internal=ok?0:0xC000009Cul;   // STATUS_DEVICE_DATA_ERROR
        const HANDLE thread=j->thread;if(!QueueUserAPC(&Complete,thread,reinterpret_cast<ULONG_PTR>(j)))delete j;   // that thread has ended: nobody is told, as ever
        o_CloseHandle(thread);}
}
BOOL WINAPI ReadFileEx_(HANDLE h,LPVOID to,DWORD count,LPOVERLAPPED ov,LPOVERLAPPED_COMPLETION_ROUTINE done){
    const auto f=Find(h);if(!f)return o_ReadFileEx(h,to,count,ov,done);
    if(!ov||!done||!to){SetLastError(ERROR_INVALID_PARAMETER);return FALSE;}
    const uint64_t at=uint64_t(ov->OffsetHigh)<<32|ov->Offset;if(at>=f->source->map.bytes){SetLastError(ERROR_HANDLE_EOF);return FALSE;}
    HANDLE thread=nullptr;if(!DuplicateHandle(GetCurrentProcess(),GetCurrentThread(),GetCurrentProcess(),&thread,THREAD_SET_CONTEXT,FALSE,0))return FALSE;
    auto* j=new Job;j->source=f->source;j->at=at;j->to=to;j->count=count;j->overlapped=ov;j->done=done;j->thread=thread;
    ov->Internal=0x103;ov->InternalHigh=0;++g_async;                         // STATUS_PENDING
    {std::lock_guard<std::mutex> l(g_jobsLock);if(!g_worker){g_worker=true;std::thread(Work).detach();}g_jobs.push_back(j);}
    g_jobsReady.notify_one();SetLastError(0);return TRUE;
}
BOOL WINAPI ReadFile_(HANDLE h,LPVOID to,DWORD count,LPDWORD read,LPOVERLAPPED ov){
    const auto f=Find(h);if(!f)return o_ReadFile(h,to,count,read,ov);
    if(read)*read=0;
    const uint64_t at=ov?uint64_t(ov->OffsetHigh)<<32|ov->Offset:f->position.load();uint32_t got=0;
    if(ov&&at>=f->source->map.bytes){ov->Internal=0xC0000011ul;ov->InternalHigh=0;if(ov->hEvent)SetEvent(ov->hEvent);SetLastError(ERROR_HANDLE_EOF);return FALSE;}
    const bool ok=Fetch(*f->source,at,to,count,got);
    if(ov){ov->InternalHigh=ok?got:0;ov->Internal=ok?0:0xC000009Cul;if(ov->hEvent)SetEvent(reinterpret_cast<HANDLE>(reinterpret_cast<uintptr_t>(ov->hEvent)&~uintptr_t(1)));}
    if(!ok){SetLastError(ERROR_READ_FAULT);return FALSE;}
    f->position=at+got;if(read)*read=got;return TRUE;
}
bool Seek(Open& f,int64_t by,DWORD method,uint64_t& at){
    const int64_t from=method==FILE_BEGIN?0:method==FILE_CURRENT?int64_t(f.position.load()):method==FILE_END?int64_t(f.source->map.bytes):-1;
    if(from<0){SetLastError(ERROR_INVALID_PARAMETER);return false;}
    if(from+by<0){SetLastError(ERROR_NEGATIVE_SEEK);return false;}
    at=uint64_t(from+by);f.position=at;return true;
}
DWORD WINAPI SetFilePointer_(HANDLE h,LONG low,PLONG high,DWORD method){
    const auto f=Find(h);if(!f)return o_SetFilePointer(h,low,high,method);
    uint64_t at=0;if(!Seek(*f,high?(int64_t(*high)<<32)|uint32_t(low):int64_t(low),method,at))return INVALID_SET_FILE_POINTER;
    if(high)*high=LONG(at>>32);SetLastError(0);return DWORD(at);
}
BOOL WINAPI SetFilePointerEx_(HANDLE h,LARGE_INTEGER by,PLARGE_INTEGER now,DWORD method){
    const auto f=Find(h);if(!f)return o_SetFilePointerEx(h,by,now,method);
    uint64_t at=0;if(!Seek(*f,by.QuadPart,method,at))return FALSE;if(now)now->QuadPart=LONGLONG(at);return TRUE;
}
DWORD WINAPI GetFileSize_(HANDLE h,LPDWORD high){
    const auto f=Find(h);if(!f)return o_GetFileSize(h,high);
    if(high)*high=DWORD(f->source->map.bytes>>32);SetLastError(0);return DWORD(f->source->map.bytes);
}
BOOL WINAPI GetFileSizeEx_(HANDLE h,PLARGE_INTEGER size){
    const auto f=Find(h);if(!f)return o_GetFileSizeEx(h,size);
    if(!size){SetLastError(ERROR_INVALID_PARAMETER);return FALSE;}size->QuadPart=LONGLONG(f->source->map.bytes);return TRUE;
}
BOOL WINAPI GetInfo_(HANDLE h,LPBY_HANDLE_FILE_INFORMATION info){
    const BOOL ok=o_GetInfo(h,info);if(!ok)return ok;
    if(const auto f=Find(h)){info->nFileSizeHigh=DWORD(f->source->map.bytes>>32);info->nFileSizeLow=DWORD(f->source->map.bytes);}return ok;
}
// Forgotten before it is closed: the number can belong to another file the moment after.
BOOL WINAPI CloseHandle_(HANDLE h){
    if(g_live.load(std::memory_order_acquire)){AcquireSRWLockExclusive(&g_lock);if(g_open.erase(h))--g_live;ReleaseSRWLockExclusive(&g_lock);}
    return o_CloseHandle(h);
}
std::shared_ptr<Source> Load(CreateFileAFn open,const std::string& overlay,const std::string& installed){
    AcquireSRWLockShared(&g_lock);const auto i=g_sources.find(overlay);auto known=i==g_sources.end()?nullptr:i->second;ReleaseSRWLockShared(&g_lock);
    if(known)return known;
    auto s=std::make_shared<Source>();const auto fail=[&]{const auto e=GetLastError();for(HANDLE h:{s->overlay,s->installed})if(h!=INVALID_HANDLE_VALUE)o_CloseHandle(h);
        SetLastError(e?e:ERROR_FILE_CORRUPT);return std::shared_ptr<Source>{};};
    s->overlay=open(overlay.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    s->installed=open(installed.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    LARGE_INTEGER own{},stock{};uint8_t head[level_overlay::HeaderBytes];
    if(s->overlay==INVALID_HANDLE_VALUE||s->installed==INVALID_HANDLE_VALUE||!o_GetFileSizeEx(s->overlay,&own)||!o_GetFileSizeEx(s->installed,&stock)||
       !Source::Exactly(s->overlay,0,head,sizeof(head)))return fail();
    const uint32_t count=Map::Count(head,sizeof(head));if(!count){SetLastError(ERROR_FILE_CORRUPT);return fail();}
    std::vector<uint8_t> rows(level_overlay::HeaderBytes+size_t(count)*level_overlay::PieceBytes);
    if(uint64_t(own.QuadPart)<rows.size()||!Source::Exactly(s->overlay,0,rows.data(),uint32_t(rows.size()))||!s->map.Parse(rows.data(),rows.size(),uint64_t(own.QuadPart))||
       s->map.installedBytes!=uint64_t(stock.QuadPart)){SetLastError(ERROR_FILE_CORRUPT);return fail();}
    AcquireSRWLockExclusive(&g_lock);auto& slot=g_sources[overlay];if(!slot)slot=s;s=slot;ReleaseSRWLockExclusive(&g_lock);return s;
}
}
bool LevelOverlayInstall(){
    if(g_installed)return true;
    HMODULE k32=GetModuleHandleA("kernel32.dll");if(!k32)return false;
    const auto at=[&](const char* name){return reinterpret_cast<void*>(GetProcAddress(k32,name));};
    const FunctionHook hooks[]={{at("ReadFile"),reinterpret_cast<void*>(&ReadFile_),reinterpret_cast<void**>(&o_ReadFile)},
        {at("ReadFileEx"),reinterpret_cast<void*>(&ReadFileEx_),reinterpret_cast<void**>(&o_ReadFileEx)},
        {at("SetFilePointer"),reinterpret_cast<void*>(&SetFilePointer_),reinterpret_cast<void**>(&o_SetFilePointer)},
        {at("SetFilePointerEx"),reinterpret_cast<void*>(&SetFilePointerEx_),reinterpret_cast<void**>(&o_SetFilePointerEx)},
        {at("GetFileSize"),reinterpret_cast<void*>(&GetFileSize_),reinterpret_cast<void**>(&o_GetFileSize)},
        {at("GetFileSizeEx"),reinterpret_cast<void*>(&GetFileSizeEx_),reinterpret_cast<void**>(&o_GetFileSizeEx)},
        {at("GetFileInformationByHandle"),reinterpret_cast<void*>(&GetInfo_),reinterpret_cast<void**>(&o_GetInfo)},
        {at("CloseHandle"),reinterpret_cast<void*>(&CloseHandle_),reinterpret_cast<void**>(&o_CloseHandle)}};
    g_installed=HookFunctionBatch(hooks,sizeof(hooks)/sizeof(hooks[0]));
    AIMP_INFO("level overlay: file read hooks installed=%d",int(g_installed));return g_installed;
}
void* LevelOverlayOpen(CreateFileAFn open,const std::string& overlay,const std::string& installed,unsigned long access,unsigned long share,
    void* security,unsigned long disposition,unsigned long flags,void* model){
    if(!g_installed){SetLastError(ERROR_NOT_READY);return INVALID_HANDLE_VALUE;}
    auto source=Load(open,overlay,installed);if(!source)return INVALID_HANDLE_VALUE;
    const HANDLE h=open(overlay.c_str(),access,share,security,disposition,flags,model);if(h==INVALID_HANDLE_VALUE)return h;
    auto f=std::make_shared<Open>();f->source=std::move(source);
    AcquireSRWLockExclusive(&g_lock);if(g_open.insert_or_assign(h,std::move(f)).second)++g_live;ReleaseSRWLockExclusive(&g_lock);++g_opened;SetLastError(0);return h;
}
LevelOverlayCounters LevelOverlayRead(){LevelOverlayCounters c;c.opened=g_opened;c.live=g_live;c.reads=g_reads;c.asyncReads=g_async;c.failed=g_failed;c.bytes=g_bytes;c.slowestMs=g_slowest;return c;}
}
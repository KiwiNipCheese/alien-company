// core/file_digest.h: whole-file SHA-256 with a per-process cache keyed by the
// file's identity, size and times. Real files in %TEMP%, real BCrypt.
#include "core/file_digest.h"
#include <windows.h>
#include <bcrypt.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#pragma comment(lib,"bcrypt.lib")

using aimp::file_digest::Digest;
namespace fd=aimp::file_digest;

static Digest Reference(const std::vector<uint8_t>& bytes){
    Digest out{};BCRYPT_ALG_HANDLE alg=nullptr;
    assert(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0);
    assert(BCryptHash(alg,nullptr,0,const_cast<PUCHAR>(bytes.data()),ULONG(bytes.size()),out.data(),32)>=0);
    BCryptCloseAlgorithmProvider(alg,0);return out;
}
static void WriteAll(const std::string& path,const std::vector<uint8_t>& bytes){
    const HANDLE f=CreateFileA(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    assert(f!=INVALID_HANDLE_VALUE);DWORD n=0;
    if(!bytes.empty())assert(WriteFile(f,bytes.data(),DWORD(bytes.size()),&n,nullptr)&&n==bytes.size());
    CloseHandle(f);
}
static std::vector<uint8_t> Bytes(const char* s){return std::vector<uint8_t>(s,s+strlen(s));}

int main(){
    char temp[MAX_PATH]{};assert(GetTempPathA(MAX_PATH,temp));
    const std::string dir=std::string(temp)+"aimp-file-digest-"+std::to_string(GetCurrentProcessId());
    CreateDirectoryA(dir.c_str(),nullptr);
    const std::string smallFile=dir+"\\smallFile.bin",big=dir+"\\big.bin",empty=dir+"\\empty.bin";
    fd::ResetForTest();

    // Known vector: SHA-256("abc").
    WriteAll(smallFile,Bytes("abc"));
    const Digest abc={0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
                      0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};
    Digest d{};
    assert(fd::Sha256(smallFile,d)&&d==abc);
    auto s=fd::Read();assert(s.misses==1&&s.hits==0&&s.hashedBytes==3);
    // Unchanged file: served from the cache, path compared case-insensitively.
    d={};assert(fd::Sha256(smallFile,d)&&d==abc);
    std::string upper=smallFile;for(auto& c:upper)c=char(toupper(static_cast<unsigned char>(c)));
    d={};assert(fd::Sha256(upper,d)&&d==abc);
    s=fd::Read();assert(s.misses==1&&s.hits==2);

    // Same size, last-write time forced back: the change time still differs.
    FILETIME written{};{const HANDLE f=CreateFileA(smallFile.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        assert(f!=INVALID_HANDLE_VALUE&&GetFileTime(f,nullptr,nullptr,&written));CloseHandle(f);}
    Sleep(20);WriteAll(smallFile,Bytes("abd"));
    {const HANDLE f=CreateFileA(smallFile.c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        assert(f!=INVALID_HANDLE_VALUE&&SetFileTime(f,nullptr,nullptr,&written));CloseHandle(f);}
    d={};assert(fd::Sha256(smallFile,d)&&d==Reference(Bytes("abd")));
    s=fd::Read();assert(s.misses==2);

    // Replaced by a new file with the original bytes: new file id, rehashed.
    DeleteFileA(smallFile.c_str());WriteAll(smallFile,Bytes("abc"));
    d={};assert(fd::Sha256(smallFile,d)&&d==abc);assert(fd::Read().misses==3);

    // Streams across 1 MiB blocks: equals a one-shot hash of the whole file.
    std::vector<uint8_t> large(3*1024*1024+17);for(size_t i=0;i<large.size();++i)large[i]=uint8_t(i*131u+(i>>9));
    WriteAll(big,large);const auto expected=Reference(large);
    d={};assert(fd::Sha256(big,d)&&d==expected);

    // Refusals match the previous whole-file readers: empty, over the limit, missing.
    WriteAll(empty,{});
    d=abc;assert(!fd::Sha256(empty,d)&&d==Digest{});
    d=abc;assert(!fd::Sha256(smallFile,d,2)&&d==Digest{});
    assert(!fd::Sha256(dir+"\\missing.bin",d));
    assert(!fd::Sha256("",d));
    // A refusal never poisons the cache for a valid call.
    d={};assert(fd::Sha256(smallFile,d)&&d==abc);

    // Concurrent callers agree; at most a few hash, the rest hit.
    fd::ResetForTest();
    std::vector<std::thread> threads;std::vector<int> ok(8,0);
    for(int t=0;t<8;++t)threads.emplace_back([&,t]{for(int i=0;i<25;++i){Digest x{};ok[t]+=fd::Sha256(big,x)&&x==expected;}});
    for(auto& t:threads)t.join();
    for(int v:ok)assert(v==25);
    s=fd::Read();assert(s.hits+s.misses==200&&s.misses>=1&&s.misses<=8);

    // Prefetch hashes on a background thread; the next call is a hit.
    fd::ResetForTest();
    const std::string files[]={big,smallFile};fd::Prefetch(files,2);
    for(int i=0;i<500&&fd::Read().prefetched<2;++i)Sleep(10);
    s=fd::Read();assert(s.prefetched==2&&s.misses==2);
    d={};assert(fd::Sha256(big,d)&&d==expected&&fd::Read().hits==1);
    assert(fd::StatsJson().find("\"prefetched\":2")!=std::string::npos);

    DeleteFileA(smallFile.c_str());DeleteFileA(big.c_str());DeleteFileA(empty.c_str());RemoveDirectoryA(dir.c_str());
    std::puts("file digest: SHA-256 vector, cache hit/miss on content/time/file-id change, block streaming, refusals, threads, prefetch PASS");
    return 0;
}

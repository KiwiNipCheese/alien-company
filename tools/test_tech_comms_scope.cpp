#include "game/tech_comms_scope.h"
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
using namespace aimp::tech_comms_scope;
int main(int argc,char** argv){
    Digest canonical{};
    assert(CanonicalManifest(Manifest,canonical)&&canonical==Manifest);
    assert(CanonicalManifest(TaylorArchive,canonical)&&canonical==Manifest);
    for(unsigned i=0;i<32;++i){
        auto unknown=TaylorArchive;unknown[i]^=1;
        assert(!CanonicalManifest(unknown,canonical)&&canonical==Digest{});
        unknown=Manifest;unknown[i]^=1;
        assert(!CanonicalManifest(unknown,canonical));
    }
    assert(!CanonicalManifest({},canonical));
    Digest executable=RetailExecutable,archive=TaylorArchive;
    bool readable=true;unsigned calls=0;
    const auto read=[&](const char* path,Digest& out){
        ++calls;assert(!strcmp(path,"AI.exe")||!strcmp(path,ArchivePath));
        out=!strcmp(path,"AI.exe")?executable:archive;return readable;
    };
    assert(Verify(read)&&calls==2);archive=Manifest;assert(Verify(read));
    archive[0]^=1;assert(!Verify(read));archive=TaylorArchive;
    executable[0]^=1;calls=0;assert(!Verify(read)&&calls==1);
    executable=RetailExecutable;readable=false;assert(!Verify(read));
    // Archive class for [spawn] remote_appearance = auto: only the two exact digests.
    assert(ClassifyArchive(Manifest)==ArchiveKind::Stock&&ClassifyArchive(TaylorArchive)==ArchiveKind::Taylor);
    assert(ClassifyArchive({})==ArchiveKind::Unknown);
    for(unsigned i=0;i<32;++i){auto d=TaylorArchive;d[i]^=0x80;assert(ClassifyArchive(d)==ArchiveKind::Unknown);
        d=Manifest;d[i]^=0x80;assert(ClassifyArchive(d)==ArchiveKind::Unknown);}
    assert(!strcmp(ArchiveKindName(ArchiveKind::Stock),"stock")&&!strcmp(ArchiveKindName(ArchiveKind::Taylor),"taylor")&&
           !strcmp(ArchiveKindName(ArchiveKind::Unknown),"unknown")&&!strcmp(ArchiveKindName(ArchiveKind::Unreadable),"unreadable"));
    // Optional read-only installed-file check uses the real Windows hash reader.
    if(argc==2){assert(aimp::level_scope::MatchesInstalled(argv[1]));const auto kind=InstalledArchive(argv[1]);
        assert(kind==ArchiveKind::Stock||kind==ArchiveKind::Taylor);std::printf("installed archive: %s\n",ArchiveKindName(kind));}
    else{
        // A synthetic archive in a temporary tree: hashed, classified as unknown, then cached
        // for the process (a later directory is not read again).
        char temp[MAX_PATH]{};GetTempPathA(MAX_PATH,temp);
        const std::string root=std::string(temp)+"aimp-tech-comms-scope-"+std::to_string(GetCurrentProcessId());
        std::string dir=root;CreateDirectoryA(dir.c_str(),nullptr);
        for(const char* part:{"\\DATA","\\ENV","\\PRODUCTION","\\TECH_COMMS","\\WORLD"}){dir+=part;CreateDirectoryA(dir.c_str(),nullptr);}
        const std::string file=root+"\\"+ArchivePath;
        if(FILE* f=std::fopen(file.c_str(),"wb")){std::fputs("not a commands archive",f);std::fclose(f);}
        assert(InstalledArchive(root)==ArchiveKind::Unknown);
        assert(InstalledArchive(root+"\\missing")==ArchiveKind::Unknown);
        DeleteFileA(file.c_str());
        for(int i=0;i<6;++i){RemoveDirectoryA(dir.c_str());dir=dir.substr(0,dir.find_last_of('\\'));}
    }
    std::puts("TECH_COMMS scope: retail executable, original/Taylor canonical identity, unknown/missing rejection, "
              "archive class for remote_appearance=auto PASS");
}

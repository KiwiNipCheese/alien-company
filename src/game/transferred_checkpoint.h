#pragma once
#include "net/load_wire.h"
#include <cstdint>
#include <cstring>
#include <vector>

namespace aimp::transferred_checkpoint {
// A connected client's private copy of the host's CHSV01, received by the
// load channel (net/checkpoint_transfer.h). Memory only: nothing here writes
// Steam Cloud or disk.
//
//   Stage   verified bytes (header + SHA-256 = host identity); from now on this
//           process's identity reads report the host checkpoint.
//   Arm     immediately before the coordinated CheckpointLoadSlot(1).
//   Read    the one native full-checkpoint FileRead (AI.exe+654C66, after the
//           original Steam call) receives these bytes instead of the account's.
//   Finish  WorldReady proved the native loader consumed exactly that read;
//           bytes are released and identity reads return to the local save.
//   Release any failure/reset revokes identity and native substitution.
constexpr uint32_t ReadDeadlineMs=120000; // load_channel.cpp LoadTimeoutMs
struct Image {
    load_wire::Identity identity;
    std::vector<uint8_t> bytes;
    uint32_t process=0,size=0,generation=0,nextGeneration=0,armedAt=0,readAt=0,reads=0;
    int capacity=0,original=0;
    bool staged=false,armed=false,delivered=false,finished=false,failed=false;
    const char* reason="empty";
    bool Stage(const load_wire::Identity& id,std::vector<uint8_t> data,const load_wire::Digest& digest,uint32_t pid){
        if(armed||!pid||!load_wire::HasCheckpoint(id)||digest!=id.checkpoint||
           !load_wire::SupportedCheckpoint(data.data(),unsigned(data.size())))return false;
        *this={};identity=id;bytes=std::move(data);size=uint32_t(bytes.size());process=pid;
        staged=true;reason="host_checkpoint_staged";return true;
    }
    // nullptr: nothing staged, read the local save. Otherwise the identity of
    // this process's build with the staged host checkpoint, or a refusal.
    const char* IdentityFor(uint32_t pid,const load_wire::Identity& build,load_wire::Identity& out)const{
        if(!staged)return nullptr;
        if(failed||pid!=process)return "transferred_checkpoint_unavailable";
        if(!load_wire::SameBuild(build,identity))return "transferred_checkpoint_build_mismatch";
        out=identity;return "verified";
    }
    // gen 0 is valid: a coordinated load usually starts from the main menu,
    // where nothing has loaded yet (CharacterSpawnGeneration() == 0).
    bool Arm(uint32_t pid,uint32_t gen,uint32_t next,uint32_t now){
        if(!staged||failed||armed||delivered||finished||pid!=process||gen==UINT32_MAX||next!=gen+1)return false;
        armed=true;generation=gen;nextGeneration=next;armedAt=now;reason="awaiting_native_checkpoint_read";return true;
    }
    void CancelBeforeDispatch(){if(armed&&!delivered&&!reads){armed=false;generation=nextGeneration=armedAt=0;reason="native_load_not_dispatched";}}
    void Refuse(const char* why){if(!failed){failed=true;reason=why;}}
    // The sole FileRead hook calls the original first. Only the exact native
    // checkpoint read is consumed, once; anything unexpected fails that read.
    bool Read(bool exactCaller,bool checkpointFile,uint32_t pid,uint32_t gen,uint32_t now,
              void* buffer,int cap,int orig,int& result){
        result=orig;if(!armed||!exactCaller||!checkpointFile)return false;
        ++reads;result=-1;capacity=cap;original=orig;
        if(failed)return true;
        if(pid!=process||(gen!=generation&&gen!=nextGeneration)||uint32_t(now-armedAt)>ReadDeadlineMs){
            Refuse("native_checkpoint_read_owner_or_deadline_changed");return true;}
        if(delivered||reads!=1){Refuse("duplicate_native_checkpoint_read");return true;}
        if(!buffer||cap<int(size)){Refuse("native_checkpoint_read_capacity_too_small");return true;}
        std::memcpy(buffer,bytes.data(),size);
        // The client's own (different or absent) save never leaks past the
        // returned count: native reads report only `size` valid bytes.
        if(cap>int(size))std::memset(static_cast<uint8_t*>(buffer)+size,0,size_t(cap)-size);
        result=int(size);delivered=true;readAt=now;reason="native_checkpoint_read_served_host_bytes";return true;
    }
    bool Finish(uint32_t pid,uint32_t gen){
        if(finished)return !failed&&pid==process&&gen==nextGeneration;
        if(!armed||!delivered||failed||reads!=1||pid!=process||gen!=nextGeneration)return false;
        armed=staged=false;finished=true;std::vector<uint8_t>().swap(bytes);
        reason="native_world_ready_with_host_checkpoint";return true;
    }
    void Release(const char* why){
        // A committed native load cannot be undone; an already served read
        // stays historical evidence (`delivered`). Nothing is served later.
        if(!staged&&!armed)return;
        if(armed&&!delivered)Refuse(why);
        staged=armed=false;std::vector<uint8_t>().swap(bytes);
        if(!failed)reason=why;
    }
};
}

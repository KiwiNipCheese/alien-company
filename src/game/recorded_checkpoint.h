#pragma once
#include "net/load_wire.h"
#include <vector>
#include <cstring>

namespace aimp::recorded_checkpoint {
// Private immutable read image for explicit local replay, never a Steam write.
// WorldReady must still prove the native loader consumed the recorded bytes.
struct Snapshot {
    load_wire::Identity identity;
    std::vector<uint8_t> bytes;
    uint32_t process=0,generation=0,sourceStartMs=0,nextGeneration=0,beganAt=0,readAt=0,reads=0;
    bool captured=false,sealed=false,requested=false,delivered=false,finished=false,failed=false;
    const char* reason="not_captured";
    bool Capture(const load_wire::Identity& id,std::vector<uint8_t> data,uint32_t pid,uint32_t gen){
        if(requested||!pid||!gen||!load_wire::SupportedCheckpoint(data.data(),unsigned(data.size())))return false;
        *this={};identity=id;bytes=std::move(data);process=pid;generation=gen;captured=true;reason="native_source_checkpoint_captured";return true;
    }
    bool Bind(uint32_t start,uint32_t gen){
        if(!captured||sealed||sourceStartMs||!start||gen!=generation)return false;
        sourceStartMs=start;return true;
    }
    bool Seal(uint32_t start){if(!captured||failed||!start||sourceStartMs!=start)return false;sealed=true;reason="recorded_checkpoint_sealed";return true;}
    bool Identity(uint32_t pid,uint32_t gen,const load_wire::Identity& build,load_wire::Identity& out)const{
        if(!sealed||failed||pid!=process||(gen!=generation&&(generation==UINT32_MAX||gen!=generation+1))||
           build.executable!=identity.executable||build.module!=identity.module||build.archive!=identity.archive)return false;
        out=identity;return true;
    }
    bool Arm(uint32_t pid,uint32_t gen,uint32_t start,uint32_t next,uint32_t now){
        if(!sealed||failed||requested||delivered||finished||pid!=process||gen!=generation||!start||start!=sourceStartMs||
           gen==UINT32_MAX||next!=gen+1)return false;
        requested=true;nextGeneration=next;beganAt=now;reason="awaiting_native_recorded_checkpoint_read";return true;
    }
    void Refuse(const char* why){if(!failed){failed=true;reason=why;}}
    // The sole FileRead hook calls the original first. Only the exact native
    // checkpoint read may substitute its returned buffer, with equal byte count.
    bool Read(bool exactCaller,bool checkpointFile,uint32_t pid,uint32_t gen,uint32_t now,
              void* buffer,int capacity,int original,int& result){
        result=original;if(!requested||!exactCaller||!checkpointFile)return false;
        ++reads;result=-1;
        if(failed)return true;
        if(pid!=process||(gen!=generation&&gen!=nextGeneration)||uint32_t(now-beganAt)>65000){Refuse("recorded_checkpoint_read_owner_or_deadline_changed");return true;}
        if(delivered||reads!=1||!buffer||capacity!=int(bytes.size())||original!=int(bytes.size())){
            Refuse("recorded_checkpoint_read_shape_or_duplicate");return true;}
        std::memcpy(buffer,bytes.data(),bytes.size());result=int(bytes.size());delivered=true;readAt=now;
        reason="recorded_checkpoint_native_read_returned";return true;
    }
    bool Finish(uint32_t pid,uint32_t gen,uint32_t start,uint32_t now){
        if(finished)return !failed&&pid==process&&gen==nextGeneration&&start==sourceStartMs;
        if(!requested||!delivered||failed||reads!=1||pid!=process||gen!=nextGeneration||start!=sourceStartMs)return false;
        if(uint32_t(now-beganAt)>65000){Refuse("recorded_checkpoint_world_ready_timeout");return false;}
        requested=false;finished=true;reason="recorded_checkpoint_native_world_ready";return true;
    }
    bool Ready(uint32_t pid,uint32_t gen,uint32_t start)const{
        return finished&&!failed&&!requested&&reads==1&&pid==process&&gen==nextGeneration&&sourceStartMs==start;
    }
    void CancelBeforeDispatch(){if(requested&&!delivered){requested=false;nextGeneration=beganAt=0;reason="recorded_checkpoint_load_not_dispatched";}}
    void Abandon(){
        // A committed native load cannot be undone. Stop revokes only our
        // buffer substitution; an already returned read remains historical.
        if(requested){requested=false;Refuse("recorded_checkpoint_load_abandoned");}
    }
};
}

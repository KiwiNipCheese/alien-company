#include "game/move_trace.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/evaluated_pose_rig.h"
#include "game/copy_drive.h"
#include "net/npc_position_channel.h"
#include "game/npc_replica_native.h"
#include "game/npc_pose_native.h"
#include "core/twin.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <vector>

namespace aimp {
namespace {
constexpr size_t kMoveTraceRows=40000;                 // 330 s at 120 fps
constexpr uint32_t kFoot[2]={0x316AC3F4,0x110B8659};     // copy_pose.cpp Rest
struct Body {float root[3]{},yaw=0,feet[6]{};uint8_t low=0,sprints=0;uint32_t mode=0;bool legs=false;};
struct Row {
    int64_t at=0;uint32_t steps=0;Body own,copy;
    float target[3]{},ownerStick=0,copyStick=0,off=0,behind=0;
    uint32_t received=0,applied=0,corrections=0,steered=0,walkIns=0,stalls=0,neutral=0,ownerHeld=0,copyHeld=0;bool placed=false;CopyDriveSnapshot drive;
};
std::vector<Row> rows;bool recording=false;               // Present thread
struct NpcRow {int64_t at;uint32_t leaf,parent;float root[3],yaw;uint16_t delay;uint32_t drawn,waited;float seen[3];uint8_t how;};
std::vector<NpcRow> npcRows;constexpr size_t kNpcRows=600000;
bool Read(uintptr_t at,void* out,size_t n){if(!at)return false;__try{memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Read(at,&v,4);return v;}
struct Legs {uintptr_t body=0;evaluated_pose::Rig rig;int bone[2]{-1,-1};int64_t tried=0;} legs[2];
void Capture(uintptr_t base,uintptr_t at,Legs& l,int64_t now,int64_t second,Body& b){
    Read(at+0x70,b.root,12);Read(at+0x174,&b.yaw,4);Read(at+0x2AF,&b.low,1);Read(at+0x2B8,&b.sprints,1);b.mode=Word(at+0x2CF0);
    if((l.body!=at||!evaluated_pose::Still(at,l.rig,Word))&&now-l.tried>second){
        l.tried=now;l.body=0;l.bone[0]=l.bone[1]=-1;
        if(evaluated_pose::Read(base,at,l.rig,Word,Read)){l.body=at;for(unsigned i=0;i<l.rig.count;++i)for(unsigned k=0;k<2;++k)if(l.rig.hashes[i]==kFoot[k])l.bone[k]=int(i);}}
    if(l.body!=at||l.bone[0]<0||l.bone[1]<0||!evaluated_pose::Still(at,l.rig,Word))return;
    bones::Trs f;b.legs=true;
    for(unsigned k=0;k<2;++k)if(Read(l.rig.model+l.bone[k]*sizeof(bones::Trs),&f,sizeof f))memcpy(b.feet+3*k,f.t,12);else b.legs=false;
}
void Print(FILE* f,const Body& b){fprintf(f,",%.4f,%.4f,%.4f,%.4f,%u,%u,%u",b.root[0],b.root[1],b.root[2],b.yaw,b.low,b.sprints,b.mode);
    for(float v:b.feet)b.legs?fprintf(f,",%.4f",v):fprintf(f,",");}
}
void MoveTraceFrame(){
    if(!recording)return;
    if(rows.size()>=kMoveTraceRows){recording=false;return;}
    FullPlayerNativeContext c;if(!FullPlayerCopyContext(c,false)||!c.body||!c.local)return;
    static LARGE_INTEGER second{};if(!second.QuadPart)QueryPerformanceFrequency(&second);
    LARGE_INTEGER now;QueryPerformanceCounter(&now);
    Row r;r.at=now.QuadPart*1000/(second.QuadPart/1000);r.steps=FullPlayerRemotePhysicsSteps();
    Capture(c.base,c.local,legs[0],now.QuadPart,second.QuadPart,r.own);Capture(c.base,c.body,legs[1],now.QuadPart,second.QuadPart,r.copy);
    const auto s=FullPlayerRemoteGetSnapshot();memcpy(r.target,s.target,12);
    r.ownerStick=s.ownerStick;r.copyStick=s.copyStick;r.off=s.offPath;r.behind=s.behind;r.received=s.received;r.applied=s.applied;r.corrections=s.corrections;
    r.steered=s.steered;r.walkIns=s.walkIns;r.stalls=s.stallHeld;r.neutral=s.neutral;r.ownerHeld=uint32_t(s.ownerHeld);r.copyHeld=uint32_t(s.copyHeld);r.placed=s.placed;r.drive=CopyDriveRead();
    rows.push_back(r);
    NpcTraceBody bodies[18];const unsigned n=NpcPositionChannelBodies(bodies,18);const auto delay=uint16_t(NpcReplicaNativeDelayMs());uint32_t drawn=0,waited=0;NpcPoseDrawn(drawn,waited);
    for(unsigned i=0;i<n&&npcRows.size()<kNpcRows;++i){NpcRow q{r.at,bodies[i].leaf,bodies[i].parent,{},0,delay,drawn,waited,{},0};bool composed=false;if(NpcPoseDrawnPlace(bodies[i].body,q.seen,composed))q.how=composed?2:1;
        if(Read(bodies[i].body+0x70,q.root,12)&&Read(bodies[i].body+0x174,&q.yaw,4))npcRows.push_back(q);}
}
const char* MoveTraceCommand(const std::string& command){
    const std::string what=command.substr(16);            // twin-move-trace:
    if(what=="start"){rows.clear();npcRows.clear();npcRows.reserve(kNpcRows/4);rows.reserve(kMoveTraceRows);recording=true;return "move_trace_started";}
    if(what.rfind("stop:",0)!=0)return "move_trace_bad_command";
    const std::string label=what.substr(5);recording=false;
    if(label.empty()||label.size()>32)return "move_trace_bad_label";
    for(char ch:label)if(!isalnum(static_cast<unsigned char>(ch))&&ch!='_'&&ch!='-')return "move_trace_bad_label";
    const std::string path=std::string(twin::ModuleDirectory())+"\\aimp-agent\\move-trace-"+label+".csv";
    FILE* f=nullptr;if(fopen_s(&f,path.c_str(),"w")||!f)return "move_trace_no_file";
    fprintf(f,"us,steps");
    for(const char* who:{"own","copy"})for(const char* what2:{"x","y","z","yaw","low","sprints","mode","lx","ly","lz","rx","ry","rz"})fprintf(f,",%s_%s",who,what2);
    fprintf(f,",tx,ty,tz,ownerStick,copyStick,off,behind,received,applied,corrections,steered,walkIns,stalls,neutral,ownerHeld,copyHeld,placed,inX,inY,inZ,outX,outZ,dt,wallMs,calls,drives,denied,refused,blocked,action,cmode,goalX,goalZ,dthread,capsuleM\n");
    for(const auto& r:rows){fprintf(f,"%lld,%u",static_cast<long long>(r.at),r.steps);Print(f,r.own);Print(f,r.copy);
        fprintf(f,",%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.3f,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",r.target[0],r.target[1],r.target[2],r.ownerStick,r.copyStick,r.off,r.behind,
            r.received,r.applied,r.corrections,r.steered,r.walkIns,r.stalls,r.neutral,r.ownerHeld,r.copyHeld,unsigned(r.placed));
        const auto& d=r.drive;fprintf(f,",%.4f,%.4f,%.4f,%.4f,%.4f,%.5f,%.2f,%u,%u,%u,%u,%u,%06X,%u,%.4f,%.4f,%u,%.3f\n",d.in[0],d.in[1],d.in[2],d.out[0],d.out[1],d.dt,d.wallMs,
            d.calls,d.drives,d.denied,d.refused,d.blocked,d.action,d.mode,d.target[0],d.target[1],d.thread,d.capsuleM);}
    fclose(f);
    const std::string npcs=std::string(twin::ModuleDirectory())+"\\aimp-agent\\npc-trace-"+label+".csv";
    if(fopen_s(&f,npcs.c_str(),"w")||!f)return "move_trace_no_file";
    fprintf(f,"us,npc,n_x,n_y,n_z,n_yaw,delay,drawn,waited,d_x,d_y,d_z,how\n");
    for(const auto& q:npcRows)fprintf(f,"%lld,%08X:%08X,%.4f,%.4f,%.4f,%.4f,%u,%u,%u,%.4f,%.4f,%.4f,%u\n",static_cast<long long>(q.at),q.leaf,q.parent,q.root[0],q.root[1],q.root[2],q.yaw,unsigned(q.delay),q.drawn,q.waited,q.seen[0],q.seen[1],q.seen[2],unsigned(q.how));
    fclose(f);return "move_trace_written";
}
}

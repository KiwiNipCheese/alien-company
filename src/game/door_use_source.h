#pragma once
#include "game/door_catalog.h"
namespace aimp::door_use_source {
// Door_Package/USE_PanelIcon/Use/UI_Icon_1 -> used -> directional
// Door_Mechanism.Interact -> UseMechanism -> sibling Door.request_open.
// The eventual request must ALSO retain this native start in its ancestry.
inline bool DoorForIcon(const entity_path::Path& icon,entity_path::Path& door){
    door={};if(icon.count<4||icon.count>icon.Capacity||icon.ids[icon.count-1]!=0x447656CD||
        icon.ids[icon.count-2]!=0x4A4F83D5)return false;
    door=icon;--door.count;door.ids[door.count-1]=0x11C160BD;door.ids[door.count]=0;
    return door_catalog::Index(door)>=0;
}
template<class Read> bool DescendsFrom(uint32_t trigger,uint32_t source,Read read){
    uint32_t visited[32]{};unsigned count=0;
    while(trigger&&count<32){
        for(unsigned i=0;i<count;++i)if(visited[i]==trigger)return false;
        visited[count++]=trigger;uint32_t refs=0,next=0;
        if(!read(trigger+0x24,&refs)||!refs)return false;
        if(trigger==source)return true;
        if(!read(trigger+0xC,&next))return false;trigger=next;
    }
    return false;
}
}

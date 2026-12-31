#pragma once
#include "game/door_catalog.h"
#include <cstdint>
namespace aimp::access_catalog {
// Door access state that the host owns.
//
// Switches: the persistent LogicSwitch entities inside every catalogued
// Door_Package (the Door leaf 11C160BD under a package instance). Their byte at
// entity+0x20 is what DoorStatus, the panels and the package's IsUsable read.
// The paths are derived from the 96-door allowlist; an instance whose switch is
// deleted or of another type simply does not resolve (the native vtable check
// in access_native.cpp is the proof, not this table).
//   package/IsLocked 2DFF01B2, package/IsPowered 1EAC0E52,
//   package/<side>/IsLocked 09DE34AE for both mechanism sides (FC88C96B and
//   22032089 are the two Door_Mechanism instances of the Door_Package
//   composite; tool_catalog.h names one of each as hacking stations).
enum class Kind : uint8_t {PackageLocked=0,PackagePowered=1,MechanismLockA=2,MechanismLockB=3};
inline constexpr unsigned KindsPerDoor=4;
// Sized by the per-level door capacity (game/active_level.h), so the wire bitmap
// is fixed for every level; entries past the active level's door count never resolve.
inline constexpr unsigned Count=door_catalog::Capacity*KindsPerDoor;
inline constexpr uint32_t DoorLeaf=0x11C160BD,PackageLock=0x2DFF01B2,PackagePower=0x1EAC0E52,
    MechanismLock=0x09DE34AE,SideA=0xFC88C96B,SideB=0x22032089;
// Door kinds by their authored leaf (door_catalog.h comments).
enum class DoorKind : uint8_t {Package,Iris,FloorVent,LowVent,Lift,Other};
inline DoorKind KindOfDoor(unsigned door){
    if(door>=door_catalog::Count())return DoorKind::Other;
    const auto& p=door_catalog::Paths()[door];const auto leaf=p.ids[p.count-1];
    switch(leaf){
    case 0x11C160BD:return DoorKind::Package;
    case 0xA048A126:return DoorKind::Iris;
    case 0xA8318D65:return DoorKind::FloorVent;
    case 0xDAA7C5B0:return DoorKind::LowVent;
    case 0x5890C236:return DoorKind::Lift;
    default:return DoorKind::Other;
    }
}
inline const char* DoorKindName(DoorKind k){
    switch(k){case DoorKind::Package:return "package";case DoorKind::Iris:return "iris";case DoorKind::FloorVent:return "floor_vent";
    case DoorKind::LowVent:return "low_vent";case DoorKind::Lift:return "lift";default:return "other";}
}
// A friend's local open of this door may become a request the host decides.
// Lift doors belong to the lift logic (a ride is relayed separately).
inline bool Requestable(unsigned door){const auto k=KindOfDoor(door);return k!=DoorKind::Lift&&k!=DoorKind::Other;}
inline bool Requestable(const entity_path::Path& path){const int i=door_catalog::Index(path);return i>=0&&Requestable(unsigned(i));}
inline bool PackageDoor(unsigned door){return KindOfDoor(door)==DoorKind::Package;}
inline unsigned DoorOf(unsigned index){return index/KindsPerDoor;}
inline Kind KindOf(unsigned index){return Kind(index%KindsPerDoor);}
inline bool Mechanism(unsigned index){const auto k=KindOf(index);return k==Kind::MechanismLockA||k==Kind::MechanismLockB;}
inline bool Path(unsigned index,entity_path::Path& out){
    out={};const unsigned door=DoorOf(index);if(index>=Count||!PackageDoor(door))return false;
    out=door_catalog::Paths()[door];--out.count;out.ids[out.count]=0;   // the package instance
    switch(KindOf(index)){
    case Kind::PackageLocked:out.ids[out.count++]=PackageLock;break;
    case Kind::PackagePowered:out.ids[out.count++]=PackagePower;break;
    case Kind::MechanismLockA:out.ids[out.count++]=SideA;out.ids[out.count++]=MechanismLock;break;
    case Kind::MechanismLockB:out.ids[out.count++]=SideB;out.ids[out.count++]=MechanismLock;break;
    }
    return true;
}
inline const char* KindName(Kind k){
    switch(k){case Kind::PackageLocked:return "package_locked";case Kind::PackagePowered:return "package_powered";
    case Kind::MechanismLockA:return "mechanism_a_locked";case Kind::MechanismLockB:return "mechanism_b_locked";}return "?";
}
// What a friend's own interaction may ask the host to do. Everything else a
// friend's game writes to these switches is its own script running ahead or
// behind the host's: refused locally, the host's value arrives instead.
//   mechanism lock -> false: keycard swipe, keypad code, lever, button, hack
//   package power  -> true: rewired door power (DOOR_SYSTEM on)
inline bool RequestableWrite(unsigned index,bool value){
    if(index>=Count)return false;const auto k=KindOf(index);
    if(Mechanism(index))return !value;
    return k==Kind::PackagePowered&&value;
}
// The host's reach for a mechanism use: the copy within this many metres of the
// door's root (panels sit beside the frame; the copy trails its owner by up to
// a few hundred ms).
inline constexpr float MechanismReachM=4.0f,LocalCaptureReachM=3.5f;
}

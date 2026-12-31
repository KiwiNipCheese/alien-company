#pragma once
// FROZEN copy of the hand-pinned TECH_COMMS table this file replaced, kept only for
// tools/test_level_manifest.cpp, which asserts the generated TECH_COMMS manifest reproduces it byte for byte.
#include "game/entity_path.h"

namespace aimp::pinned::pickup_catalog {
// Generated from cached TECH_COMMS COMMANDS.PAK authored graph, root4AF05BFE.
// Entity JSON SHA256 63d5b050349f60ce9fc75d8ce0e19b0202ec5597ed1c1f0cb086579476bb05e3.
// A spawner path identifies its retained runtime root, never a random spawn ID.
struct Entry {entity_path::Path path;bool spawner;};
inline constexpr Entry Entries[]={
    {{5,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0x0161373D,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / GCIP_WorldPickup_6 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0x171A1F47,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / GCIP_WorldPickup_5 / PickupSpawner_GCIP
    {{7,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0x1B153480,0x32DE9481,0x66FED9A1,0xE2835CFB}},false}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / SecurityConveyor_Flipped_1 / high_voltage_battery_1 / pickup_common_1 / AddPickupToInventory
    {{5,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0x44939B36,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / GCIP_WorldPickup_3 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0x9550CFDE,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / GCIP_WorldPickup_1 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0x9CEEB259,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / GCIP_WorldPickup_8 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0xA57140EE,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / GCIP_WorldPickup_4 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0xE8AEA1E5,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / GCIP_WorldPickup_2 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0xEE09C0B6,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / GCIP_WorldPickup_7 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x95AD3163,0x3BBA681A,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / GCIP_WorldPickup_6 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x95AD3163,0x6D059AB7,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / GCIP_WorldPickup_3 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x95AD3163,0xB02FB134,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / GCIP_WorldPickup_1 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x95AD3163,0xC719A901,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / GCIP_WorldPickup_2 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x95AD3163,0xC98806C5,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / GCIP_WorldPickup_4 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0x95AD3163,0xEB922252,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / GCIP_WorldPickup_5 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD6D26FC1,0x29FF9638,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / GCIP_WorldPickup_1 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD6D26FC1,0x9229C3B2,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / GCIP_WorldPickup_8 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD6D26FC1,0xA03A222E,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / GCIP_WorldPickup_6 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD6D26FC1,0xAE4BCB5B,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / GCIP_WorldPickup_7 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x046DAF9D,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_9 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x04F074E2,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_5 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x0A7F38C6,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_10 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x177E62E8,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_3 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x214FA0B6,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_39 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x237DBD17,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_26 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x273FBD2D,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_19 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x2774AB90,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_44 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x2AD96E0A,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_35 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x2CEB3964,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_34 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x33A2A04C,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_12 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x349B025E,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_6 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x35F1E94C,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_27 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x431A9129,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_33 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x4401E07F,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_41 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x44201485,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_21 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x4624D112,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_13 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x479A838A,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_7 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x4FFD3D93,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_32 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x593FA5E2,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_43 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x5FA13570,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_20 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x66163AC7,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_1 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x66C69C80,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_16 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x6DC2E802,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_2 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x75ADB1F0,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_38 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x82B1BEC2,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_31 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0x85CB3475,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_40 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xA1F7F8B9,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_8 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xA2470183,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_15 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xA9A9EF2D,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_17 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xAAFD17DD,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_25 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xB33CECDE,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_23 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xBC4D204D,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_30 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xC04B947B,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_42 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xC50ACEC0,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_14 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xCDD7FF87,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_37 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xD12742D1,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_36 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xD9E7F336,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_24 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xF780327E,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_28 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xF8ECCA87,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_11 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xFB2B877B,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_4 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xFF38E143,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_18 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xFFB98EAE,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_29 / PickupSpawner_GCIP
    {{5,{0x4AF05BFE,0x2A690B1C,0xD8A40C3B,0xFFDEB7FB,0xEE103184}},true}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / GCIP_WorldPickup_22 / PickupSpawner_GCIP
};
inline constexpr unsigned Count=sizeof(Entries)/sizeof(Entries[0]);
inline int Index(const entity_path::Path& p){for(unsigned i=0;i<Count;++i){const auto& q=Entries[i].path;if(p.count==q.count&&p.ids==q.ids)return int(i);}return -1;}
}

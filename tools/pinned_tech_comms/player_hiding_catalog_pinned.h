#pragma once
// FROZEN copy of the hand-pinned TECH_COMMS table this file replaced, kept only for
// tools/test_level_manifest.cpp, which asserts the generated TECH_COMMS manifest reproduces it byte for byte.
#include "game/entity_path.h"
namespace aimp::pinned::player_hiding_catalog {
// Retail TECH_COMMS COMMANDS.PAK SHA256 42fd34d7faf7ea9a22b961d7c6a0c12700fa90327ca1f796f445cc958ecbdd3a.
// Exact authored instances of Hiding_logic common behavior7A026F28, including
// shared High/Low and independent trolley/cupboard instances. Membership does
// not assert that the instance is loaded or its animation is currently available.
inline constexpr entity_path::Path Paths[] = {
    {5,{0x4AF05BFEu,0x2A690B1Cu,0x69191075u,0xEFB20D17u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Hiding_logic_shared_1 / Hiding_logic_common_1 / LowMoFo
    {5,{0x4AF05BFEu,0x2A690B1Cu,0x69191075u,0xEFB20D17u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Hiding_logic_shared_1 / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x0868147Du,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x0868147Du,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x0A61C115u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding_1 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x0A61C115u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding_1 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x0B432AE4u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding05 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x0B432AE4u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding05 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x1CC6B648u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding04 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x1CC6B648u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding04 / Hiding_Door / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x374E6BD8u,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Trolley_1 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x374E6BD8u,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Trolley_1 / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x3D83A58Cu,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding07 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x3D83A58Cu,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding07 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x3E5B265Fu,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding02 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x3E5B265Fu,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding02 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x4284BB7Du,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding_2 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x4284BB7Du,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding_2 / Hiding_Door / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x55E956D7u,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Trolley_2 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x55E956D7u,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Trolley_2 / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x5E74DCD4u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding08 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x5E74DCD4u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding08 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x78FFB5E8u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding09 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x78FFB5E8u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding09 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x8DD58C5Du,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding_3 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0x8DD58C5Du,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding_3 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0xA42AB8D6u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding11 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0xA42AB8D6u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding11 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0xBDE40E5Fu,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding01 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0xBDE40E5Fu,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding01 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0xBF86F080u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding03 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x729B5F5Cu,0xBF86F080u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Security_Checkpoint_Section_1 / Hiding_Cupboard_Freestanding03 / Hiding_Door / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x04DDCECFu,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Trolley_6 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x04DDCECFu,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Trolley_6 / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x287C9DAAu,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Cupboard_Freestanding_1 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x287C9DAAu,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Cupboard_Freestanding_1 / Hiding_Door / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x48660A04u,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Trolley_5 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x48660A04u,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Trolley_5 / Hiding_logic_common_1 / High
    {8,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x6F4A6F27u,0xF460E0F3u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Cupboard_1 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {8,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x6F4A6F27u,0xF460E0F3u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Cupboard_1 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x78A8D13Au,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Cupboard_Freestanding_2 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x78A8D13Au,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Cupboard_Freestanding_2 / Hiding_Door / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x7DEF97D9u,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Trolley_2 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x7DEF97D9u,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Trolley_2 / Hiding_logic_common_1 / High
    {8,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x856427F8u,0xF460E0F3u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Cupboard_2 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {8,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x856427F8u,0xF460E0F3u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Cupboard_2 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x99D448F6u,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Trolley_4 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0x99D448F6u,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Trolley_4 / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0xAE3C77AAu,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Trolley_3 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0xAE3C77AAu,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Trolley_3 / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0xE8A4E29Du,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0x95AD3163u,0xE8A4E29Du,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / InternalComms_Section_1 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0x51E966C9u,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Trolley_2 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0x51E966C9u,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Trolley_2 / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0x86D3D672u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_Freestanding_1 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0x86D3D672u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_Freestanding_1 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0x8FDF708Bu,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_Freestanding_3 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0x8FDF708Bu,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_Freestanding_3 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0x980B2B48u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_Freestanding_2 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0x980B2B48u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_Freestanding_2 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xB1DA6BE9u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_Freestanding_4 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xB1DA6BE9u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_Freestanding_4 / Hiding_Door / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xBB0D79C4u,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Trolley_1 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xBB0D79C4u,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Trolley_1 / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xC7B309F0u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_Freestanding_6 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xC7B309F0u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_Freestanding_6 / Hiding_Door / Hiding_logic_common_1 / High
    {8,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xE7AE7990u,0xF460E0F3u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_2 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {8,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xE7AE7990u,0xF460E0F3u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_2 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / High
    {8,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xE86503A4u,0xF460E0F3u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_1 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {8,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xE86503A4u,0xF460E0F3u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Cupboard_1 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xF7FDBE2Bu,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Trolley_1 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0xD6D26FC1u,0xF7FDBE2Bu,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Array_ControlRoom_Section_1 / Hiding_Trolley_1 / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x20724E35u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x20724E35u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x33D10D04u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding_4 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x33D10D04u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding_4 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x359A58DDu,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding03 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x359A58DDu,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding03 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x3E3FF7B7u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding05 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x3E3FF7B7u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding05 / Hiding_Door / Hiding_logic_common_1 / High
    {6,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x414E5F64u,0x39D94935u,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Trolley_1 / Hiding_logic_common_1 / LowMoFo
    {6,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x414E5F64u,0x39D94935u,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Trolley_1 / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x4685AA2Cu,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding08 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x4685AA2Cu,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding08 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x4B69806Du,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding_3 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x4B69806Du,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding_3 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x60E24DF1u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding07 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x60E24DF1u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding07 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x635BF173u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding04 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x635BF173u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding04 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x85F62914u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding02 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0x85F62914u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding02 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0xA65F09B8u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding01 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0xA65F09B8u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding01 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0xE081608Bu,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding_1 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0xE081608Bu,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding_1 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0xF7A8F1C7u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding07 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0xF7A8F1C7u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding07 / Hiding_Door / Hiding_logic_common_1 / High
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0xF835B732u,0x758A4070u,0x26CBFDCBu,0x57E3ABD8u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding_2 / Hiding_Door / Hiding_logic_common_1 / LowMoFo
    {7,{0x4AF05BFEu,0x2A690B1Cu,0xD8A40C3Bu,0xF835B732u,0x758A4070u,0x26CBFDCBu,0xDEF5FEC9u}}, // ENVIRONMENT_Comms_1 / Reception_Section_1 / Hiding_Cupboard_Freestanding_2 / Hiding_Door / Hiding_logic_common_1 / High
};
inline constexpr unsigned Count=sizeof(Paths)/sizeof(Paths[0]);
inline bool Same(const entity_path::Path& a,const entity_path::Path& b){return a.count==b.count&&a.ids==b.ids;}
inline int Index(const entity_path::Path& p){for(unsigned i=0;i<Count;++i)if(Same(Paths[i],p))return int(i);return -1;}
inline int Parent(const entity_path::Path& p,uint32_t leaf){if(p.count<2||p.ids[p.count-1]!=leaf)return -1;auto parent=p;parent.ids[--parent.count]=0;return Index(parent);}
inline constexpr uint32_t Nearest=0x5C56E569u,Invisible=0xEB72150Fu;
struct Flag {uint32_t leaf;uint8_t bit;};
inline constexpr Flag Flags[]={{0x061A1B20u,13},{0x7D0E002Au,13},{0x6E4011ACu,14},{0x296AF3BBu,14},
    {0xE27403BDu,21},{0x49808DAFu,21},{0xD56A5319u,31},{0xD7D587D9u,31}};
inline constexpr uint32_t FlagMask=(1u<<13)|(1u<<14)|(1u<<21)|(1u<<31);
inline constexpr uint32_t Enter=0x99446DBBu,Idle=0x63C31255u,Exit=0x4B140314u;
}

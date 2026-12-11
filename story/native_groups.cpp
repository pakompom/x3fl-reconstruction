#include "native_commands.hpp"
#include "program.hpp"

namespace x3fl::story {
namespace {

// Linux 0x082a5480 | Windows 0x005a8288
constexpr std::string_view kSeCommands[] = {
#define X(id, name, handler) #name,
#include "se_commands.inc"
#undef X
};

// Linux 0x082a5000 | Windows 0x005a7e78
constexpr std::string_view kB3dCommands[] = {
#define X(id, name) #name,
#include "scene_commands.inc"
#undef X
};

// Linux 0x082a4f60 | Windows 0x005a8128
constexpr std::string_view kPCommands[] = {
#define X(id, name) #name,
#include "p_commands.inc"
#undef X
};

// Linux 0x082a5400 | Windows 0x005a8510
constexpr std::string_view kTiCommands[] = {
    "TI_Delay",
    "TI_DelayRandom",
    "TI_GetAbsTime",
    "TI_CmpTime",
    "TI_WaitForStart",
    "TI_WaitForInterrupt",
    "TI_WaitRandomForInterrupt",
    "TI_Interrupt",
    "TI_GetLastFrameDelay",
    "TI_SetTimeWarpFactor",
    "TI_GetTimeWarpFactor",
    "TI_GetTimeWarpMultiplier",
    "TI_AddTime",
    "TI_SetAbsTime",
    "TI_GetRealTime",
    "TI_ReadSystemClock",
};

// Linux 0x082a5340 | Windows 0x005a81e8
constexpr std::string_view kSfxCommands[] = {
#define X(id, name) #name,
#include "sfx_commands.inc"
#undef X
};

// Linux 0x082a52e0 | Windows 0x005a81a8
constexpr std::string_view kMovCommands[] = {
#define X(id, name) #name,
#include "mov_commands.inc"
#undef X
};

// Linux 0x082a7f08 | Windows 0x005a5d78
constexpr std::string_view kGsCommands[] = {
    "GS_Route", "GS_RouteDist", "GS_RouteLen", "GS_SetSectorOwner", "GS_AddGate", "GS_RemoveGate",
};

// Linux 0x082a7420 | Windows 0x005a6098
constexpr std::string_view kSaCommands[] = {
#define X(id, name) #name,
#include "sa_commands.inc"
#undef X
};

// Linux 0x082a4e20 | Windows 0x005a7d60
constexpr std::string_view kX2Commands[] = {
#define X(id, name) #name,
#include "x2_commands.inc"
#undef X
};

// Linux 0x082a7b40 | Windows 0x005a5d98
constexpr std::string_view kInsCommands[] = {
#define X(id, name) #name,
#include "ins_commands.inc"
#undef X
};

} // namespace

// StoryVM_Init precedes the x3config load in CL_GameMain. Linux 0x0809dee0, 0x08052fd0 | Windows 0x004b8ff0, 0x00476c60
const NativeGroups& configurationNativeGroups() {
    static const NativeGroups groups = [] {
        NativeGroups registered{};
        registered[NativeGroup::SE] = kSeCommands;
        return registered;
    }();
    return groups;
}

// Registration order in CL_GameMain. Linux 0x08052fd0 | Windows 0x00476c60
const NativeGroups& shippedNativeGroups() {
    static const NativeGroups groups = [] {
        auto registered = configurationNativeGroups();
        registered[NativeGroup::B3D] = kB3dCommands;
        registered[NativeGroup::P] = kPCommands;
        registered[NativeGroup::TI] = kTiCommands;
        registered[NativeGroup::SFX] = kSfxCommands;
        registered[NativeGroup::MOV] = kMovCommands;
        registered[NativeGroup::GS] = kGsCommands;
        registered[NativeGroup::SA] = kSaCommands;
        registered[NativeGroup::X2] = kX2Commands;
        registered[NativeGroup::INS] = kInsCommands;
        return registered;
    }();
    return groups;
}

} // namespace x3fl::story

#include "game/profile.hpp"
#include "native_commands.hpp"
#include "story/program.hpp"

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

// Preserve the dispatch IDs used by the shared handlers and AOT compiler.
// A missing command leaves a hole that the name linker skips at load time.
template <std::size_t N, class... Id> constexpr auto without(const std::string_view (&names)[N], Id... ids) {
    auto result = std::to_array(names);
    ((result[ids] = {}), ...);
    return result;
}

constexpr auto kEarlierScene =
    without(kB3dCommands, B3D_InstSetQualityModifierRecursive, B3D_InstGetQualityModifier);
constexpr auto kTcSe = without(kSeCommands, SE_GetFramerate, SE_GetMemUsage, SE_GetStoryTasks);
constexpr auto kTcP = without(kPCommands, P_GetSysViewDistance, P_SetSysViewDistance);
constexpr auto kTcSa =
    without(kSaCommands, SA_GetGlobalParameterNames, SA_ReloadGlobalParameters, SA_GetGTypeCodeByName);
constexpr auto kTcIns = without(kInsCommands, INS_BuildGalaxyMapPos, INS_GetGalaxyMapPos);

NativeGroups configurationGroups(GameEdition edition) {
    NativeGroups groups{};
    if (edition == GameEdition::TC) {
        groups[SE] = kTcSe;
    } else {
        groups[SE] = kSeCommands;
    }
    return groups;
}

NativeGroups allGroups(GameEdition edition) {
    auto groups = configurationGroups(edition);
    groups[B3D] = kB3dCommands;
    groups[P] = kPCommands;
    groups[TI] = kTiCommands;
    groups[SFX] = kSfxCommands;
    groups[MOV] = kMovCommands;
    groups[GS] = kGsCommands;
    groups[SA] = kSaCommands;
    groups[X2] = kX2Commands;
    groups[INS] = kInsCommands;
    if (edition == GameEdition::FL) {
        groups[X2] = groups[X2].first(X2_GetModName);
    } else {
        groups[B3D] = kEarlierScene;
    }
    if (edition == GameEdition::TC) {
        groups[P] = kTcP;
        groups[SA] = kTcSa;
        groups[INS] = kTcIns;
    }
    return groups;
}

} // namespace

// StoryVM_Init registers only the SE group before x3config.
const NativeGroups& configurationNativeGroups() {
    static const auto tc = configurationGroups(GameEdition::TC);
    static const auto later = configurationGroups(GameEdition::AP);
    return gameEdition() == GameEdition::TC ? tc : later;
}

// Registration in CL_GameMain. Windows TC 0x00403690, AP 0x00402780, FL 0x00476c60
const NativeGroups& shippedNativeGroups() {
    static const auto tc = allGroups(GameEdition::TC);
    static const auto ap = allGroups(GameEdition::AP);
    static const auto fl = allGroups(GameEdition::FL);
    return gameEdition() == GameEdition::TC ? tc : gameEdition() == GameEdition::AP ? ap : fl;
}

} // namespace x3fl::story

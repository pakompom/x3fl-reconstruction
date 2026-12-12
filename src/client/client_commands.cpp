#include "exit.hpp"
#include "galaxy_import.hpp"
#include "game.hpp"
#include "save/game_save.hpp"
#include "story/native/native_commands.hpp"

namespace x3fl::client {

namespace InputFlag = system::InputFlag;
namespace RenderFlag = system::RenderFlag;

namespace {
using story::NativeResult;
using story::nativeReturn;
using story::Value;
using enum story::NativeAction;

class ArgumentsView {
public:
    ArgumentsView(const story::Program& sourceProgram, std::span<const Value> arguments)
        : program(sourceProgram), values(arguments) {}

    int integer(std::size_t index) const {
        if (index >= values.size()) {
            return 0;
        }
        const auto& value = values[index];
        if (const auto address = value.getIf<story::ReturnAddress>()) {
            return static_cast<std::int32_t>(address->pc);
        }
        return story::nativeIntegerOrStringOffset(value);
    }

    std::optional<std::string_view> string(std::size_t index) const {
        return index < values.size() ? story::stringValue(program, values[index]) : std::nullopt;
    }

    bool truth(std::size_t index) const {
        return index < values.size() && story::truth(values[index]);
    }

    std::string text(std::size_t index) const {
        return std::string(string(index).value_or(""));
    }

private:
    const story::Program& program;
    std::span<const Value> values;
};

NativeResult optionalText(const std::optional<std::string>& text) {
    return {Return, text ? Value(*text) : Value(0)};
}
}

// Linux 0x0805f4c0 | Windows 0x004b4040
NativeResult Game::P_SysCall(std::uint16_t command, std::span<const Value> values) {
    ArgumentsView arguments(*program_, values);
    switch (command) {
    case story::P_LoadLocation:
        return nativeReturn(1); // P_LoadLocation is a successful stub in both native dispatchers.
    case story::P_Leave:
        P_Leave(arguments.integer(0));
    case story::P_PrepareInterruption:
        movies.pause();
        break;
    case story::P_GetSysFlags:
        return nativeReturn(static_cast<std::int32_t>(settings.flags));
    case story::P_SetSysFlags:
        settings.flags = arguments.integer(0);
        return nativeReturn(static_cast<std::int32_t>(settings.flags));
    case story::P_GetSysD3DFlags:
        return nativeReturn(static_cast<std::int32_t>(settings.renderFlags));
    case story::P_SetSysD3DFlags:
        settings.renderFlags = arguments.integer(0);
        return nativeReturn(static_cast<std::int32_t>(settings.renderFlags));
    case story::P_GetSysD3DFlags2:
        return nativeReturn(static_cast<std::int32_t>(settings.renderFlags2));
    case story::P_SetSysD3DFlags2:
        settings.renderFlags2 = arguments.integer(0);
        return nativeReturn(static_cast<std::int32_t>(settings.renderFlags2));
    case story::P_GetSysViewDistance:
        return nativeReturn(settings.viewDistance);

    case story::P_SetSysViewDistance:
        settings.viewDistance = arguments.integer(0);
        if (settings.viewDistance <= 0) {
            settings.renderFlags |= RenderFlag::AutomaticQualityControl;
        } else {
            settings.renderFlags &= ~RenderFlag::AutomaticQualityControl;
        }
        return nativeReturn(settings.viewDistance);

    case story::P_GetSysShaderQuality:
        return nativeReturn(settings.shaderQuality);
    case story::P_GetSysProfilingFlags:
        return nativeReturn(static_cast<std::int32_t>(settings.profilingFlags));
    case story::P_SetSysProfilingFlags:
        settings.profilingFlags = arguments.integer(0);
        return nativeReturn(static_cast<std::int32_t>(settings.profilingFlags));
    case story::P_ViewEBMFullscreen:
        return nativeReturn(
            loading.P_ViewEBMFullscreen(arguments.string(0).value_or(""), arguments.integer(1)));
    case story::P_ViewLoadingScreen:
        return nativeReturn(loading.P_ViewLoadingScreen(arguments.string(0), arguments.integer(1),
                                                        arguments.integer(2) != 0));
    case story::P_InitLoadingScreen:
        loading.P_InitLoadingScreen();
        break;
    case story::P_ShowNextLoadingScreen:
        loading.P_ShowNextLoadingScreen();
        break;
    case story::P_ClearScreen:
        loading.P_ClearScreen();
        break;
    case story::P_GetLocalizedKey:
        return optionalText(video.queuedKeyText());
    case story::P_GetKeyName:
        return optionalText(
            formatKey(static_cast<std::uint16_t>(arguments.integer(0)), arguments.integer(1)));
    case story::P_GetJoySensitivity:
        return nativeReturn(settings.joySensitivity);
    case story::P_SetJoySensitivity:
        settings.joySensitivity = arguments.integer(0);
        break;
    case story::P_GetJoyDeadzone:
        return nativeReturn(settings.joyDeadzone);

    case story::P_SetJoyDeadzone:
        settings.S_SetJoystickDeadzone(arguments.integer(0));
        video.setJoystickDeadzone(settings.joyDeadzone);
        break;

    case story::P_GetJoyAxisDeadzone:
        return nativeReturn(settings.S_GetJoystickAxisDeadzone(arguments.integer(0)));
    case story::P_SetJoyAxisDeadzone:
        settings.S_SetJoystickAxisDeadzone(arguments.integer(0), arguments.integer(1));
        break;
    case story::P_GetSysIORequirements:
        return nativeReturn(static_cast<std::int32_t>(settings.ioRequirements));

    case story::P_SetSysIORequirements: {
        const std::uint32_t liveBits =
            InputFlag::InvertMouseTilt | InputFlag::InvertStickPitch | InputFlag::InvertStickYaw;
        settings.ioRequirements = arguments.integer(0);
        video.input.flags = (video.input.flags & ~liveBits) | (settings.ioRequirements & liveBits);
        break;
    }

    default:
        if (services.report) {
            services.report("Undefined P system call " + std::to_string(command));
        }
    }
    return nativeReturn();
}

// Linux 0x080565c0 | Windows 0x00479b50
Value Game::X2_LoadSaveNames() const {
    auto titles = save::listSlots(saveDirectory());
    auto result = story::makeArray();
    // ORIGINAL_BEHAVIOR: Even an empty profile exports as 13 initialized cells.
    result->elements.resize(titles.size());
    for (std::size_t i = 0; i < titles.size(); ++i) {
        if (!titles[i]) {
            continue;
        }
        const auto& slot = *titles[i];
        auto row = story::makeArray();
        row->elements.assign(
            {slot.gameName, slot.secondName, slot.saveParameter, slot.compileMarker, slot.modifiedTime});
        result->elements[i] = row;
    }
    return result;
}

// Linux 0x08058bc0 | Windows 0x0047b680
NativeResult Game::X2_SysCall(std::uint16_t command, std::span<const Value> values) {
    ArgumentsView arguments(*program_, values);
    switch (command) {
    case story::X2_Save:
        if (state.current.location == Location::Intro) {
            return nativeReturn();
        }
        state.flags |= ClientState::SaveRequested;
        state.saveSlot = arguments.integer(0);
        state.gameName = arguments.text(1);
        state.secondName = arguments.text(2);
        state.saveParameter = arguments.integer(3);
        state.saveOptions = arguments.integer(4);
        return nativeReturn(1);

    case story::X2_LoadSaveNames:
        return {Return, X2_LoadSaveNames()};
    case story::X2_CaptureFrame:
        state.screenshotPending = true;
        break;
    case story::X2_XMLImportGalaxy:
        return {Return, X2_XMLImportGalaxy(arguments.string(0).value_or(""), arguments.integer(1),
                                           data.objects, services.report)};
    case story::X2_SetPause:
        state.flags |= ClientState::Paused;
        movies.pause();
        break;
    case story::X2_SetNextLocation:
        state.next = {static_cast<Location>(arguments.integer(0)), arguments.integer(1),
                      arguments.integer(2)};
        break;
    case story::X2_SetStringParameter:
        state.storyString = arguments.string(0);
        break;
    case story::X2_GetStringParameter:
        return optionalText(state.storyString);
    case story::X2_SetInputModeMask:
        settings.inputModeMask = arguments.integer(0);
        break;
    case story::X2_GetInputModeMask:
        return nativeReturn(static_cast<std::int32_t>(settings.inputModeMask));

    case story::X2_GetScreenDebugLine: {
        auto index = static_cast<unsigned>(arguments.integer(0));
        if (index < settings.debugLines.size()) {
            return {Return, settings.debugLines[index]};
        }
        break;
    }

    case story::X2_SetScreenDebugLine: {
        auto index = static_cast<unsigned>(arguments.integer(0));
        if (index < settings.debugLines.size()) {
            settings.debugLines[index] = arguments.string(1).value_or("").substr(0, 255);
        }
        break;
    }

    case story::X2_StartBenchmarkScene:
        state.benchmark.start(arguments.integer(0), time.gameTimeMs, settings.profilingFlags);
        break;
    case story::X2_StopBenchmarkScene:
        state.benchmark.stop(time.gameTimeMs, settings.profilingFlags);
        break;
    case story::X2_SetGameState:
        settings.gameState = arguments.integer(0);
        break;
    case story::X2_GetGameState:
        return nativeReturn(settings.gameState);
    // TC 0x00407fe0, AP 0x00406de0. A missing mod returns integer zero.
    case story::X2_GetModName:
        if (!settings.modNames.empty()) {
            return {Return, settings.modNames.front()};
        }
        return nativeReturn();
    case story::X2_GetSaveDevices:
        // ORIGINAL_DEVIATION: Retail allocates an empty array then replaces it with integer zero.
        // Return zero directly to avoid the temporary allocation.
        return nativeReturn();
    case story::X2_IsXboxPadConnected:
        return nativeReturn(video.xboxPadConnected());
    case story::X2_ShowGamepadTextInput:
        return nativeReturn(services.showGamepadText &&
                            services.showGamepadText(arguments.string(0).value_or(""),
                                                     std::max(0, arguments.integer(1)), arguments.string(2),
                                                     arguments.truth(3)));
    case story::X2_GetLastGamepadTextInput:
        return optionalText(services.lastGamepadText ? services.lastGamepadText() : std::nullopt);
    case story::X2_GetDefaultProfile:
        // ORIGINAL_BUG: The getter ignores the selected profile.
        return {Return, std::string("default")};
    case story::X2_SetDefaultProfile:
        settings.defaultProfile = arguments.text(0);
        break;
    case story::X2_GetControlMatrix:
        return nativeReturn(state.matrix.X2_GetControlMatrix(arguments.integer(0), arguments.integer(1),
                                                             arguments.integer(2)));
    case story::X2_SetControlMatrix:
        state.matrix.X2_SetControlMatrix(arguments.integer(0), arguments.integer(1), arguments.integer(2),
                                         arguments.integer(3));
        break;
    case story::X2_SetModifierButton:
        state.matrix.X2_SetModifierButton(arguments.integer(0), arguments.integer(1));
        break;

    case story::X2_UpdateCursorSteering:
        state.cursor.X2_UpdateCursorSteering(arguments.integer(0), arguments.integer(1), arguments.integer(2),
                                             arguments.integer(3));
        world.weapons.lasers.cursorSteering = state.cursor.flags != 0;
        break;

    case story::X2_IsStartModeAvailable: {
        const auto mask = static_cast<std::uint32_t>(arguments.integer(0));
        return nativeReturn((settings.availableStartModes & mask) == mask);
    }

    case story::X2_SetStartModeAvailable:
        if (arguments.integer(1)) {
            settings.availableStartModes |= arguments.integer(0);
        } else {
            settings.availableStartModes &= ~static_cast<std::uint32_t>(arguments.integer(0));
        }
        break;

    case story::X2_SaveStringToRegistry:
        return nativeReturn(registry_.S_WriteRegistryString(arguments.text(0), arguments.text(1)));
    case story::X2_ReadStringFromRegistry:
        return optionalText(registry_.S_ReadRegistryString(arguments.text(0)));
    case story::X2_SaveIntToRegistry:
        return nativeReturn(registry_.S_WriteRegistryInt(arguments.text(0), arguments.integer(1)));
    case story::X2_ReadIntFromRegistry:
        return nativeReturn(registry_.S_ReadRegistryInt(arguments.text(0)));

    case story::X2_SetRunInBackground:
        if (arguments.truth(0)) {
            video.input.flags |= InputFlag::RunInBackground;
        } else {
            video.input.flags &= ~InputFlag::RunInBackground;
        }
        registry_.S_WriteRegistryInt("RunInBackground", arguments.truth(0));
        break;

    case story::X2_IsRunInBackground:
        return nativeReturn((video.input.flags & InputFlag::RunInBackground) != 0);
    case story::X2_SetModified:
        state.modified = arguments.truth(0);
        break;
    case story::STA_UnlockAchievement:
    case story::STA_ResetAchievement:
    case story::STA_IndicateAchievementProgress:
    case story::STA_SetStat:
    case story::STA_UpdateAvgRateStat:
        if (!allowModifiedStats && state.CL_IsGameModified(!program_->verified)) {
            break;
        }
        [[fallthrough]];
    case story::STA_IsEnabled:
    case story::STA_IsReady:
    case story::STA_IsConnected:
    case story::STA_GetCommunityUserName:
    case story::STA_GetAchievement:
    case story::STA_GetAchievementDisplayName:
    case story::STA_GetAchievementDescription:
    case story::STA_LoadAchievementIcon:
    case story::STA_GetStat:
    case story::STA_GetAvgRateStat:
    case story::STA_IsDLCInstalled:
        if (services.steam) {
            return {Return, services.steam(command, values)};
        }
        if (command == story::STA_GetCommunityUserName || command == story::STA_GetAchievementDisplayName ||
            command == story::STA_GetAchievementDescription) {
            return {Return, std::string{}};
        }
        break;

    case story::STA_GetDIDState:
    case story::STA_DIDTransition:
    case story::STA_GetDIDMessage:
    case story::STA_LoadDIDSaveData:
        break; // Dead-is-Dead command stubs in the FL executables.
    default:
        if (services.report) {
            services.report("Undefined X2 system call " + std::to_string(command));
        }
    }
    return nativeReturn();
}
} // namespace x3fl::client

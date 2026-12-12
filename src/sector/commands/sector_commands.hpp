#pragma once

#include "sector/combat/weapons.hpp"
#include "story/native/native_result.hpp"

namespace x3fl::sector {
class SectorWorld;

// Object IDs are independent of story object IDs. The caller supplies the sector's
// object registry and the clock used by the rest of that game session.
struct SectorNativeCommands {
    SectorWeapons& weapons;
    ThrottleInput& input;
    FlightControls& controls;
    std::function<SectorObject*(int)> lookup;
    std::function<void(std::string_view, int objectId, int value)> report;
    SectorWorld* world{};

    struct TypeCommands {
        const std::unique_ptr<story::Program>& program;
        const types::Report& report;
        const types::Report& validationReport;
    };

    std::optional<TypeCommands> typeCommands;
    std::optional<story::NativeResult> dispatch(std::uint16_t group, std::uint16_t command,
                                                std::span<const story::Value> args, int gameTime,
                                                int frameDelta = 0, int taskId = 0);
};

} // namespace x3fl::sector

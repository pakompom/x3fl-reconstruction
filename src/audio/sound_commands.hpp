#pragma once

#include "sound_system.hpp"
#include "story/native/native_result.hpp"

namespace x3fl::audio {

using FindSpatialSource = std::function<std::optional<SpatialSource>(int instanceId)>;

story::NativeResult dispatchSoundCommand(SoundSystem& sound, const story::Program& program,
                                         ReplyAddress caller, std::uint16_t command,
                                         std::span<const story::Value> args,
                                         const FindSpatialSource& findSource);

} // namespace x3fl::audio

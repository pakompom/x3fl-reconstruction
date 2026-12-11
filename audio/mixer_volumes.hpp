#pragma once

#include <cstdint>

namespace x3fl::audio {

// Four 32-bit fields in the general state. SFX volume setters take signed 16-bit arguments.
// Linux 0x0809cac0–0x0809cbd0 | Windows 0x004b8590, 0x004b85c0, 0x004b8810
struct MixerVolumes {
    std::int32_t masterVolume{255};
    std::int32_t effectsVolume{255};
    std::int32_t musicVolume{215};
    std::int32_t voiceVolume{205};
};

} // namespace x3fl::audio

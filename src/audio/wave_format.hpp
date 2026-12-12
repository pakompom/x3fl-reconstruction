#pragma once

#include <cstdint>

namespace x3fl::audio {

// AudioWaveFormat in the launcher registry. Windows 0x004d8fb0, 0x004d7df0, 0x004d8450.
#pragma pack(push, 2)

struct WaveFormat {
    std::uint16_t formatTag{1};
    std::uint16_t channels{2};
    std::uint32_t sampleRate{44100};
    std::uint32_t bytesPerSecond{176400};
    std::uint16_t blockAlign{4};
    std::uint16_t bitsPerSample{16};
    std::uint16_t extraSize{};
};

#pragma pack(pop)
static_assert(sizeof(WaveFormat) == 18);

} // namespace x3fl::audio

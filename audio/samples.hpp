#pragma once

#include "../system/record_allocator.hpp"
#include "../types/ego_reader.hpp"

#include <array>
#include <optional>
#include <vector>

namespace x3fl::vfs {
class AssetStore;
}

namespace x3fl::audio {

namespace EffectFlag {
inline constexpr std::uint32_t Looping = 1u << 0;
inline constexpr std::uint32_t OneMemoryBlock = 1u << 1;
inline constexpr std::uint32_t Interpolate = 1u << 2;
inline constexpr std::uint32_t Disk = 1u << 3;
inline constexpr std::uint32_t Continued = 1u << 4;
inline constexpr std::uint32_t Control3D = 1u << 5;
inline constexpr std::uint32_t AutoFree = 1u << 6;
inline constexpr std::uint32_t LoadFailed = 1u << 7;
} // namespace EffectFlag

namespace PcmFlag {
inline constexpr std::uint16_t SixteenBit = 1u << 2;
inline constexpr std::uint16_t Continued = 1u << 8;
inline constexpr std::uint16_t Control3D = 1u << 9;
} // namespace PcmFlag

struct Sample {
    std::uint32_t flags{};    // SFX buffer flags
    std::uint16_t pcmFlags{}; // X3PCMSample flags
    std::uint16_t sourceRate{};
    int sampleRate{};
    int bytesPerSample{};
    std::int16_t volume{255};
    std::int16_t pan{};
    system::NativeVector<std::uint8_t, 0> pcm;
    system::RecordCharge<0, 72> pcmRecord;
    system::RecordCharge<0, 36> bufferRecord;
};

std::optional<Sample> readWave(std::span<const std::uint8_t> wave, std::uint16_t flags);
std::optional<Sample> openSample(const vfs::AssetStore& assets, int id, std::uint16_t flags, int language);

struct SoundDefinition {
    std::int16_t priority{};
    int volume{};
    std::uint32_t flags{};
    int minDistance{};
    int pitchMin{};
    int pitchMax{};
    int volumeVariation{};
    // ORIGINAL_DEVIATION: Both builds leave the definition's sample pointer dangling after
    // SFX_FreeSample. Cache the duration value instead of reading through that freed pointer.
    std::optional<int> loadedDurationMs;
};

class SoundDefinitions {
public:
    bool read(types::EgoReader* input);
    bool load(const vfs::AssetStore& assets, int language);
    SoundDefinition* find(int effect);
    const SoundDefinition* find(int effect) const;
    int volume(int effect) const;
    std::uint32_t flags(int effect) const;
    using Pool = std::vector<SoundDefinition, system::RecordAllocator<SoundDefinition, 0, 32>>;
    std::array<Pool, 13> pools;
};

} // namespace x3fl::audio

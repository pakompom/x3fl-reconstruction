#pragma once

#include <cstdint>

namespace x3fl::audio {

namespace DeviceFlag {
inline constexpr std::uint32_t EffectsEnabled = 1u << 0;
inline constexpr std::uint32_t MusicEnabled = 1u << 1;
inline constexpr std::uint32_t NoEffects = 1u << 2;
inline constexpr std::uint32_t NoMusic = 1u << 3;
inline constexpr std::uint32_t CdMusic = 1u << 6;
inline constexpr std::uint32_t ModuleMusic = 1u << 7;
inline constexpr std::uint32_t SceneSoundEnabled = 1u << 8;
inline constexpr std::uint32_t EaxRequested = 1u << 9;
inline constexpr std::uint32_t DefaultDirectSound = 1u << 10;
inline constexpr std::uint32_t MovieMusic = 1u << 11;
} // namespace DeviceFlag

// I3D_Make3DSound. Linux 0x08075590 | Windows 0x00495e50
namespace SceneSoundFlag {
inline constexpr std::uint32_t LoopStarted = 1u << 0;
inline constexpr std::uint32_t FirstLoopUpdate = 1u << 1;
inline constexpr std::uint32_t SecondLoopUpdate = 1u << 2;
inline constexpr std::uint32_t Muted = 1u << 3;
inline constexpr std::uint32_t ChannelAllocated = 1u << 4;
inline constexpr std::uint32_t LineSource = 1u << 5;
}

} // namespace x3fl::audio

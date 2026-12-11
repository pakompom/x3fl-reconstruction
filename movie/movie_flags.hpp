#pragma once

#include <cstdint>

namespace x3fl::movie::MovieFlag {

inline constexpr std::uint32_t Loop = 1u << 0;
inline constexpr std::uint32_t Playing = 1u << 1;
inline constexpr std::uint32_t ConnectedTexture = 1u << 2;
inline constexpr std::uint32_t NoAudio = 1u << 3;
inline constexpr std::uint32_t AudioOnly = 1u << 4;
inline constexpr std::uint32_t MediaStream = 1u << 5;
inline constexpr std::uint32_t BufferedAudio = 1u << 6;
inline constexpr std::uint32_t Music = 1u << 7;
inline constexpr std::uint32_t Voice = 1u << 8;

} // namespace x3fl::movie::MovieFlag

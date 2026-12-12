#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace x3fl::system {

enum class RandomABI { LinuxCRT, WindowsCRT };

#ifdef _WIN32
inline constexpr auto kNativeRandomABI = RandomABI::WindowsCRT;
#else
inline constexpr auto kNativeRandomABI = RandomABI::LinuxCRT;
#endif

class GameRandom {
public:
    explicit GameRandom(RandomABI abi = kNativeRandomABI);
    int nextCRand();
    void seed(std::uint32_t value);
    void X_SeedRandom(std::int16_t value);
    int X_ScaleRandomInteger(int maximum);
    int X_LongRandom(int exclusiveMaximum);
    int X_RandomBounded(std::int16_t exclusiveMaximum);

private:
    RandomABI abi_;
    std::uint32_t windowsState_{};
    std::array<std::uint32_t, 31> linuxState_{};
    std::size_t front_{};
    std::size_t rear_{};
};

} // namespace x3fl::system

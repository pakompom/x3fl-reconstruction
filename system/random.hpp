#pragma once

#include "../save/timers.hpp"

#include <array>

namespace x3fl::system {

#ifdef _WIN32
inline constexpr auto kNativeRandomABI = save::RandomABI::WindowsCRT;
#else
inline constexpr auto kNativeRandomABI = save::RandomABI::LinuxCRT;
#endif

class GameRandom {
public:
    explicit GameRandom(save::RandomABI abi = kNativeRandomABI);
    int nextCRand();
    void seed(std::uint32_t value);
    void X_SeedRandom(std::int16_t value);
    int X_ScaleRandomInteger(int maximum);
    int X_LongRandom(int exclusiveMaximum);
    int X_RandomBounded(std::int16_t exclusiveMaximum);

private:
    save::RandomABI abi_;
    std::uint32_t windowsState_{};
    std::array<std::uint32_t, 31> linuxState_{};
    std::size_t front_{};
    std::size_t rear_{};
};

} // namespace x3fl::system

#pragma once

#include <cstdint>

namespace x3::system {

// All editions share the Windows CRT sequence across Story, timers and simulation.
class GameRandom {
public:
    int nextCRand();
    void seed(std::uint32_t value);
    void X_SeedRandom(std::int16_t value);
    int X_ScaleRandomInteger(int maximum);
    int X_LongRandom(int exclusiveMaximum);
    int X_RandomBounded(std::int16_t exclusiveMaximum);

private:
    std::uint32_t state_{1};
};

} // namespace x3::system

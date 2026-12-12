#include "random.hpp"

namespace x3::system {

// Linux 0x080cc400 | Windows calls the CRT seed entry directly.
void GameRandom::X_SeedRandom(std::int16_t value) {
    seed(static_cast<std::uint32_t>(value));
}

void GameRandom::seed(std::uint32_t value) {
    state_ = value;
}

// Windows TC 0x00512f51, AP 0x00512a42, FL 0x00533ff6
int GameRandom::nextCRand() {
    state_ = state_ * 214013u + 2531011u;
    return (state_ >> 16) & 32767;
}

// Windows TC 0x004f27b1, AP 0x004f2e91, FL 0x00510820
int GameRandom::X_ScaleRandomInteger(int maximum) {
    return static_cast<int>(std::int64_t(maximum) * nextCRand() / 32767);
}

// Windows TC 0x004edc31, AP 0x004ee1d1, FL 0x0050bb50
int GameRandom::X_LongRandom(int exclusiveMaximum) {
    // ORIGINAL_BEHAVIOR: A nonpositive bound returns zero without consuming a CRT draw.
    if (exclusiveMaximum <= 0) {
        return 0;
    }
    return static_cast<int>(std::int64_t(nextCRand()) * exclusiveMaximum / 32768);
}

// Linux 0x080cc2e0 | Windows 0x0050bb10
int GameRandom::X_RandomBounded(std::int16_t exclusiveMaximum) {
    return X_LongRandom(exclusiveMaximum);
}

} // namespace x3::system

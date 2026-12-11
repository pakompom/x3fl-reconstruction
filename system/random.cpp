#include "random.hpp"

namespace x3fl::system {

GameRandom::GameRandom(save::RandomABI abi) : abi_(abi) {
    seed(1);
}

// Linux 0x080cc400 | Windows calls the CRT seed entry directly.
void GameRandom::X_SeedRandom(std::int16_t value) {
    seed(static_cast<std::uint32_t>(value));
}

void GameRandom::seed(std::uint32_t value) {
    if (abi_ == save::RandomABI::WindowsCRT) {
        windowsState_ = value;
        return;
    }
    std::int32_t word = value ? static_cast<std::int32_t>(value) : 1;
    linuxState_[0] = word;
    for (std::size_t i = 1; i < linuxState_.size(); ++i) {
        word = static_cast<std::int32_t>(16807LL * (word % 127773) - 2836LL * (word / 127773));
        if (word < 0) {
            word += 2147483647;
        }
        linuxState_[i] = word;
    }
    front_ = 3;
    rear_ = 0;
    for (std::size_t i = 0; i < 10 * linuxState_.size(); ++i) {
        nextCRand();
    }
}

int GameRandom::nextCRand() {
    if (abi_ == save::RandomABI::WindowsCRT) {
        windowsState_ = windowsState_ * 214013u + 2531011u;
        return (windowsState_ >> 16) & 32767;
    }
    auto word = linuxState_[front_] += linuxState_[rear_];
    if (++front_ == linuxState_.size()) {
        front_ = 0;
    }
    if (++rear_ == linuxState_.size()) {
        rear_ = 0;
    }
    return static_cast<int>(word >> 1);
}

// Linux 0x080ca370 | Windows 0x00510820
int GameRandom::X_ScaleRandomInteger(int maximum) {
    const int divisor = abi_ == save::RandomABI::WindowsCRT ? 32767 : 2147483647;
    return static_cast<int>(std::int64_t(maximum) * nextCRand() / divisor);
}

// Linux 0x080cc300, 0x080cc340 | Windows 0x0050bb50
int GameRandom::X_LongRandom(int exclusiveMaximum) {
    // ORIGINAL_BEHAVIOR: A nonpositive bound returns zero without consuming a CRT draw.
    if (exclusiveMaximum <= 0) {
        return 0;
    }
    auto draw = nextCRand();
    if (abi_ == save::RandomABI::WindowsCRT) {
        return static_cast<int>(std::int64_t(draw) * exclusiveMaximum / 32768);
    }
    return draw % exclusiveMaximum;
}

// Linux 0x080cc2e0 | Windows 0x0050bb10
int GameRandom::X_RandomBounded(std::int16_t exclusiveMaximum) {
    return X_LongRandom(exclusiveMaximum);
}

} // namespace x3fl::system

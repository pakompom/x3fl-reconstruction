#pragma once

#include "../story/runtime.hpp"

#include <filesystem>
#include <functional>
#include <memory>

namespace x3fl::client {
class Game;
}

namespace x3fl::steam {

class GameStats {
public:
    GameStats();
    ~GameStats();
    GameStats(const GameStats&) = delete;
    bool Steam_Init();
    void bind(client::Game&);
    void Steam_RunCallbacks();
    void SteamStats_ResetAllStats(bool achievements);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace x3fl::steam

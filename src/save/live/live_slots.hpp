#pragma once

#include "save/game_save.hpp"

namespace x3fl::client {
class Game;
}

namespace x3fl::save {

class LiveSlots {
public:
    explicit LiveSlots(client::Game&);
    LiveSlots(const LiveSlots&) = delete;
    LiveSlots& operator=(const LiveSlots&) = delete;
    std::function<void()> clearEffects;
    std::function<void()> freeActiveEffectObjects;
    std::function<void()> clearCameraLensflares;
    std::function<void(int)> setDeviceGamma;
    std::optional<std::string> storyOverride;
    bool save(const std::filesystem::path& directory, int slot, const SaveTitle& title);
    bool load(const std::filesystem::path& directory, int slot);

private:
    client::Game& game_;
};

} // namespace x3fl::save

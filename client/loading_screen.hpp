#pragma once

#include "../system/game_clock.hpp"
#include "../system/hash_table.hpp"
#include "../system/random.hpp"
#include "../video/display.hpp"

namespace x3fl::client {

class LoadingScreen {
public:
    LoadingScreen(const vfs::AssetStore& assets, video::TextureLoader& textures, video::Display& display,
                  system::SystemState& settings, save::ClockState& time, system::GameClock& clock,
                  system::GameRandom& random)
        : assets_(assets), textures_(textures), display_(display), settings_(settings), time_(time),
          clock_(clock), random_(random) {}

    static std::string_view splashPath();
    bool P_LoadStartupScreenBitmaps();
    void openFrameDisplays();
    void P_FreeStartupScreenBitmaps();
    void P_InitLoadingScreen();
    void P_ShowNextLoadingScreen();
    bool P_ViewLoadingScreen(std::optional<std::string_view> file, int deadline, bool force);
    bool P_ViewEBMFullscreen(std::string_view name, int seconds);
    void P_ClearScreen();

private:
    const vfs::AssetStore& assets_;
    video::TextureLoader& textures_;
    video::Display& display_;
    system::SystemState& settings_;
    save::ClockState& time_;
    system::GameClock& clock_;
    system::GameRandom& random_;
    system::HashTable<std::string> names_;
    std::array<video::BitmapRef, 4> frameBitmaps_;
    int index_{};
    int deadline_{};
    bool force_{};
    std::uint32_t screenFlags() const;
};

class AdaptiveDetail {
public:
    void P_AdjustDetailForFrameRate(system::SystemState& system, const save::ClockState& time);

private:
    double smoothed_{};
    unsigned samples_{};
    std::int16_t slow_{};
    std::int16_t fast_{};
};
} // namespace x3fl::client

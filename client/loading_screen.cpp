#include "loading_screen.hpp"

#include "../engine3d/fixed_math.hpp"
#include "../game_profile.hpp"
#include "client_state.hpp"

#include <algorithm>

namespace x3fl::client {
namespace {
video::Rect whole(const video::Bitmap& bitmap) {
    return {0, 0, bitmap.width, bitmap.height};
}
}

std::uint32_t LoadingScreen::screenFlags() const {
    auto flags = settings_.screenBitmapFlags;
    const int depth = display_.depth();
    if (depth <= 23) {
        flags = (flags & ~0x300u) | 0x100;
    } else if (depth <= 31) {
        flags = (flags & ~0x300u) | 0x200;
    } else {
        flags = (flags & ~0x2300u) | 0x2000;
    }
    if (!(flags & 0x4000)) {
        flags |= 0x08000000;
    }
    return flags;
}

std::string_view LoadingScreen::splashPath() {
    return gameEdition() == GameEdition::TC ? "L/true/xuniverse logo_HD" : "L/true/LoadScrHD";
}

// Linux 0x08051fa0 | Windows 0x004760b0
bool LoadingScreen::P_LoadStartupScreenBitmaps() {
    if (display_.flags & system::VideoFlag::DoubleBuffer) {
        const auto count = display_.X_GetVideoSurfaceCount(system::VideoFlag::DoubleBuffer);
        for (int index = 0; index < count; ++index) {
            frameBitmaps_[index] = display_.X_GetVideoSurface(index);
        }
    } else {
        const int count = (display_.flags & 0x02000000) ? 2 : 1;
        for (int index = 0; index < count; ++index) {
            frameBitmaps_[index] = video::X_GenerateEBM(display_.width(), display_.height(), display_.depth(),
                                                        settings_.frameBitmapFlags);
            if (!frameBitmaps_[index]) {
                return false;
            }
        }
    }
    if (auto splash = textures_.X_OpenTexture(splashPath(), screenFlags(), 1)) {
        display_.S_StretchWholeSurface(*splash);
        display_.X_FlipVideoBuffers();
    }
    return true;
}

// CL_GameMain. Linux 0x08052fd0 | Windows 0x00476c60
void LoadingScreen::openFrameDisplays() {
    if (display_.flags & system::VideoFlag::DoubleBuffer) {
        return;
    }
    auto front = display_.X_GetVideoSurface(1);
    if (!front || !front->display) {
        return;
    }
    const auto width = std::int16_t(front->width);
    const auto height = std::int16_t(front->height);
    for (int index = 0; index < 2; ++index) {
        if (frameBitmaps_[index]) {
            auto x = std::int16_t(index ? width / 2 : 0);
            video::X_OpenDisplay(front->display.get(), *frameBitmaps_[index], {x, 0, width, height}, 10, 1);
        }
    }
}

// Linux 0x08051f70 | Windows in P_Leave 0x004762d0
void LoadingScreen::P_FreeStartupScreenBitmaps() {
    if (!(display_.flags & system::VideoFlag::DoubleBuffer)) {
        frameBitmaps_[0].reset();
        frameBitmaps_[1].reset();
    }
}

// Linux 0x0805f150 | Windows 0x004b3d80
void LoadingScreen::P_InitLoadingScreen() {
    index_ = 0;
    force_ = true;
    deadline_ = time_.realTimeMs;
    names_ = {};
    for (const auto& name : assets_.directoryEntries(gamePath("loadscr/*"))) {
        if (name.size() <= 4) {
            continue;
        }
        auto ext = name.substr(name.size() - 4);
        for (char& c : ext) {
            if (c >= 'A' && c <= 'Z') {
                c += 'a' - 'A';
            }
        }
        if (ext == ".jpg") {
            names_.add(int(names_.count() + 1), gamePath("loadscr/") + name);
        }
    }
    // ORIGINAL_BEHAVIOR: Adding a second loading JPG consumes one draw from
    // the same random stream as Story and the simulation.
    if (names_.count() > 1) {
        index_ = random_.X_LongRandom(static_cast<int>(names_.count()));
    }
}

// Linux 0x0805f280 | Windows 0x004b3f60
void LoadingScreen::P_ShowNextLoadingScreen() {
    if (std::size_t(index_) >= names_.count()) {
        index_ = 0;
    }
    const auto* file = names_.find(index_ + 1);
    if (P_ViewLoadingScreen(file ? std::optional<std::string_view>(*file) : std::nullopt, deadline_,
                            force_)) {
        force_ = false;
        deadline_ = engine3d::add(time_.realTimeMs, 2000);
        if (std::size_t(++index_) >= names_.count()) {
            index_ = 0;
        }
    }
}

// Linux 0x0805ec00 | Windows 0x004b3990
bool LoadingScreen::P_ViewLoadingScreen(std::optional<std::string_view> file, int deadline, bool force) {
    if (!force) {
        clock_.X_UpdateClock();
        if (engine3d::sub(time_.realTimeMs, deadline) < 0) {
            return false;
        }
    }
    auto flags = screenFlags();
    auto source = file ? textures_.X_OpenTexture(*file, flags) : nullptr;
    if (!source) {
        source = textures_.X_OpenTexture("L/true/LoadScrDefault", flags);
    }
    // ORIGINAL_BEHAVIOR: A missing default advances the slideshow index and starts a new interval.
    if (!source) {
        return true;
    }
    auto top = textures_.X_OpenTexture("L/true/LoadScrTOP", flags);
    auto bottom = textures_.X_OpenTexture("L/true/LoadScrBOT", flags);
    auto pad = settings_.renderFlags2 & system::RenderFlag2::HideGamepadLayout
                   ? nullptr
                   : textures_.X_OpenTexture("L/true/LoadScrGAMEPAD", flags);
    const int width = display_.width();
    const int height = display_.height();
    const int bar = 10 * height / 128;
    display_.stretch(*source, whole(*source), display_.full(), false);
    if (pad) {
        display_.stretch(*pad, whole(*pad), {0, height - bar - pad->height, pad->width, height - bar}, true);
    }
    if (top && bottom) {
        auto draw = [&](const video::Bitmap& b, int y) {
            const int sourceHeight = static_cast<int>(float(b.height) - float(bar) / b.height);
            display_.stretch(b, {0, 0, b.width, sourceHeight}, {0, y, width, y + bar}, false);
        };
        draw(*top, 0);
        draw(*bottom, height - bar);
    }
    display_.X_FlipVideoBuffers();
    return true;
}

// Linux 0x0805e9f0 | Windows 0x004b3710
bool LoadingScreen::P_ViewEBMFullscreen(std::string_view name, int seconds) {
    auto path = std::string(display_.depth() <= 8 ? "L/h256/" : "L/true/") + std::string(name);
    auto source = textures_.X_OpenTexture(path, screenFlags());
    if (!source) {
        return false;
    }
    display_.S_StretchWholeSurface(*source);
    display_.X_FlipVideoBuffers();
    clock_.X_UpdateClock();
    const int start = time_.realTimeMs;
    const int duration = engine3d::wrap(std::int64_t(seconds) * 1000);
    auto elapsed = [&] { return engine3d::sub(time_.realTimeMs, start); };
    auto down = [&] { return display_.input.leftDown() || display_.input.rightDown(); };
    auto poll = [&] {
        clock_.X_UpdateClock();
        display_.poll();
        if (display_.input.quit) {
            P_Leave(0);
        }
    };
    while (elapsed() < duration && down()) {
        poll();
    }
    while (elapsed() < duration && !down()) {
        poll();
    }
    return true;
}

// Linux 0x0805f360 | Windows 0x004b4000
void LoadingScreen::P_ClearScreen() {
    display_.fill(display_.full(), 0);
}

// Linux 0x0805e670 | Windows 0x004b3410
void AdaptiveDetail::P_AdjustDetailForFrameRate(system::SystemState& system, const save::ClockState& time) {
    double step =
        time.timeScale > 65536 ? engine3d::fixedDiv(time.frameDeltaMs, time.timeScale) : time.frameDeltaMs;
    smoothed_ = samples_ ? (step + smoothed_) * 0.5 : step;
    if (!(system.renderFlags & system::RenderFlag::AutomaticQualityControl)) {
        system.adaptiveDetail = 100;
        return;
    }
    if (++samples_ < 4) {
        return;
    }
    samples_ = 0;
    const double fps = 1000.0 / smoothed_;
    if (fps > system.highFpsTarget) {
        slow_ = 0;
        if (fps > system.highFpsTarget + system.highFpsTarget / 5) {
            fast_ = 6;
        } else {
            fast_ = std::int16_t(fast_ + 1);
        }
        if (fast_ >= 6 && system.adaptiveDetail < 100) {
            system.adaptiveDetail = std::min(100, system.adaptiveDetail + 5);
            fast_ = 0;
        }
    } else if (fps < system.lowFpsTarget) {
        fast_ = 0;
        if (fps < system.lowFpsTarget - system.lowFpsTarget / 5) {
            slow_ = 6;
        } else {
            slow_ = std::int16_t(slow_ + 1);
        }
        if (slow_ >= 6 && system.adaptiveDetail > 0) {
            system.adaptiveDetail = std::max(0, system.adaptiveDetail - 5);
            slow_ = 0;
        }
    }
}
} // namespace x3fl::client

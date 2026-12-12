#include "display.hpp"

#include <algorithm>
#include <stdexcept>

namespace x3::video {

namespace VideoFlag = system::VideoFlag;

// S_PollSDLInputEvents and S_PopKeyEvent. Linux 0x0819c810, 0x0819b930 | Windows 0x004ecb80, 0x004ed230
void InputState::queueKey(std::uint16_t gameKey, std::uint16_t scan) {
    write_ = (write_ + 1) % 3;
    keys_[write_] = {gameKey, scan, {}};
    // ORIGINAL_BUG: Three unread writes wrap onto the read cursor and make the ring appear empty.
}

// Non-DirectInput branch of Win_GameWindowProc / S_PopKeyEvent. Windows 0x004eccf0, 0x004ed230
void InputState::queueWindowKey(unsigned code, bool virtualKey) {
    int key = std::int8_t(code);
    if (virtualKey) {
        switch (code) {
        case 19:
        case 42:
        case 44:
        case 47:
        case 144:
        case 145:
            key = 256;
            break;
        case 33:
            key = 339;
            break;
        case 34:
            key = 338;
            break;
        case 35:
            key = 360;
            break;
        case 36:
            key = 262;
            break;
        case 37:
            key = 260;
            break;
        case 38:
            key = 259;
            break;
        case 39:
            key = 261;
            break;
        case 40:
            key = 258;
            break;
        case 45:
            key = 331;
            break;
        case 46:
            key = 330;
            break;
        default:
            if (code >= 112 && code <= 123) {
                key = 265 + int(code) - 112;
            }
        }
    }
    write_ = (write_ + 1) % 4;
    keys_[write_] = {std::uint16_t(key), 0, {}, true};
}

void InputState::queueText(std::string_view text) {
    keys_[write_].text = text;
}

int InputState::S_PopKeyEvent() {
    if (read_ == write_) {
        return 0;
    }
    if (flags & system::InputFlag::ReadLatestKey) {
        read_ = write_;
    } else {
#ifdef X3_D3D9
        // ORIGINAL_BUG: [port] SDL and DirectInput write three slots, but Windows reads four.
        // Its window-message writer also uses four; Linux reads three.
        constexpr unsigned kSequentialReadSlots = 4;
#else
        constexpr unsigned kSequentialReadSlots = 3;
#endif
        read_ = (read_ + 1) % kSequentialReadSlots;
    }
    const auto& key = keys_[read_];
    if (key.windowMessage) {
        return std::int16_t(key.key);
    }
    return key.key | (shift ? KeyModifier::ShiftKey : 0);
}

// Linux 0x0819bab0 | Windows key queue and text conversion in 0x004ed230
std::optional<std::string> InputState::S_GetQueuedKeyText() const {
    auto& text = keys_[read_].text;
    return text.empty() ? std::nullopt : std::optional(text);
}

void InputState::updateMouseButtons(unsigned pressed, unsigned held) {
    mouseButtons = pressed | held;
    pressedMouseButtons = pressed;
    doubleClick = false;
    if (pressed & 1) {
        doubleClick = (unsigned(gameTimeMs) - unsigned(previousLeftPress)) < 1000;
        previousLeftPress = gameTimeMs;
    }
}

// Win_PollDirectInput, XInput branch. TC 0x004d5e88, AP 0x004d65a8, FL 0x004efe52.
int InputState::scaleGamepadStick(int value, int percent) {
    int dead = 32767 * std::clamp(percent, 0, 99) / 100;
    if (value > dead) {
        return int(65535LL * (value - dead) / (32767 - dead));
    }
    if (value < -dead) {
        return int(65535LL * (value + dead) / (32768 - dead));
    }
    return 0;
}

int InputState::scaleGamepadTrigger(int value, int percent) {
    int dead = 255 * std::clamp(percent, 0, 99) / 100;
    return value <= dead ? 0 : 65535 * (value - dead) / (255 - dead);
}

// TC 0x004d5d68, AP 0x004d6488, FL 0x004efd55 smooth only the dedicated rudder.
void InputState::updateRudder(int value) {
    joystickAxes[4] = ((value & ~15) + 4 * joystickAxes[4]) / 5;
}

// X_OpenVideo / S_InitVideo. Linux 0x080d6440 / 0x0819a300 | Windows 0x00517b40 / 0x004f3f90
void Display::openVideoSurfaces(std::uint32_t requestedFlags) {
    flags = requestedFlags;
    videoSurfaces_ = {};
    if (flags & VideoFlag::DisableVideoSurfaces) {
        return;
    }
    int colorDepth = depth();
    if (flags & VideoFlag::HighColor) {
        colorDepth = 15;
    }
    if (flags & VideoFlag::TrueColor) {
        colorDepth = 24;
    }
    if (colorDepth >= 15 && colorDepth < 24) {
        flags |= VideoFlag::HighColor;
    }
    if (colorDepth >= 24) {
        flags |= VideoFlag::TrueColor;
    }
    auto surface = [&](const char* bitmapName, const char* displayName) {
        auto bitmap = std::make_shared<Bitmap>();
        bitmap->width = width();
        bitmap->height = height();
        bitmap->depth = depth();
        bitmap->name = bitmapName;
        const int bytes = (depth() + 7) / 8;
        bitmap->planeRowBytes = width() * bytes;
        bitmap->planeBytes = bitmap->planeRowBytes * height();
        bitmap->flags = 0x1810028;
        if (depth() == 32) {
            bitmap->flags |= 0x82004;
        } else if (depth() == 24) {
            bitmap->flags |= 0x80204;
        } else if (depth() == 16) {
            bitmap->flags |= 0x100104;
        }
        if (displayName) {
            auto& root = *(bitmap->display = std::make_unique<EBMDisplay>(*bitmap));
            root.name = displayName;
            root.bounds = {0, 0, std::int16_t(width()), std::int16_t(height())};
            root.flags = 5;
            root.priority = -128;
            X_AllocateBitmapTables(*bitmap, bitmap->planeRowBytes);
        }
        return bitmap;
    };
    videoSurfaces_[1] = surface("VideoEBM", "VideoDisplayList");
    videoSurfaces_[0] =
        surface("BackBufferEBM", flags & VideoFlag::DoubleBuffer ? "BackBufferDisplayList" : nullptr);
    if (!(flags & VideoFlag::Windowed)) {
        X_ClearVideoBuffers();
    }
}

// Linux 0x080d6830 | Windows in P_LoadStartupScreenBitmaps 0x004760b0
int Display::X_GetVideoSurfaceCount(std::uint32_t requestedFlags) const {
    if ((flags & requestedFlags & VideoFlag::DoubleBuffer) != 0) {
        return flags & VideoFlag::ExtraSurfaces ? 4 : 1;
    }
    return flags & VideoFlag::ExtraSurfaces ? 2 : 1;
}

// Linux 0x080d6870 | Windows in P_LoadStartupScreenBitmaps 0x004760b0
BitmapRef Display::X_GetVideoSurface(int index) const {
    return unsigned(index) < videoSurfaces_.size() ? videoSurfaces_[index] : nullptr;
}

// Linux 0x080d6660 | Windows 0x00517c90
void Display::X_ClearVideoBuffers() {
    if (!videoSurfaces_[1]) {
        return;
    }
    if (flags & VideoFlag::DoubleBuffer) {
        fill(full(), 0);
        X_FlipVideoBuffers();
        fill(full(), 0);
        X_FlipVideoBuffers();
    } else {
        withFrontBuffer([&] { fill(full(), 0); });
        if (auto& root = videoSurfaces_[1]->display) {
            for (auto* child : root->children) {
                child->bitmap.dirtyRectCount = 9999;
            }
        }
    }
}

SurfaceDisplay::SurfaceDisplay(int w, int h, int d) : Display(w, h, d) {
    if (w <= 0 || h <= 0) {
        throw std::invalid_argument("Invalid video mode");
    }
    back_.resize(std::size_t(w) * h * 4);
    front_.resize(back_.size());
}

void SurfaceDisplay::withFrontBuffer(const std::function<void()>& draw) {
    front_.swap(back_);
    try {
        draw();
    } catch (...) {
        front_.swap(back_);
        throw;
    }
    front_.swap(back_);
}

void SurfaceDisplay::fill(Rect r, std::uint32_t rgb) {
    for (int y = std::max(r.top, 0); y < std::min(r.bottom, height_); ++y) {
        for (int x = std::max(r.left, 0); x < std::min(r.right, width_); ++x) {
            auto p = back_.data() + 4 * (std::size_t(y) * width_ + x);
            p[0] = rgb >> 16;
            p[1] = rgb >> 8;
            p[2] = rgb;
            p[3] = 255;
        }
    }
}

void SurfaceDisplay::stretch(const Bitmap& bitmap, Rect src, Rect dst, bool blend) {
    if (bitmap.faces[0].empty() || dst.right <= dst.left || dst.bottom <= dst.top) {
        return;
    }
    const auto& level = bitmap.faces[0].front();
    std::optional<ImageLevel> converted;
    if (level.format != Format::Rgba && level.format != Format::Rgb) {
        converted = rgbaPixels(level);
    }
    const auto& image = converted ? *converted : level;
    const int channels = image.format == Format::Rgb ? 3 : 4;
    for (int y = std::max(0, dst.top); y < std::min(height_, dst.bottom); ++y) {
        const int v = src.top + (std::int64_t(y) - dst.top) * (src.bottom - src.top) / (dst.bottom - dst.top);
        if (v < 0 || v >= image.height) {
            continue;
        }
        for (int x = std::max(0, dst.left); x < std::min(width_, dst.right); ++x) {
            const int u =
                src.left + (std::int64_t(x) - dst.left) * (src.right - src.left) / (dst.right - dst.left);
            if (u < 0 || u >= image.width) {
                continue;
            }
            const auto stride = image.pitch ? image.pitch : image.width * channels;
            const auto* p = &image.pixels[std::size_t(v) * stride + u * channels];
            auto* q = &back_[4 * (std::size_t(y) * width_ + x)];
            if (blend && channels == 4) {
                for (int c = 0; c < 3; ++c) {
                    q[c] = (p[c] * p[3] + q[c] * (255 - p[3])) / 255;
                }
            } else {
                std::copy_n(p, 3, q);
            }
            q[3] = 255;
        }
    }
}

} // namespace x3::video

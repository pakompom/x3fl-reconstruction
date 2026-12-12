#include "game/profile.hpp"
#include "sdl_input.hpp"

#ifdef _WIN32
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#endif
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace x3::video {

namespace VideoFlag = system::VideoFlag;

namespace {
class SDLDisplay final : public Display {
public:
    SDLDisplay(int w, int h, int d) : Display(w, h, d), io_(*this) {}

    ~SDLDisplay() override {
        io_.close();
        if (window_) {
            SDL_DestroyWindow(window_);
        }
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK);
    }

    // S_InitVideo / S_Create3DDevice. Linux 0x0819a300, 0x08199890 | Windows 0x004f3f90, 0x004f2370
    void initializeDevice(const system::SystemState& settings) override {
        Display::initializeDevice(settings);
        if (width_ <= 0 || height_ <= 0) {
            throw std::runtime_error("Invalid game resolution");
        }
#ifdef _WIN32
        // The client owns WinMain.
        SDL_SetMainReady();
#endif
#ifdef __ANDROID__
        // Finger gestures already synthesize clicks after hit testing.
        SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
        SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
#endif
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK)) {
            fail();
        }

        const bool windowed = settings.videoFlags & VideoFlag::Windowed;
        SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#ifdef __ANDROID__
        flags |= SDL_WINDOW_VULKAN;
#endif
        if (windowed && (settings.borderless || (settings.videoFlags & VideoFlag::BorderlessWindow))) {
            flags |= SDL_WINDOW_BORDERLESS;
        }
#ifdef __APPLE__
        // Measure the decorations on the selected display before choosing a window size.
        flags |= SDL_WINDOW_RESIZABLE;
        const int w = 640, h = 480;
#else
        const int w = width_, h = height_;
#endif
        window_ = SDL_CreateWindow(gameProfile().title, w, h, flags);
        if (!window_) {
            fail();
        }
        int count{};
        auto* monitors = SDL_GetDisplays(&count);
        if (settings.monitorIndex < count) {
            const int center = SDL_WINDOWPOS_CENTERED_DISPLAY(monitors[settings.monitorIndex]);
            SDL_SetWindowPosition(window_, center, center);
        }
        SDL_free(monitors);
#ifdef __APPLE__
        sizeMacWindow();
#endif
        if ((!windowed && !SDL_SetWindowFullscreen(window_, true)) || !SDL_ShowWindow(window_)) {
            fail();
        }
#ifdef __APPLE__
        if (windowed && settings.maximizeWindow) {
            SDL_MaximizeWindow(window_);
        }
        // Story fixes the HUD's logical dimensions for the session. Give Cocoa time to
        // finish a fullscreen transition before querying the window size in points.
        SDL_SyncWindow(window_);
        int pointsW{}, pointsH{};
        if (!SDL_GetWindowSize(window_, &pointsW, &pointsH) || pointsW <= 0 || pointsH <= 0) {
            throw std::runtime_error("Unable to measure the game window");
        }
        setDimensions(pointsW, pointsH, depth_);
        const auto aspect = float(pointsW) / pointsH;
        SDL_SetWindowAspectRatio(window_, aspect, aspect);
#endif
        SDL_HideCursor();
        io_.initialize(window_, settings);
    }

    void flip() override {
        if (present) {
            present();
        }
    }

    Rect drawableBounds() const override {
        Rect pixels{};
        if (!window_ || !SDL_GetWindowSizeInPixels(window_, &pixels.right, &pixels.bottom)) {
            return full();
        }
        return pixels;
    }

    Rect drawableViewport() const override {
        const auto pixels = drawableBounds();
        if (!window_ || pixels.right <= 0 || pixels.bottom <= 0 || width_ <= 0 || height_ <= 0) {
            return pixels;
        }
        // Cocoa rounds a proportional drag to whole window points.
        int pointsW{}, pointsH{};
        SDL_GetWindowSize(window_, &pointsW, &pointsH);
        if (pointsW > 0 && pointsH > 0 &&
            2 * std::abs(std::int64_t(pointsW) * height_ - std::int64_t(pointsH) * width_) <=
                std::max(width_, height_)) {
            return pixels;
        }
        const int w =
            int(std::min<std::int64_t>(pixels.right, std::int64_t(pixels.bottom) * width_ / height_));
        const int h =
            int(std::min<std::int64_t>(pixels.bottom, std::int64_t(pixels.right) * height_ / width_));
        const int x = (pixels.right - w) / 2, y = (pixels.bottom - h) / 2;
        return {x, y, x + w, y + h};
    }

    void withFrontBuffer(const std::function<void()>& draw) override {
        // The single-buffer path updates dirty rectangles on the retained scene image.
        draw();
        flip();
    }

    void relativeMouse(bool enabled) override {
        io_.grab(enabled);
    }

    std::string keyName(int key) const override {
        auto scan = static_cast<SDL_Scancode>(S_GetSDLScancodeForGameKey(key & 0xfff));
        return SDL_GetKeyName(SDL_GetKeyFromScancode(scan, SDL_KMOD_NONE, false));
    }

    SDL_Window* sdlWindow() const override {
        return window_;
    }

    bool canUpdateMovies() const override {
        return window_ != nullptr;
    }

    void fill(Rect r, std::uint32_t rgb) override {
        if (fillScreen && r.left >= 0 && r.top >= 0 && r.right <= width_ && r.bottom <= height_ &&
            r.left < r.right && r.top < r.bottom) {
            fillScreen(r, rgb);
        }
    }

    // S3D_DrawTexturedScreenRect. Linux 0x081796f0 | Windows 0x004e7a60
    void stretch(const Bitmap& b, Rect src, Rect dst, bool blend) override {
        if (drawScreenImage) {
            drawScreenImage(b, src, dst, blend);
        }
    }

#ifdef __ANDROID__
    void drawTouchControls(std::vector<touch::Vertex>& out) override {
        io_.drawTouchControls(out);
    }
#endif

    void poll() override {
        io_.poll();
    }

    // S_WriteScreenshot. Linux 0x0819a010 | Windows 0x004f3e20
    bool writeScreenshot(const std::filesystem::path& base) override {
        return saveScreen && saveScreen(base);
    }

private:
#ifdef __APPLE__
    void sizeMacWindow() {
        SDL_Rect bounds{};
        if (!SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window_), &bounds)) {
            SDL_SetWindowSize(window_, width_, height_);
            return;
        }
        int top{}, left{}, bottom{}, right{};
        SDL_GetWindowBordersSize(window_, &top, &left, &bottom, &right);
        // Cocoa may report zero decoration sizes before the window is first shown.
        if (!(SDL_GetWindowFlags(window_) & SDL_WINDOW_BORDERLESS) && top == 0) {
            top = 32;
        }
        const double fit = std::min(
            {1.0, double(bounds.w - left - right) / width_, double(bounds.h - top - bottom) / height_});
        const int w = std::max(1, int(std::lround(width_ * fit)));
        const int h = std::max(1, int(std::lround(height_ * fit)));
        SDL_SetWindowSize(window_, w, h);
        SDL_SetWindowPosition(window_, bounds.x + (bounds.w - w + left - right) / 2,
                              bounds.y + (bounds.h - h + top - bottom) / 2);
    }
#endif

    [[noreturn]] static void fail() {
        throw std::runtime_error(SDL_GetError());
    }

    SDL_Window* window_{};
    SDLInput io_;
};
}

std::unique_ptr<Display> allocateDisplay(const system::SystemState& settings) {
    return std::make_unique<SDLDisplay>(settings.width, settings.height, settings.depth);
}
} // namespace x3::video

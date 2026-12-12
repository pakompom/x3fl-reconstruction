#pragma once

#include "bitmap.hpp"
#include "input_keys.hpp"
#include "system/settings.hpp"

#ifdef __ANDROID__
#include "touch/draw.hpp"
#endif

struct SDL_Window;

namespace x3::video {

struct Rect {
    int left{};
    int top{};
    int right{};
    int bottom{};
};

struct HeadPose {
    std::array<int, 3> rotation{};
    std::array<int, 3> translation{};
};

struct KeyEvent {
    std::uint16_t key{};
    std::uint16_t scan{};
    std::string text;
    bool windowMessage{};
};

struct InputState {
    std::array<std::uint8_t, 512> keyDown{};
    std::array<std::uint8_t, 512> keyPressed{};
    std::array<int, 8> joystickAxes{};
    std::uint32_t mouseButtons{};
    std::uint32_t joystickButtons{};
    std::uint32_t flags{};
    std::uint32_t joystickAxisFlags{};
    int previousJoystickThrottle{};
    int dx{};
    int dy{};
    int x{};
    int y{};
    int wheel{};
    int hat{-1};
    bool shift{};
    bool control{};
    bool alt{};
    bool quit{};
    unsigned averageFps{};
    int gameTimeMs{};
    int previousLeftPress{};
    int storyCursorX{};
    int storyCursorY{};
    int mouseGrabMode{-1};
    unsigned pressedMouseButtons{};
    bool doubleClick{};
    bool relative{};
#ifdef __ANDROID__
    bool flightControls{};
    bool flightSidebar{};
    bool touchThrottle{};
    float commandedThrottle{};
#endif
    void updateMouseButtons(unsigned pressed, unsigned held);
    static int scaleGamepadStick(int value, int percent);
    static int scaleGamepadTrigger(int value, int percent);
    void updateRudder(int value);

    bool leftDown() const {
        return mouseButtons & 1;
    }

    bool rightDown() const {
        return mouseButtons & 2;
    }

    void queueKey(std::uint16_t gameKey, std::uint16_t scan = 0);
    void queueWindowKey(unsigned key, bool virtualKey);

    unsigned queuedScan() const {
        return keys_[read_].scan;
    }

    void queueText(std::string_view text);
    int S_PopKeyEvent();
    std::optional<std::string> S_GetQueuedKeyText() const;

private:
    std::array<KeyEvent, 4> keys_{};
    unsigned write_{};
    unsigned read_{};
};

class Display {
public:
    Display(int width, int height, int depth) {
        setDimensions(width, height, depth);
    }

    virtual void initializeDevice(const system::SystemState& settings) {
        setDimensions(settings.width, settings.height, settings.depth);
    }

    virtual ~Display() = default;
    InputState input;
    std::function<void()> relieveMemoryPressure;
    std::function<void()> suspendAudio;
    std::function<void()> resumeAudio;
    std::function<void()> pauseMovies;
    std::function<void()> notifyLeave;
#ifdef X3_D3D9
    std::function<void()> onLostDevice;
    std::function<void()> onResetDevice;
    std::function<void()> resetAlphaAndCull;
#else
    std::function<void()> present;
    std::function<void(Rect, std::uint32_t)> fillScreen;
    std::function<void(const Bitmap&, Rect, Rect, bool)> drawScreenImage;
    std::function<bool(const std::filesystem::path&)> saveScreen;
#endif
    int multisampleCount{-1};
    std::uint32_t flags{};
    std::function<void()> clearSceneCameraBuffers;
    void openVideoSurfaces(std::uint32_t requestedFlags);
    int X_GetVideoSurfaceCount(std::uint32_t requestedFlags) const;
    BitmapRef X_GetVideoSurface(int index) const;
    void X_ClearVideoBuffers();
    void X_ClipDisplayDirtyRegions(EBMDisplay& parent, int x, int y,
                                   const std::function<void(const Bitmap&)>& frameRate);

    virtual void withFrontBuffer(const std::function<void()>& draw) {
        draw();
    }

    int scaleX{65536};
    int scaleY{65536};
    int borderX{};
    int borderY{};

    int width() const {
        return width_;
    }

    int height() const {
        return height_;
    }

    int depth() const {
        return depth_;
    }

    Rect full() const {
        return {0, 0, width_, height_};
    }

    // Story and the HUD use full(). The drawable is measured in framebuffer pixels.
    virtual Rect drawableBounds() const {
        return full();
    }

    virtual Rect drawableViewport() const {
        return full();
    }

#ifdef __ANDROID__
    virtual void drawTouchControls(std::vector<touch::Vertex>&) {}
#endif
    virtual void poll() = 0;
    virtual void fill(Rect, std::uint32_t rgb) = 0;
    virtual void stretch(const Bitmap&, Rect source, Rect destination, bool blend) = 0;

    virtual void S_StretchWholeSurface(const Bitmap& bitmap) {
        stretch(bitmap, {0, 0, bitmap.width, bitmap.height}, full(), false);
    }

    virtual void flip() = 0;
    std::function<void()> flipGameFrame;

    void X_FlipVideoBuffers() {
        if (flipGameFrame) {
            flipGameFrame();
        } else {
            flip();
        }
    }

    virtual bool writeScreenshot(const std::filesystem::path&) {
        return false;
    }

    virtual void relativeMouse(bool enabled) = 0;
    virtual std::string keyName(int gameKey) const = 0;

    virtual bool xboxPadConnected() const {
        return (input.flags & system::InputFlag::UseAsGamepad) != 0;
    }

    virtual void setJoystickDeadzone(int) {}

    virtual std::optional<std::string> queuedKeyText() const {
        return input.S_GetQueuedKeyText();
    }

    virtual void setGamma(int) {}

    virtual void forceEffect(int, int, int) {}

    virtual void initializeHeadTracking() {}

    virtual std::optional<HeadPose> readHeadPose() {
        return {};
    }

#ifdef X3_D3D9
    virtual void* device() const {
        return nullptr;
    }
#else
    virtual SDL_Window* sdlWindow() const {
        return nullptr;
    }
#endif

    virtual bool canUpdateMovies() const {
        return false;
    }

protected:
    void setDimensions(int w, int h, int d) {
        width_ = w;
        height_ = h;
        depth_ = d;
        scaleX = scaleY = 65536;
        // S_InitVideo. Linux 0x0819a300 | Windows 0x004f3f90
        if (w > 0 && h > 0) {
            if (std::int64_t(65536) * h / w > 49152) {
                scaleY = int(std::int64_t(65536) * h / w);
            } else {
                scaleY = 49152;
                scaleX = int(std::int64_t(49152) * w / h);
            }
        }
    }

    std::array<BitmapRef, 4> videoSurfaces_{};
    int width_;
    int height_;
    int depth_;
};

// A CPU front/back surface pair, also usable without a window during a location replay.
class SurfaceDisplay : public Display {
public:
    SurfaceDisplay(int width, int height, int depth);
    void fill(Rect, std::uint32_t rgb) override;
    void stretch(const Bitmap&, Rect source, Rect destination, bool blend) override;

    void flip() override {
        front_.swap(back_);
    }

    void withFrontBuffer(const std::function<void()>& draw) override;

    void poll() override {}

    void relativeMouse(bool) override {}

    std::string keyName(int) const override {
        return {};
    }

    const vfs::Bytes& front() const {
        return front_;
    }

protected:
    vfs::Bytes front_;
    vfs::Bytes back_;
};

std::unique_ptr<Display> allocateDisplay(const system::SystemState& settings);

inline std::unique_ptr<Display> X_OpenVideo(const system::SystemState& settings) {
    auto display = allocateDisplay(settings);
    display->initializeDevice(settings);
    display->openVideoSurfaces(settings.videoFlags);
    return display;
}

int Win_MapDirectInputScanCodeToKey(unsigned scan);
int Win_MapGameKeyToDirectInputScanCode(unsigned key);
int S_SDLScancodeToGameKey(unsigned scancode);
int S_GetSDLScancodeForGameKey(unsigned gameKey);

} // namespace x3::video

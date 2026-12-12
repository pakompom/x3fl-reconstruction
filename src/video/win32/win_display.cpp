#include "game/profile.hpp"
#include "video/display.hpp"

#define WIN32_LEAN_AND_MEAN
#define DIRECTINPUT_VERSION 0x0800
#include "engine3d/fixed_math.hpp"
#include "video/raster.hpp"
#include "win_head_tracking.hpp"
#include "win_joystick.hpp"
#include "win_video_mode.hpp"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <d3d9.h>
#include <dinput.h>
#include <stdexcept>
#include <windowsx.h>

namespace x3::video {

namespace InputFlag = system::InputFlag;
namespace VideoFlag = system::VideoFlag;

namespace {
template <class T> struct Interface {
    T* ptr{};

    ~Interface() {
        if (ptr) {
            ptr->Release();
        }
    }

    T* operator->() const {
        return ptr;
    }
};

class WinDisplay final : public Display {
public:
    WinDisplay(int w, int h, int d, IDirect3D9* api = nullptr) : Display(w, h, d), joystick_(input) {
        d3d_.ptr = api;
        if (api) {
            api->AddRef();
        }
    }

    ~WinDisplay() override {
        if (keyboard_.ptr) {
            keyboard_->Unacquire();
        }
        if (mouse_.ptr) {
            mouse_->Unacquire();
        }
        if (window_) {
            DestroyWindow(window_);
        }
        if (d3dx_) {
            FreeLibrary(d3dx_);
        }
    }

    // S_InitVideo / S_Create3DDevice. Windows 0x004f3f90, 0x004f2370 | Linux 0x0819a300, 0x08199890
    void initializeDevice(const system::SystemState& settings) override {
        Display::initializeDevice(settings);
        auto module = GetModuleHandleW(nullptr);
        WNDCLASSW cls{};
        cls.style = CS_HREDRAW | CS_VREDRAW;
        cls.lpfnWndProc = windowProc;
        cls.hInstance = module;
        cls.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        const std::string_view caption = gameProfile().title;
        const std::wstring title(caption.begin(), caption.end());
        cls.lpszClassName = title.c_str();
        RegisterClassW(&cls);
        windowed_ = (settings.videoFlags & VideoFlag::Windowed) != 0;
        bool popup = (settings.videoFlags & VideoFlag::BorderlessWindow) != 0;
        DWORD style = WS_VISIBLE;
        if (popup) {
            style |= WS_POPUP;
        } else if (windowed_) {
            style |= WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        }
        window_ = CreateWindowExW(0, cls.lpszClassName, cls.lpszClassName, style, 0, 0, 640, 480, nullptr,
                                  nullptr, module, this);
        if (!window_) {
            throw std::runtime_error("Could not create game window");
        }
        if (!windowed_) {
            SetCursor(nullptr);
        }
        if (!d3d_.ptr) {
            d3d_.ptr = Direct3DCreate9(D3D_SDK_VERSION);
        }
        if (!d3d_.ptr) {
            throw std::runtime_error("Could not initialize Direct3D 9");
        }
        const unsigned adapter =
            settings.adapterOrdinal < 0 ? D3DADAPTER_DEFAULT : unsigned(settings.adapterOrdinal);
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(d3d_->GetAdapterMonitor(adapter), &monitor);
        const RECT& area = monitor.rcWork;
        int x = area.left;
        int y = area.top;
        if (windowed_) {
            if (width_ < area.right - area.left) {
                x += (area.right - area.left) / 2 - width_ / 2;
            }
            if (height_ < area.bottom - area.top) {
                y += (area.bottom - area.top) / 8 - height_ / 8;
            }
        }
        RECT bounds{x, y, x + width_, y + height_};
        if (windowed_ && !popup) {
            AdjustWindowRectEx(&bounds, style, FALSE, 0);
        }
        SetWindowPos(window_, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                     bounds.bottom - bounds.top, SWP_NOZORDER);
        auto& pp = presentation_;
        pp = {};
        if (!S_CheckAdapterMode(*d3d_.ptr, adapter, window_, settings, pp)) {
            throw std::runtime_error("Unsupported Direct3D video mode");
        }
        D3DCAPS9 caps{};
        d3d_->GetDeviceCaps(adapter, D3DDEVTYPE_HAL, &caps);
        DWORD behavior = D3DCREATE_SOFTWARE_VERTEXPROCESSING;
        if (caps.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT) {
            behavior = D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE;
            if (caps.DevCaps & D3DDEVCAPS_PUREDEVICE) {
                behavior |= D3DCREATE_PUREDEVICE;
            }
        }
        HRESULT hr = d3d_->CreateDevice(adapter, D3DDEVTYPE_HAL, window_, behavior, &pp, &device_.ptr);
        if (FAILED(hr) && pp.MultiSampleType && (pp.Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER)) {
            // Drivers enforcing the D3D9 lockable-backbuffer restriction can still present this same multisample mode.
            pp.Flags &= ~D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
            hr = d3d_->CreateDevice(adapter, D3DDEVTYPE_HAL, window_, behavior, &pp, &device_.ptr);
        }
        if (FAILED(hr)) {
            throw std::runtime_error("Could not create game Direct3D device");
        }
        // S_Create3DDevice queries the newly created backbuffer for the actual multisample type.
        Interface<IDirect3DSurface9> backBuffer;
        D3DSURFACE_DESC description{};
        if (SUCCEEDED(device_->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer.ptr)) &&
            SUCCEEDED(backBuffer->GetDesc(&description))) {
            multisampleCount = int(description.MultiSampleType);
        }
        if (SUCCEEDED(device_->BeginScene())) {
            device_->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0, 1.f, 0);
            device_->EndScene();
        }
        device_->Present(nullptr, nullptr, nullptr, nullptr);
        d3dx_ = LoadLibraryW(L"d3dx9_37.dll");
        ShowWindow(window_, SW_SHOW);
        UpdateWindow(window_);
        if (SUCCEEDED(DirectInput8Create(module, DIRECTINPUT_VERSION, IID_IDirectInput8W,
                                         reinterpret_cast<void**>(&di_.ptr), nullptr))) {
            setupInput(GUID_SysKeyboard, c_dfDIKeyboard, keyboard_, 50);
            setupInput(GUID_SysMouse, c_dfDIMouse2, mouse_, 128);
            joystick_.initialize(*di_.ptr, window_, settings);
        }
    }

    bool xboxPadConnected() const override {
        return joystick_.xboxConnected();
    }

    void initializeHeadTracking() override {
        headTracking_.initialize(window_);
    }

    std::optional<HeadPose> readHeadPose() override {
        return headTracking_.read();
    }

    void setJoystickDeadzone(int percent) override {
        joystick_.deadzone(percent);
    }

    void forceEffect(int type, int x, int z) override {
        joystick_.playForce(type, x, z);
    }

    void* device() const override {
        return device_.ptr;
    }

    // S_UpdateMoviePlayback. Windows 0x004ffaf0 | Linux 0x081845e0 uses graphics initialization.
    bool canUpdateMovies() const override {
        return active_ || (input.flags & InputFlag::RunInBackground);
    }

    void relativeMouse(bool enabled) override {
        if (!enabled) {
            ClipCursor(nullptr);
        }
    }

    std::string keyName(int gameKey) const override {
        unsigned scan = Win_MapGameKeyToDirectInputScanCode(gameKey & 0xfff);
        if (!scan || !keyboard_.ptr) {
            return {};
        }
        // S_FormatKeyCombination / S_ConvertKeyText. Windows 0x004ed740, 0x004ed4b0.
        Interface<IDirectInputDevice8A> ansiKeyboard;
        if (FAILED(keyboard_->QueryInterface(IID_IDirectInputDevice8A,
                                             reinterpret_cast<void**>(&ansiKeyboard.ptr)))) {
            return {};
        }
        DIDEVICEOBJECTINSTANCEA object{};
        object.dwSize = sizeof(object);
        if (FAILED(ansiKeyboard->GetObjectInfo(&object, scan, DIPH_BYOFFSET))) {
            return {};
        }
        const int length = int(std::char_traits<char>::length(object.tszName));
        const int wideLength = MultiByteToWideChar(CP_ACP, 0, object.tszName, length, nullptr, 0);
        std::wstring wide(wideLength, L'\0');
        MultiByteToWideChar(CP_ACP, 0, object.tszName, length, wide.data(), wideLength);
        const int bytes =
            WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLength, nullptr, 0, nullptr, nullptr);
        std::string name(bytes, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLength, name.data(), bytes, nullptr, nullptr);
        return name;
    }

    // S_PollInput. Windows 0x004ecb80 | Linux 0x0819c810
    void poll() override {
        pollKeyboard();
        pollMouse();
        joystick_.poll();
        MSG msg{};
        bool suspended = false;
        while (!input.quit) {
            if (closeRequested_) {
                closeRequested_ = false;
                if (notifyLeave) {
                    notifyLeave();
                } else {
                    input.quit = true;
                }
                continue;
            }
            if (active_ || (input.flags & InputFlag::RunInBackground)) {
                if (!PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    break;
                }
            } else {
                // DirectSound used to handle focus loss. Pause only while the game waits.
                if (!suspended && suspendAudio) {
                    suspendAudio();
                    suspended = true;
                }
                if (GetMessageW(&msg, nullptr, 0, 0) <= 0) {
                    input.quit = true;
                    break;
                }
            }
            if (msg.message == WM_QUIT) {
                input.quit = true;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (suspended && resumeAudio) {
            resumeAudio();
        }
    }

    // X_RectFill / W_RectFill for the video surface. Windows 0x0050c3c0 / 0x004f4890 | Linux 0x080d20d0 / 0x0819ad90
    void fill(Rect rect, std::uint32_t color) override {
        if (rect.left < 0 || rect.top < 0 || rect.right > width_ || rect.bottom > height_ ||
            rect.left >= rect.right || rect.top >= rect.bottom) {
            return;
        }
        Interface<IDirect3DSurface9> back;
        if (FAILED(device_->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back.ptr))) {
            return;
        }
        RECT area{rect.left, rect.top, rect.right, rect.bottom};
        D3DSURFACE_DESC desc{};
        if (SUCCEEDED(back->GetDesc(&desc)) && desc.Pool == D3DPOOL_DEFAULT &&
            (desc.Usage & D3DUSAGE_RENDERTARGET) && SUCCEEDED(device_->ColorFill(back.ptr, &area, color))) {
            return;
        }
        auto packed = color & 0xffffffu;
        if (desc.Format == D3DFMT_R5G6B5) {
            packed = raster::kRgb565.pack(color);
        } else if (desc.Format == D3DFMT_X1R5G5B5) {
            packed = raster::kArgb1555.pack(color & 0xffffffu);
        }
        D3DRECT r{rect.left, rect.top, rect.right, rect.bottom};
        device_->Clear(1, &r, D3DCLEAR_TARGET, packed, 1.f, 0);
    }

    // Windows 0x004f4d80 | Linux 0x0819b1d0
    void S_StretchWholeSurface(const Bitmap& bitmap) override {
        W_RectStretch(*device_.ptr, bitmap, nullptr, nullptr);
    }

    void stretch(const Bitmap& bitmap, Rect src, Rect dst, bool blend) override {
        if (blend) {
            S3D_DrawTexturedScreenRect(bitmap, src, dst);
            return;
        }
        const RECT from{src.left, src.top, src.right, src.bottom};
        const RECT to{dst.left, dst.top, dst.right, dst.bottom};
        W_RectStretch(*device_.ptr, bitmap, &from, &to);
    }

    // Windows 0x004e7a60 | Linux 0x081796f0
    void S3D_DrawTexturedScreenRect(const Bitmap& bitmap, Rect src, Rect dst) {
        if (!bitmap.deviceTexture || bitmap.cube) {
            return;
        }

        struct Vertex {
            float x;
            float y;
            float z;
            float rhw;
            float u;
            float v;
        };

        auto vertex = [&](int x, int y, int u, int v) -> Vertex {
            return {float(x), float(y), 0, 1, float(u) / bitmap.width, float(v) / bitmap.height};
        };
        // ORIGINAL_BEHAVIOR: The gamepad overlay includes the destination's rightmost column and bottom row.
        Vertex quad[]{vertex(dst.left, dst.top, src.left, src.top),
                      vertex(dst.right + 1, dst.top, src.right, src.top),
                      vertex(dst.left, dst.bottom + 1, src.left, src.bottom),
                      vertex(dst.right + 1, dst.bottom + 1, src.right, src.bottom)};
        if (FAILED(device_->BeginScene())) {
            return;
        }
        device_->SetRenderState(D3DRS_ZENABLE, FALSE);
        device_->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        device_->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        device_->SetVertexShader(nullptr);
        device_->SetPixelShader(nullptr);
        device_->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        auto bound = device_->SetTexture(0, bitmap.deviceTexture.get());
        device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        device_->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        device_->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        if (SUCCEEDED(bound) &&
            SUCCEEDED(device_->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vertex)))) {
            device_->SetTexture(0, nullptr);
            if (resetAlphaAndCull) {
                resetAlphaAndCull();
            }
        }
        device_->EndScene();
    }

    // S3D_SetGammaRamp. Windows 0x004da0b0 | Linux retail backend leaves the device ramp alone.
    void setGamma(int value) override {
        if (!device_.ptr) {
            return;
        }
        constexpr float kInverseMax = 1.f / 255.f;
        float exponent = std::log(float(unsigned(value)) * kInverseMax) * -1.4426950409f;
        D3DGAMMARAMP ramp{};
        for (unsigned i = 0; i < 256; ++i) {
            auto channel =
                WORD(engine3d::truncateToWord(std::pow(float(i) * kInverseMax, exponent) * 65535.f));
            ramp.red[i] = ramp.green[i] = ramp.blue[i] = channel;
        }
        device_->SetGammaRamp(0, 0, &ramp);
    }

    // S_FlipScreen, S_Reset3DDevice. Linux 0x0819a240 swaps the SDL window | Windows 0x004f3f30, 0x004f3ca0
    void flip() override {
        if (device_->Present(nullptr, nullptr, nullptr, nullptr) != D3DERR_DEVICELOST) {
            return;
        }
        if (device_->TestCooperativeLevel() != D3DERR_DEVICENOTRESET) {
            return;
        }
        if (onLostDevice) {
            onLostDevice();
        }
        if (SUCCEEDED(device_->Reset(&presentation_)) && onResetDevice) {
            onResetDevice();
        }
    }

    bool writeScreenshot(const std::filesystem::path& base) override {
        // Windows 0x004f3e20 | Linux 0x0819a010
        using Save = HRESULT(WINAPI*)(LPCSTR, int, IDirect3DSurface9*, const PALETTEENTRY*, const RECT*);
        auto save = d3dx_ ? reinterpret_cast<Save>(GetProcAddress(d3dx_, "D3DXSaveSurfaceToFileA")) : nullptr;
        Interface<IDirect3DSurface9> surface;
        if (!save || FAILED(device_->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &surface.ptr))) {
            return false;
        }
        auto filename = base.string() + ".bmp";
        for (int attempt = 0; attempt < 2; ++attempt) {
            HRESULT result = save(filename.c_str(), 0, surface.ptr, nullptr, nullptr);
            if (SUCCEEDED(result)) {
                return true;
            }
            if (result == E_OUTOFMEMORY && relieveMemoryPressure && !relievingMemoryPressure_) {
                relievingMemoryPressure_ = true;
                relieveMemoryPressure();
                relievingMemoryPressure_ = false;
            }
        }
        return false;
    }

private:
    void setupInput(REFGUID guid, const DIDATAFORMAT& format, Interface<IDirectInputDevice8W>& device,
                    DWORD events) {
        if (FAILED(di_->CreateDevice(guid, &device.ptr, nullptr))) {
            return;
        }
        device->SetDataFormat(&format);
        device->SetCooperativeLevel(window_, DISCL_NONEXCLUSIVE | DISCL_FOREGROUND);
        DIPROPDWORD buffer{{sizeof(DIPROPDWORD), sizeof(DIPROPHEADER), 0, DIPH_DEVICE}, events};
        device->SetProperty(DIPROP_BUFFERSIZE, &buffer.diph);
        device->Acquire();
    }

    void flushKeyboard() {
        virtualKeys_.fill(0);
        input.keyDown.fill(0);
        input.keyPressed.fill(0);
        DWORD count = INFINITE;
        keyboard_->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), nullptr, &count, 0);
    }

    // Win_PollDirectInput. Windows 0x004ef2d0 | Linux SDL event loop 0x0819c810
    void pollKeyboard() {
        input.keyPressed.fill(0);
        virtualKeys_.fill(0);
        if (!keyboard_.ptr) {
            return;
        }
        keyboardLayout_ = GetKeyboardLayout(0);
        DIDEVICEOBJECTDATA events[4]{};
        DWORD count = input.averageFps > 10 ? 1 : 4;
        auto status = keyboard_->GetDeviceData(sizeof(events[0]), events, &count, 0);
        if (status == DIERR_INPUTLOST || status == DIERR_NOTACQUIRED) {
            if (FAILED(keyboard_->Acquire())) {
                return;
            }
            flushKeyboard();
            count = input.averageFps > 10 ? 1 : 4;
            status = keyboard_->GetDeviceData(sizeof(events[0]), events, &count, 0);
        }
        if (FAILED(status)) {
            return;
        }
        for (DWORD i = 0; i < count; ++i) {
            if (events[i].dwOfs < 255) {
                input.keyDown[events[i].dwOfs] = BYTE(events[i].dwData);
            }
        }
        auto held = [](auto state) { return (state & 0x80) != 0; };
        if (std::count_if(input.keyDown.begin(), input.keyDown.begin() + 256, held) > 8) {
            flushKeyboard();
        }
        input.shift = held(input.keyDown[DIK_LSHIFT] | input.keyDown[DIK_RSHIFT]);
        input.control = held(input.keyDown[DIK_LCONTROL] | input.keyDown[DIK_RCONTROL]);
        input.alt = held(input.keyDown[DIK_LMENU] | input.keyDown[DIK_RMENU]);
        if (input.alt) {
            input.keyDown[DIK_TAB] = 0;
        }
        for (unsigned scan = 0; scan < 256; ++scan) {
            if (held(input.keyDown[scan])) {
                unsigned vk = MapVirtualKeyExA(scan, MAPVK_VSC_TO_VK, keyboardLayout_);
                if (vk < virtualKeys_.size()) {
                    virtualKeys_[vk] = 0x80;
                }
                int key = Win_MapDirectInputScanCodeToKey(scan);
                input.keyPressed[key] = 1;
                if (scan != DIK_LSHIFT && scan != DIK_RSHIFT) {
                    input.queueKey(key, scan);
                }
            }
        }
    }

    // S_GetQueuedKeyText. Windows 0x004ed5c0 | Linux 0x0819bab0
    std::optional<std::string> queuedKeyText() const override {
        unsigned scan = input.queuedScan();
        if (!scan || !keyboard_.ptr) {
            return {};
        }
        wchar_t chars[10]{};
        // ORIGINAL_DEVIATION: Windows retail caches the first layout for text. Follow the
        // live layout used by the key-state table so switching languages works in editors.
        unsigned key = MapVirtualKeyExA(scan, MAPVK_VSC_TO_VK, keyboardLayout_);
        int n = ToUnicodeEx(key, scan, virtualKeys_.data(), chars, 10, 0, keyboardLayout_);
        if (n <= 0) {
            return {};
        }
        char bytes[40]{};
        int length = WideCharToMultiByte(CP_UTF8, 0, chars, n, bytes, sizeof(bytes), nullptr, nullptr);
        if (length <= 0) {
            return {};
        }
        return std::string(bytes, length);
    }

    void pollMouse() {
        if (!mouse_.ptr) {
            return;
        }
        DIDEVICEOBJECTDATA events[128]{};
        DWORD count = 128;
        auto status = mouse_->GetDeviceData(sizeof(events[0]), events, &count, 0);
        if (status == DIERR_INPUTLOST || status == DIERR_NOTACQUIRED) {
            if (FAILED(mouse_->Acquire())) {
                return;
            }
            count = 128;
            status = mouse_->GetDeviceData(sizeof(events[0]), events, &count, 0);
        }
        if (FAILED(status)) {
            return;
        }
        input.dy = 0;
        input.dx = 0;
        int wheel = 0;
        unsigned pressed = 0;
        for (DWORD i = 0; i < count; ++i) {
            const auto& e = events[i];
            switch (e.dwOfs) {
            case DIMOFS_X:
                input.dx = std::int16_t(input.dx + WORD(e.dwData));
                break;
            case DIMOFS_Y:
                input.dy = std::int16_t(input.dy + WORD(e.dwData));
                break;
            case DIMOFS_Z:
                wheel = std::int16_t(wheel + WORD(e.dwData));
                break;
            default:
                if (e.dwOfs < DIMOFS_BUTTON0 || e.dwOfs > DIMOFS_BUTTON7) {
                    break;
                }
                unsigned bit = 1u << (e.dwOfs - DIMOFS_BUTTON0);
                if (e.dwData & 0x80) {
                    pressed |= bit;
                    heldMouse_ |= bit;
                } else {
                    heldMouse_ &= ~bit;
                }
            }
        }
        input.updateMouseButtons(pressed, heldMouse_);
        if (count) {
            input.x = std::clamp<int>(std::int16_t(input.x + input.dx), 0, width_);
            input.y = std::clamp<int>(std::int16_t(input.y + input.dy), 0, height_);
        }
        if (status == DI_BUFFEROVERFLOW) {
            DIMOUSESTATE2 state{};
            if (SUCCEEDED(mouse_->GetDeviceState(sizeof(state), &state))) {
                heldMouse_ = 0;
                for (unsigned b = 0; b < 8; ++b) {
                    if (state.rgbButtons[b] & 0x80) {
                        heldMouse_ |= 1u << b;
                    }
                }
            }
        }
        // ORIGINAL_BEHAVIOR: An opposite wheel tick discards the previous unconsumed scroll distance.
        if ((input.wheel >= 0 && wheel >= 0) || (input.wheel <= 0 && wheel <= 0)) {
            wheel = std::int16_t(input.wheel + wheel);
        }
        input.wheel = wheel;
    }

    // Win_SetInputDevicesAcquired. Windows 0x004ee0b0
    void setAcquired(bool acquire) {
        heldMouse_ = 0;
        input.pressedMouseButtons = 0;
        input.mouseButtons = 0;
        input.joystickButtons = 0;
        input.keyPressed.fill(0);
        input.doubleClick = false;
        input.control = false;
        input.alt = false;
        input.shift = false;
        if (mouse_.ptr) {
            if (acquire) {
                mouse_->Acquire();
            } else {
                mouse_->Unacquire();
            }
        }
        if (keyboard_.ptr) {
            if (acquire) {
                if (SUCCEEDED(keyboard_->Acquire())) {
                    flushKeyboard();
                }
            } else {
                keyboard_->Unacquire();
            }
        }
        joystick_.setAcquired(acquire);
    }

    // Win_GameWindowProc. Windows 0x004eccf0
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            SetWindowLongPtrW(
                window, GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
        }
        auto* self = reinterpret_cast<WinDisplay*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self) {
            return DefWindowProcW(window, message, w, l);
        }
        switch (message) {
        case WM_NCHITTEST:
            return HTCLIENT;
        case WM_ACTIVATEAPP:
            self->setAcquired(w != 0);
            return 0;
        case WM_ACTIVATE:
            self->active_ = LOWORD(w) != WA_INACTIVE;
            self->setAcquired(self->active_);
            if (!self->active_ && self->pauseMovies) {
                self->pauseMovies();
            }
            return 0;
        case WM_CLOSE:
            self->input.quit = true;
            return 0;
        case WM_SYSCOMMAND:
            switch (w & 0xfff0) {
            case SC_CLOSE:
                self->closeRequested_ = true;
                return 0;
            case SC_SIZE:
            case SC_MOVE:
            case SC_MAXIMIZE:
            case SC_KEYMENU:
            case SC_SCREENSAVE:
            case SC_MONITORPOWER:
                return 1;
            }
            break;
        }
        if (!self->keyboard_.ptr) {
            switch (message) {
            case WM_CHAR:
            case WM_SYSCHAR:
                self->input.queueWindowKey(w, false);
                return 0;
            case WM_KEYDOWN:
                if (w != VK_BACK && w != VK_SPACE && (w < 0x30 || w > 0x6f)) {
                    self->input.queueWindowKey(w, true);
                }
                return 0;
            }
        }
        if (!self->mouse_.ptr) {
            if (self->active_ && !self->windowed_ && message >= WM_NCLBUTTONDOWN &&
                message <= WM_NCRBUTTONUP) {
                message += WM_LBUTTONDOWN - WM_NCLBUTTONDOWN;
            }
            if (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP || message == WM_RBUTTONDOWN ||
                message == WM_RBUTTONUP) {
                unsigned mask = (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP) ? 1 : 2;
                if (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN) {
                    self->heldMouse_ |= mask;
                } else {
                    self->heldMouse_ &= ~mask;
                }
                self->input.mouseButtons = self->input.pressedMouseButtons = self->heldMouse_;
                return 0;
            }
            if (message == WM_LBUTTONDBLCLK) {
                self->input.doubleClick = true;
                return 0;
            }
            if (message == WM_SETCURSOR && self->active_ && self->device_.ptr) {
                POINT point{};
                if (GetCursorPos(&point)) {
                    // ORIGINAL_BUG: The fallback uses screen coordinates with the client-size midpoint.
                    self->input.dx = std::int16_t(point.x - self->width_ / 2);
                    self->input.dy = std::int16_t(point.y - self->height_ / 2);
                    self->input.x =
                        std::clamp<int>(std::int16_t(self->input.x + self->input.dx), 0, self->width_);
                    self->input.y =
                        std::clamp<int>(std::int16_t(self->input.y + self->input.dy), 0, self->height_);
                    SetCursor(nullptr);
                    if (self->input.dx || self->input.dy) {
                        SetCursorPos(self->width_ / 2, self->height_ / 2);
                    }
                }
                return 1;
            }
        }
        return DefWindowProcW(window, message, w, l);
    }

    HWND window_{};
    HMODULE d3dx_{};
    Interface<IDirect3D9> d3d_;
    Interface<IDirect3DDevice9> device_;
    D3DPRESENT_PARAMETERS presentation_{};
    Interface<IDirectInput8W> di_;
    Interface<IDirectInputDevice8W> keyboard_;
    Interface<IDirectInputDevice8W> mouse_;
    WinJoystick joystick_;
    HKL keyboardLayout_{};
    std::array<BYTE, 256> virtualKeys_{};
    unsigned heldMouse_{};
    bool relievingMemoryPressure_{};
    bool active_{true};
    bool windowed_{};
    bool closeRequested_{};
    WinHeadTracking headTracking_;
};
}

std::unique_ptr<Display> allocateDisplay(const system::SystemState& settings) {
    return std::make_unique<WinDisplay>(settings.width, settings.height, settings.depth);
}

std::unique_ptr<Display> allocateDisplay(const system::SystemState& settings, const AdapterCatalog& catalog) {
    return std::make_unique<WinDisplay>(settings.width, settings.height, settings.depth, catalog.api);
}
} // namespace x3::video

#include "win_joystick.hpp"

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <wbemidl.h>

namespace x3fl::video {

namespace InputFlag = system::InputFlag;

namespace {
template <class T> struct Com {
    T* ptr{};

    ~Com() {
        if (ptr) {
            ptr->Release();
        }
    }

    T* operator->() const {
        return ptr;
    }
};

struct BString {
    BSTR value;

    explicit BString(const wchar_t* s) : value(SysAllocString(s)) {}

    ~BString() {
        SysFreeString(value);
    }
};

struct Apartment {
    HRESULT hr = CoInitialize(nullptr);

    ~Apartment() {
        if (SUCCEEDED(hr)) {
            CoUninitialize();
        }
    }
};

// Win_IsXInputDevice. Windows 0x004edd50. Linux selects the SDL device by name.
bool isXInputProduct(DWORD product) {
    Apartment apartment;
    Com<IWbemLocator> locator;
    Com<IWbemServices> services;
    Com<IEnumWbemClassObject> devices;
    BString path(L"\\\\.\\root\\cimv2");
    BString className(L"Win32_PNPEntity");
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator,
                                reinterpret_cast<void**>(&locator.ptr))) ||
        FAILED(locator->ConnectServer(path.value, nullptr, nullptr, nullptr, 0, nullptr, nullptr,
                                      &services.ptr))) {
        return false;
    }
    CoSetProxyBlanket(services.ptr, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    if (FAILED(services->CreateInstanceEnum(className.value, 0, nullptr, &devices.ptr))) {
        return false;
    }
    for (;;) {
        IWbemClassObject* batch[20]{};
        ULONG count = 0;
        if (FAILED(devices->Next(10000, 20, batch, &count)) || !count) {
            return false;
        }
        bool found = false;
        for (ULONG i = 0; i < count; ++i) {
            VARIANT id;
            VariantInit(&id);
            if (SUCCEEDED(batch[i]->Get(L"DeviceID", 0, &id, nullptr, nullptr)) && id.vt == VT_BSTR &&
                id.bstrVal && std::wcsstr(id.bstrVal, L"IG_")) {
                unsigned vid = 0;
                unsigned pid = 0;
                if (auto* field = std::wcsstr(id.bstrVal, L"VID_")) {
                    std::swscanf(field, L"VID_%4X", &vid);
                }
                if (auto* field = std::wcsstr(id.bstrVal, L"PID_")) {
                    std::swscanf(field, L"PID_%4X", &pid);
                }
                found |= MAKELONG(vid, pid) == product;
            }
            VariantClear(&id);
            batch[i]->Release();
        }
        if (found) {
            return true;
        }
    }
}

BOOL CALLBACK selectFirst(const DIDEVICEINSTANCEW* device, void* guid) {
    *static_cast<GUID*>(guid) = device->guidInstance;
    return DIENUM_STOP;
}

BOOL CALLBACK selectEffect(const DIEFFECTINFOW* effect, void* guid) {
    *static_cast<GUID*>(guid) = effect->guid;
    return DIENUM_STOP;
}

void setProperty(IDirectInputDevice8W& device, REFGUID property, DWORD offset, DWORD value,
                 bool byDevice = false) {
    DIPROPDWORD prop{
        {sizeof(DIPROPDWORD), sizeof(DIPROPHEADER), offset, DWORD(byDevice ? DIPH_DEVICE : DIPH_BYOFFSET)},
        value};
    device.SetProperty(property, &prop.diph);
}

void range(IDirectInputDevice8W& device, DWORD offset) {
    DIPROPRANGE r{{sizeof(DIPROPRANGE), sizeof(DIPROPHEADER), offset, DIPH_BYOFFSET}, -65535, 65535};
    device.SetProperty(DIPROP_RANGE, &r.diph);
}

int scaleStick(int value, int percent) {
    int dead = 32767 * percent / 100;
    if (value > dead) {
        return int(65535LL * (value - dead) / (32767 - dead));
    }
    if (value < -dead) {
        return int(65535LL * (value + dead) / (32768 - dead));
    }
    return 0;
}

int scaleTrigger(int value, int percent) {
    int dead = 255 * percent / 100;
    return value <= dead ? 0 : 65535 * (value - dead) / (255 - dead);
}
}

void WinJoystick::releaseDevice() {
    for (auto*& effect : effects_) {
        if (effect) {
            effect->Release();
            effect = nullptr;
        }
    }
    if (device_) {
        device_->Unacquire();
        device_->Release();
        device_ = nullptr;
    }
    failedPolls_ = 0;
}

WinJoystick::~WinJoystick() {
    releaseDevice();
    if (xinput_) {
        FreeLibrary(xinput_);
    }
}

// S_InitIO2 and Win_SelectFirstJoystickGUID. Windows 0x004eef40, 0x004ee230 | Linux 0x0819c4e0
void WinJoystick::initialize(IDirectInput8W& di, HWND window, const system::SystemState& settings) {
    if (!(input_.flags & 0xa)) {
        return;
    }
    directInput_ = &di;
    window_ = window;
    settings_ = &settings;
    xinput_ = LoadLibraryW(L"xinput1_3.dll");
    if (xinput_) {
        readPad_ = reinterpret_cast<ReadPad>(GetProcAddress(xinput_, "XInputGetState"));
    }
    input_.flags &= ~InputFlag::PrimaryStick;
    GUID guid{};
    static_assert(sizeof(guid) == 16);
    std::memcpy(&guid, settings.joystickGuid.data(), 16);
    if (guid != GUID_NULL && SUCCEEDED(di.GetDeviceStatus(guid))) {
        create(guid);
        return;
    }
    di.EnumDevices(DI8DEVCLASS_GAMECTRL, selectFirst, &guid, DIEDFL_ATTACHEDONLY);
    if (guid != GUID_NULL) {
        create(guid);
    } else {
        useXInput();
    }
}

// Win_ResetJoystickCapabilities. Windows 0x004ee070
void WinJoystick::useXInput() {
    padIndex_ = 0;
    input_.flags |= (~(input_.joystickAxisFlags << 11) & 0x40000u) | 0x50a;
    input_.joystickAxisFlags |= 0x3fc;
    input_.flags &= ~InputFlag::ActivePov;
}

bool WinJoystick::xboxConnected() const {
    XINPUT_STATE state{};
    return (input_.flags & InputFlag::PrimaryStick) && padIndex_ >= 0 && readPad_ &&
           readPad_(padIndex_, &state) == ERROR_SUCCESS;
}

// Win_EnumJoystickObjectCapabilities. Windows 0x004eec90 | Linux 0x0819c260
BOOL CALLBACK WinJoystick::enumerateObject(const DIDEVICEOBJECTINSTANCEW* obj, void* data) {
    auto& in = static_cast<WinJoystick*>(data)->input_;
    auto& guid = obj->guidType;
    if (guid == GUID_RzAxis && (in.flags & InputFlag::UseRudder)) {
        in.flags |= InputFlag::ActiveRudder;
    }
    if (guid == GUID_POV && (in.flags & InputFlag::UsePovHat)) {
        in.flags |= InputFlag::ActivePov;
    }
    if (in.flags & InputFlag::UseAsGamepad) {
        in.flags |= InputFlag::AnalogSecondaryStick;
        if (guid == GUID_ZAxis) {
            in.joystickAxisFlags |= 0xc;
        }
    } else if (guid == GUID_ZAxis) {
        in.flags |= InputFlag::ActiveThrottle;
    } else if (guid == GUID_Slider && (in.flags & InputFlag::UseThrottle) &&
               !(in.flags & InputFlag::ThrottlePresent)) {
        in.flags |= InputFlag::UseThrottleSlider | InputFlag::ActiveThrottle;
    }
    return DIENUM_CONTINUE;
}

// S_DICreateJoystick and S_DIPrepareJoystick. Windows 0x004eedb0, 0x004ee340 | Linux 0x0819c260
bool WinJoystick::create(REFGUID guid) {
    if (FAILED(directInput_->CreateDevice(guid, &device_, nullptr))) {
        return false;
    }
    DIDEVICEINSTANCEW info{};
    info.dwSize = sizeof(info);
    if (SUCCEEDED(device_->GetDeviceInfo(&info)) && isXInputProduct(info.guidProduct.Data1)) {
        device_->Release();
        device_ = nullptr;
        useXInput();
        return true;
    }
    input_.flags &= 0xf7e07fffu;
    device_->EnumObjects(enumerateObject, this, DIDFT_ALL);
    if (FAILED(device_->SetDataFormat(&c_dfDIJoystick)) ||
        FAILED(device_->SetCooperativeLevel(window_, DISCL_EXCLUSIVE | DISCL_FOREGROUND))) {
        device_->Release();
        device_ = nullptr;
        return false;
    }
    prepare();
    DIDEVCAPS caps{};
    caps.dwSize = sizeof(caps);
    if (FAILED(device_->GetCapabilities(&caps))) {
        device_->Release();
        device_ = nullptr;
        return false;
    }
    input_.flags |= InputFlag::PrimaryStick;
    if (caps.dwFlags & DIDC_POLLEDDEVICE) {
        input_.flags |= InputFlag::PolledDevice;
    }
    if ((caps.dwFlags & DIDC_FORCEFEEDBACK) && (input_.flags & InputFlag::RequestForceFeedback)) {
        createEffects();
    } else {
        input_.flags &= ~InputFlag::RequestForceFeedback;
    }
    device_->Acquire();
    return true;
}

void WinJoystick::setAcquired(bool active) {
    if (device_) {
        if (!active) {
            device_->Unacquire();
        } else if (device_->Acquire() == DI_OK && (input_.flags & InputFlag::RequestForceFeedback)) {
            createEffects();
        }
    } else if (active && directInput_ && settings_ && (input_.flags & 0xa)) {
        GUID guid{};
        std::memcpy(&guid, settings_->joystickGuid.data(), sizeof(guid));
        if (guid != GUID_NULL) {
            create(guid);
        }
    }
}

void WinJoystick::prepare() {
    device_->Unacquire();
    setProperty(*device_, DIPROP_BUFFERSIZE, 0, 0, true);
    if ((input_.flags & InputFlag::RudderPresent) && (input_.joystickAxisFlags & 4)) {
        input_.flags &= ~InputFlag::ActiveRudder;
        input_.joystickAxisFlags |= 0x30;
    }
    range(*device_, DIJOFS_X);
    range(*device_, DIJOFS_Y);
    if ((input_.flags & InputFlag::RudderEnabled) || (input_.joystickAxisFlags & 0x20)) {
        range(*device_, DIJOFS_RZ);
    }
    constexpr auto kSliderThrottle = InputFlag::UseThrottleSlider | InputFlag::ThrottleActive;
    if ((input_.flags & kSliderThrottle) == kSliderThrottle) {
        range(*device_, DIJOFS_SLIDER(0));
    }
    if ((input_.joystickAxisFlags & 8) || (input_.flags & kSliderThrottle) == InputFlag::ThrottleActive) {
        range(*device_, DIJOFS_Z);
    }
    deadzone(settings_->joyDeadzone);
    if (input_.flags & InputFlag::ThrottleActive) {
        setProperty(*device_, DIPROP_DEADZONE,
                    input_.flags & InputFlag::UseThrottleSlider ? DIJOFS_SLIDER(0) : DIJOFS_Z, 0);
    } else if (input_.joystickAxisFlags & 8) {
        setProperty(*device_, DIPROP_DEADZONE, DIJOFS_Z, 100 * settings_->joyDeadzone);
    }
}

// S_DISetJoystickDeadzone. Windows 0x004ee250
void WinJoystick::deadzone(int percent) {
    if (!device_) {
        return;
    }
    device_->Unacquire();
    setProperty(*device_, DIPROP_DEADZONE, DIJOFS_X, 100 * percent);
    setProperty(*device_, DIPROP_DEADZONE, DIJOFS_Y, 100 * percent);
    if (input_.flags & InputFlag::RudderEnabled) {
        setProperty(*device_, DIPROP_DEADZONE, DIJOFS_RZ, 100 * percent);
    }
}

// Win_PollDirectInput. Windows 0x004ef2d0 | Linux S_PollSDLInputEvents 0x0819c810
void WinJoystick::poll() {
    if (!(input_.flags & InputFlag::PrimaryStick)) {
        return;
    }
    if (!device_) {
        if (padIndex_ >= 0) {
            readXInput();
        }
        return;
    }
    if (input_.flags & InputFlag::PolledDevice) {
        device_->Poll();
    }
    DIJOYSTATE state{};
    auto hr = device_->GetDeviceState(sizeof(state), &state);
    if ((hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) && SUCCEEDED(device_->Acquire())) {
        device_->Poll();
        hr = device_->GetDeviceState(sizeof(state), &state);
    }
    if (FAILED(hr)) {
        if (++failedPolls_ > 1001) {
            releaseDevice();
            input_.flags &= 0xf7e07fffu;
            input_.joystickButtons = 0;
            input_.joystickAxes.fill(0);
            input_.hat = -1;
            filteredRudder_ = 0;
        }
        return;
    }
    failedPolls_ = 0;
    input_.joystickButtons = 0;
    for (unsigned i = 0; i < 32; ++i) {
        if (state.rgbButtons[i] & 0x80) {
            input_.joystickButtons |= 1u << i;
        }
    }
    auto& axes = input_.joystickAxes;
    auto mode = [&](int v, unsigned mask) {
        return input_.flags & mask ? v : input_.flags & (mask << 1) ? (v > 0) - (v < 0) : 0;
    };
    axes[0] = mode(state.lX, 0x100);
    axes[1] = mode(state.lY, 0x100);
    axes[2] = (input_.flags & InputFlag::SecondaryStick) && (input_.joystickAxisFlags & 8)
                  ? mode(state.lZ, 0x400)
                  : 0;
    axes[3] = (input_.joystickAxisFlags & 0x30) == 0x30 ? state.lRz : 0;
    axes[4] = 0;
    if ((input_.flags & InputFlag::ActiveRudder) == InputFlag::ActiveRudder) {
        filteredRudder_ = ((state.lRz & ~15) + 4 * filteredRudder_) / 5;
        axes[4] = filteredRudder_;
    }
    axes[5] = 0;
    if (input_.flags & InputFlag::ThrottlePresent) {
        int v = (input_.flags & InputFlag::UseThrottleSlider ? state.rglSlider[0] : state.lZ) & ~255;
        if (input_.flags & InputFlag::ThrottleActive) {
            input_.previousJoystickThrottle = axes[5] = v;
        } else if (input_.previousJoystickThrottle != v) {
            input_.flags |= InputFlag::ThrottleActive;
            axes[5] = v;
        }
    }
    input_.hat =
        (input_.flags & InputFlag::ActivePov) == InputFlag::ActivePov && LOWORD(state.rgdwPOV[0]) != 0xffff
            ? int(state.rgdwPOV[0])
            : -1;
}

void WinJoystick::readXInput() {
    XINPUT_STATE state{};
    if (!readPad_ || readPad_(padIndex_, &state) != ERROR_SUCCESS) {
        input_.flags &= (input_.joystickAxisFlags << 11) | 0xfffbfaffu;
        input_.joystickAxisFlags &= ~0x3fcu;
        input_.flags &= ~InputFlag::ActivePov;
        return;
    }
    input_.flags |= 0x500 | (~(input_.joystickAxisFlags << 11) & 0x40000);
    input_.flags &= ~InputFlag::ActivePov;
    input_.joystickAxisFlags |= 0x3fc;
    const auto& pad = state.Gamepad;
    auto& dead = settings_->axisDeadzone;
    auto& axes = input_.joystickAxes;
    axes[0] = scaleStick(pad.sThumbLX, dead[0]);
    axes[1] = scaleStick(-int(pad.sThumbLY), dead[1]);
    axes[2] = scaleStick(pad.sThumbRX, dead[2]);
    axes[3] = scaleStick(-int(pad.sThumbRY), dead[3]);
    axes[6] = scaleTrigger(pad.bLeftTrigger, dead[6]);
    axes[7] = scaleTrigger(pad.bRightTrigger, dead[7]);
    input_.joystickButtons = pad.wButtons;
    constexpr unsigned kDiagonals[]{6, 10, 5, 9};
    for (unsigned i = 0; i < 4; ++i) {
        if ((input_.joystickButtons & kDiagonals[i]) == kDiagonals[i]) {
            input_.joystickButtons = (input_.joystickButtons & ~kDiagonals[i]) | (1u << (16 + i));
        }
    }
    input_.hat = -1;
}

// S_DICreateAllEffects and Win_CreateForceFeedbackEffect. Windows 0x004eeab0, 0x004ee710
void WinJoystick::createEffects() {
    for (auto*& effect : effects_) {
        if (effect) {
            effect->Release();
            effect = nullptr;
        }
    }
    constexpr DWORD kGains[]{0, 5000, 7500, 10000};
    DWORD gain = kGains[std::clamp(settings_->forceFeedbackGain, 0, 3)];
    constexpr int kTypes[]{8, 1, 2, 4};
    for (unsigned i = 0; i < 4; ++i) {
        int type = kTypes[i];
        GUID guid{};
        device_->EnumEffects(selectEffect, &guid, type == 2 ? DIEFT_PERIODIC : DIEFT_CONSTANTFORCE);
        if (guid == GUID_NULL) {
            continue;
        }
        DWORD axes[]{DWORD(type == 4 ? DIJOFS_Y : DIJOFS_X), DIJOFS_Y};
        LONG directions[]{type == 4 ? 1 : 0, 0};
        DICONSTANTFORCE force{type == 8 ? 0 : 10000};
        DIPERIODIC periodic{10000, 0, 0, 100000};
        DIENVELOPE envelope{sizeof(DIENVELOPE), 0, 0, 0, 1000000};
        DIEFFECT effect{};
        effect.dwSize = sizeof(effect);
        effect.dwFlags = DIEFF_OBJECTOFFSETS | (type == 1 ? DIEFF_POLAR : DIEFF_CARTESIAN);
        effect.dwDuration = type == 8 ? INFINITE : type == 1 ? 200000 : type == 2 ? 1000000 : 20000;
        effect.dwGain = gain;
        effect.dwTriggerButton = DIEB_NOTRIGGER;
        effect.cAxes = (type == 8 || type == 1) ? 2 : 1;
        effect.rgdwAxes = axes;
        effect.rglDirection = directions;
        effect.cbTypeSpecificParams = type == 2 ? sizeof(periodic) : sizeof(force);
        effect.lpvTypeSpecificParams = type == 2 ? static_cast<void*>(&periodic) : static_cast<void*>(&force);
        if (type == 2) {
            effect.lpEnvelope = &envelope;
        }
        if (type == 8) {
            device_->Unacquire();
            setProperty(*device_, DIPROP_AUTOCENTER, 0, DIPROPAUTOCENTER_OFF, true);
            device_->Acquire();
        }
        if (SUCCEEDED(device_->CreateEffect(guid, &effect, &effects_[i], nullptr)) && type == 8) {
            effects_[i]->Start(1, 0);
        }
    }
}

// S_DIPlayForceEffect. Windows 0x004eeb60 | Linux no device effect at S_CollisionObjects
void WinJoystick::playForce(int index, int direction, int) {
    if (unsigned(index) >= effects_.size() || !effects_[index] ||
        !(input_.flags & InputFlag::RequestForceFeedback)) {
        return;
    }
    if (index == 1) {
        LONG angles[]{direction, 0};
        DIEFFECT effect{};
        effect.dwSize = sizeof(effect);
        effect.dwFlags = DIEFF_POLAR | DIEFF_OBJECTOFFSETS;
        effect.cAxes = 2;
        effect.rglDirection = angles;
        if (FAILED(effects_[index]->SetParameters(&effect, DIEP_DIRECTION))) {
            return;
        }
    }
    effects_[index]->Start(1, 0);
}
} // namespace x3fl::video

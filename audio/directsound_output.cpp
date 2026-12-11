#include "platform.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "eax_rooms.hpp"

#include <windows.h>
#include <algorithm>
#include <cstring>
#include <dsound.h>
#include <mmsystem.h>

namespace x3fl::audio {
namespace {

constexpr GUID kEaxDeviceClass{0xca503b60, 0xb176, 0x11d4, {0xa0, 0x94, 0xd0, 0xc0, 0xbf, 0x3a, 0x56, 0x0c}};
constexpr GUID kEaxListenerProperties{
    0xc4d79f1e, 0xf1ac, 0x436b, {0xa8, 0x1d, 0xa7, 0x38, 0xe7, 0x04, 0x54, 0x69}};

template <class T> void releaseInterface(T*& object) {
    if (object) {
        object->Release();
        object = nullptr;
    }
}

class DirectSoundOutput final : public NativeOutput {
    struct Slot {
        IDirectSoundBuffer* buffer{};
        IDirectSound3DBuffer* spatial{};
        std::weak_ptr<Sample> sample;
        bool pending3D{};
    };

    std::array<Slot, 32> slots_;
    IDirectSound8* device_{};
    IDirectSoundBuffer* primary_{};
    IDirectSound3DListener* listener_{};
    IDirectSoundBuffer* propertyBuffer_{};
    IDirectSound3DBuffer* property3D_{};
    IKsPropertySet* properties_{};
    WindowsAudioOptions options_;
    LONG oldMaster_{};
    bool uninitializeCom_{};
    bool lowMemory_{};
    bool eaxRequested_{};
    int environment_{};
    int room_{};

    bool valid(int n) const {
        return n >= 0 && n < 32;
    }

    IDirectSound3DBuffer* spatial(int n) const {
        return listener_ && valid(n) ? slots_[n].spatial : nullptr;
    }

    template <class F> HRESULT allocate(F make) {
        HRESULT result{};
        for (int attempts = 0; attempts < 2; ++attempts) {
            result = make();
            if (SUCCEEDED(result)) {
                break;
            }
            if (result == E_OUTOFMEMORY && options_.relieveMemoryPressure && !lowMemory_) {
                lowMemory_ = true;
                options_.relieveMemoryPressure();
                lowMemory_ = false;
            }
        }
        return result;
    }

    // Linux OpenAL has no EAX property path | Windows 0x004f7000, 0x004f7680
    bool createEaxDevice() {
        if (FAILED(allocate([&] {
                return CoCreateInstance(kEaxDeviceClass, nullptr, CLSCTX_INPROC_SERVER, IID_IDirectSound8,
                                        reinterpret_cast<void**>(&device_));
            }))) {
            return false;
        }
        if (FAILED(allocate([&] { return device_->Initialize(nullptr); }))) {
            return false;
        }
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, 8000, 8000, 1, 8, 0};
        DSBUFFERDESC desc{sizeof(desc)};
        desc.dwFlags = DSBCAPS_CTRL3D | DSBCAPS_LOCSOFTWARE;
        desc.dwBufferBytes = 4;
        desc.lpwfxFormat = &format;
        if (allocate([&] { return device_->CreateSoundBuffer(&desc, &propertyBuffer_, nullptr); }) != DS_OK ||
            propertyBuffer_->QueryInterface(IID_IDirectSound3DBuffer,
                                            reinterpret_cast<void**>(&property3D_)) != S_OK ||
            FAILED(property3D_->QueryInterface(IID_IKsPropertySet, reinterpret_cast<void**>(&properties_)))) {
            return false;
        }
        DWORD support{};
        if (FAILED(properties_->QuerySupport(kEaxListenerProperties, 1, &support)) || (support & 3) != 3) {
            return false;
        }
        auto initial = *eax::preset(13, 23);
        properties_->Set(kEaxListenerProperties, 1, nullptr, 0, &initial, sizeof(initial));
        return true;
    }

    void releasePropertyDevice() {
        releaseInterface(properties_);
        releaseInterface(property3D_);
        releaseInterface(propertyBuffer_);
        releaseInterface(device_);
    }

    // Linux 0x08181fd0 | Windows 0x004f78e0
    bool create(const std::shared_ptr<Sample>& sample, int n) {
        auto& slot = slots_[n];
        WAVEFORMATEX format{WAVE_FORMAT_PCM,
                            1,
                            sample->sourceRate,
                            static_cast<DWORD>(sample->sourceRate * sample->bytesPerSample),
                            static_cast<WORD>(sample->bytesPerSample),
                            static_cast<WORD>(8 * sample->bytesPerSample),
                            0};
        DSBUFFERDESC desc{sizeof(desc)};
        desc.dwFlags =
            (sample->pcmFlags & PcmFlag::Control3D) && listener_
                ? DSBCAPS_STATIC | DSBCAPS_CTRL3D | DSBCAPS_CTRLVOLUME | DSBCAPS_MUTE3DATMAXDISTANCE
                : DSBCAPS_STATIC | DSBCAPS_LOCSOFTWARE | DSBCAPS_CTRLFREQUENCY | DSBCAPS_CTRLPAN |
                      DSBCAPS_CTRLVOLUME;
        desc.dwBufferBytes = static_cast<DWORD>(sample->pcm.size());
        desc.lpwfxFormat = &format;
        if (allocate([&] { return device_->CreateSoundBuffer(&desc, &slot.buffer, nullptr); }) != S_OK) {
            return false;
        }
        auto* buffer = slot.buffer;
        void* first{};
        void* second{};
        DWORD firstBytes{};
        DWORD secondBytes{};
        if (buffer->Lock(0, desc.dwBufferBytes, &first, &firstBytes, &second, &secondBytes, 0) != DS_OK) {
            return false;
        }
        std::memcpy(first, sample->pcm.data(), firstBytes);
        if (second) {
            std::memcpy(second, sample->pcm.data() + firstBytes, secondBytes);
        }
        // ORIGINAL_BEHAVIOR: The lock starts at zero. Even if it wrapped, Unlock gets the full
        // sample length as the first region and an empty second region.
        if (buffer->Unlock(first, desc.dwBufferBytes, nullptr, 0) != DS_OK || buffer->SetVolume(0) != DS_OK) {
            return false;
        }
        slot.sample = sample;
        if (sample->pcmFlags & PcmFlag::Control3D) {
            return buffer->QueryInterface(IID_IDirectSound3DBuffer,
                                          reinterpret_cast<void**>(&slot.spatial)) == S_OK;
        }
        return buffer->SetPan(0) == DS_OK;
    }

public:
    explicit DirectSoundOutput(const WindowsAudioOptions& options) : options_(options) {}

    // S_InitAudio. Linux 0x08181d00 | Windows 0x004f72e0
    bool initializeDevice(SoundSettings& settings, void* nativeWindow) override {
        driverState_ = system::RecordCharge<0, 20>(true);
        auto window = static_cast<HWND>(nativeWindow);
        if (settings.deviceFlags & DeviceFlag::NoEffects) {
            return true;
        }
        uninitializeCom_ = SUCCEEDED(CoInitialize(nullptr));
        eaxRequested_ = (settings.deviceFlags & DeviceFlag::EaxRequested) != 0;
        if (!eaxRequested_ || !createEaxDevice()) {
            releasePropertyDevice();
            if (DirectSoundCreate8(&DSDEVID_DefaultPlayback, &device_, nullptr) != DS_OK) {
                settings.deviceFlags &= ~(DeviceFlag::EffectsEnabled | DeviceFlag::NoEffects);
                return true;
            }
            settings.deviceFlags |= DeviceFlag::DefaultDirectSound;
        }
        DSCAPS caps{sizeof(caps)};
        device_->GetCaps(&caps);
        if (device_->SetCooperativeLevel(window, DSSCL_PRIORITY) != DS_OK) {
            settings.deviceFlags &= ~(DeviceFlag::EffectsEnabled | DeviceFlag::NoEffects);
            return true;
        }
        for (DWORD flags :
             {DWORD(DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRL3D | DSBCAPS_CTRLPAN | DSBCAPS_CTRLVOLUME),
              DWORD(DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRL3D), DWORD(DSBCAPS_PRIMARYBUFFER)}) {
            DSBUFFERDESC desc{sizeof(desc)};
            desc.dwFlags = flags;
            if (device_->CreateSoundBuffer(&desc, &primary_, nullptr) == DS_OK) {
                break;
            }
        }
        if (!primary_) {
            return false;
        }
        primary_->QueryInterface(IID_IDirectSound3DListener, reinterpret_cast<void**>(&listener_));
        if (primary_->Play(0, 0, DSBPLAY_LOOPING) != DS_OK) {
            return false;
        }
        WAVEFORMATEX format{options_.formatTag,
                            options_.channels,
                            options_.sampleRate,
                            options_.bytesPerSecond,
                            options_.blockAlign,
                            options_.bitsPerSample,
                            0};
        primary_->SetFormat(&format);
        primary_->GetVolume(&oldMaster_);
        if (settings.deviceFlags & DeviceFlag::EffectsEnabled) {
            primary_->SetVolume(-6);
            primary_->SetPan(0);
        }
        if (listener_) {
            listener_->SetDopplerFactor(1, DS3D_DEFERRED);
            listener_->SetDistanceFactor(0.001f, DS3D_DEFERRED);
            listener_->SetRolloffFactor(1.5f, DS3D_DEFERRED);
            listener_->SetPosition(0, 0, 0, DS3D_DEFERRED);
            listener_->CommitDeferredSettings();
        }
        return true;
    }

    // Linux 0x08181e00 | Windows 0x004f75e0
    ~DirectSoundOutput() override {
        for (int i = 0; i < 32; ++i) {
            release(i);
        }
        if (primary_) {
            primary_->SetVolume(oldMaster_);
        }
        releaseInterface(listener_);
        releaseInterface(primary_);
        releasePropertyDevice();
        if (uninitializeCom_) {
            CoUninitialize();
        }
    }

    void* playbackDevice() const override {
        return device_;
    }

    // Linux 0x08181020 | Windows 0x004f6af0
    bool play(const std::shared_ptr<Sample>& sample, int n, int frames, int rate, int volume,
              std::int16_t pan, int fx) override {
        if (!sample || !device_ || !valid(n)) {
            return false;
        }
        auto& slot = slots_[n];
        if (slot.buffer) {
            slot.buffer->Stop();
            if (slot.sample.lock() != sample || (sample->flags & EffectFlag::Continued)) {
                release(n);
            }
        }
        if (!rate) {
            rate = sample->sampleRate;
        }
        if (!volume) {
            volume = sample->volume;
        }
        int level = engine3d::wrap(std::int64_t(fx) * volume) / 320;
        int millibels = level ? engine3d::wrap(5000LL * level) / 256 - 5000 : DSBVOLUME_MIN;
        if (slot.buffer) {
            DWORD status{};
            slot.buffer->GetStatus(&status);
            if ((status & DSBSTATUS_BUFFERLOST) && slot.buffer->Restore() != DS_OK) {
                return false;
            }
        } else if (!create(sample, n)) {
            release(n);
            return false;
        }
        slot.buffer->SetVolume(std::min(0, millibels));
        slot.pending3D = (sample->pcmFlags & PcmFlag::Control3D) != 0;
        if (slot.pending3D) {
            return true;
        }
        slot.buffer->SetPan(156 * (pan ? int(pan) : 64) - 10000);
        slot.buffer->SetFrequency(static_cast<DWORD>(rate));
        if (slot.buffer->Play(0, 0, frames == -1 ? DSBPLAY_LOOPING : 0) == DS_OK) {
            return true;
        }
        release(n);
        return false;
    }

    // Linux 0x08181be0, 0x08182110 | Windows 0x004f7b00, inlined at 0x004b6750
    void stop(int n) override {
        if (valid(n) && slots_[n].buffer) {
            slots_[n].buffer->Stop();
        }
    }

    void release(int n) override {
        if (!valid(n)) {
            return;
        }
        auto& slot = slots_[n];
        stop(n);
        releaseInterface(slot.spatial);
        releaseInterface(slot.buffer);
        slot = {};
    }

    bool idle(int n) override {
        if (!valid(n) || !slots_[n].buffer || slots_[n].pending3D) {
            return false;
        }
        DWORD status{};
        slots_[n].buffer->GetStatus(&status);
        return !(status & DSBSTATUS_PLAYING);
    }

    // Linux 0x08181ec0 | Windows inlined in 0x004b85c0
    void setMasterVolume(std::int16_t volume) override {
        if (primary_) {
            primary_->SetVolume(static_cast<std::int16_t>(6 * volume - 1536));
        }
    }

    // Linux 0x08181cc0 (stub) | Windows 0x004f7250
    void setRoom(int environment, int room) override {
        auto* preset = eax::preset(environment, room);
        if (!eaxRequested_ || !preset) {
            return;
        }
        environment_ = environment;
        room_ = room;
        if (properties_) {
            auto block = *preset;
            properties_->Set(kEaxListenerProperties, 1, nullptr, 0, &block, sizeof(block));
        }
    }

    // Linux 0x08181360 | Windows 0x004f6cc0
    bool configure(int n, const SoundCone& c, int fx) override {
        auto* src = spatial(n);
        if (!src) {
            return false;
        }
        int level = engine3d::wrap(std::int64_t(static_cast<std::int16_t>(c.volume)) * fx) / 256;
        if (slots_[n].buffer->SetVolume(engine3d::wrap(5000LL * level) / 256 - 5000) != DS_OK) {
            return false;
        }
        src->SetMode(DS3DMODE_NORMAL, DS3D_IMMEDIATE);
        DS3DBUFFER params{sizeof(params)};
        params.dwInsideConeAngle = c.innerAngle;
        params.dwOutsideConeAngle = c.outerAngle;
        params.vConeOrientation = {c.direction.x / 65536.0f, c.direction.y / 65536.0f,
                                   c.direction.z / 65536.0f};
        params.lConeOutsideVolume = -500;
        params.flMinDistance = c.minDistance > 0 ? float(c.minDistance) : 1.0f;
        // ORIGINAL_BEHAVIOR: DirectSound receives INT_MAX converted to float, irrespective of the supplied maximum.
        params.flMaxDistance = float(INT32_MAX);
        params.dwMode = DS3DMODE_NORMAL;
        return src->SetAllParameters(&params, DS3D_IMMEDIATE) == DS_OK;
    }

    // Linux 0x08181710 | Windows 0x004f6e10
    bool position(int n, engine3d::Vec3 v) override {
        auto* src = spatial(n);
        return src && src->SetPosition(float(v.x), float(v.y), float(v.z), DS3D_DEFERRED) == DS_OK;
    }

    // Linux 0x08181780 | Windows 0x004f6e70
    bool direction(int n, engine3d::Vec3 v) override {
        auto* src = spatial(n);
        return src && src->SetConeOrientation(v.x / 65536.0f, v.y / 65536.0f, v.z / 65536.0f,
                                              DS3D_DEFERRED) == DS_OK;
    }

    // Linux 0x08181990 | Windows 0x004f6f60
    bool velocity(int n, engine3d::Vec3 v) override {
        auto* src = spatial(n);
        return src && src->SetVelocity(float(v.x), float(v.y), float(v.z), DS3D_DEFERRED) == DS_OK;
    }

    // Linux 0x08181800 | Windows 0x004f6ee0
    bool channelVolume(int n, std::int16_t volume, int fx) override {
        if (!valid(n) || !slots_[n].buffer) {
            return false;
        }
        int level = engine3d::wrap(std::int64_t(volume) * fx) / 256;
        if (slots_[n].buffer->SetVolume(engine3d::wrap(5000LL * level) / 256 - 5000) != DS_OK) {
            return false;
        }
        auto* src = spatial(n);
        return !src || src->SetConeOutsideVolume(-500, DS3D_DEFERRED) == DS_OK;
    }

    // Linux 0x08181a20 | Windows 0x004f6fc0
    bool startLooping(int n) override {
        if (!valid(n) || !slots_[n].buffer) {
            return true;
        }
        slots_[n].pending3D = false;
        slots_[n].buffer->Stop();
        return slots_[n].buffer->Play(0, 0, DSBPLAY_LOOPING) == DS_OK;
    }

    // Linux 0x08181ab0, 0x08181b30, 0x08181b80 | Windows inlined in 0x00495b90
    bool resetListener() override {
        if (!listener_) {
            return false;
        }
        const HRESULT orientation = listener_->SetOrientation(0, 0, 1, 0, 1, 0, DS3D_DEFERRED);
        const HRESULT position = listener_->SetPosition(0, 0, 0, DS3D_DEFERRED);
        const HRESULT velocity = listener_->SetVelocity(0, 0, 0, DS3D_DEFERRED);
        return orientation == DS_OK && position == DS_OK && velocity == DS_OK;
    }

    // Linux 0x08181aa0 | Windows inlined in 0x0048bbf0
    bool commitListener() override {
        return listener_ && listener_->CommitDeferredSettings() == DS_OK;
    }

    void suspend() override {}

    void resume() override {}
};
}

std::unique_ptr<NativeOutput> NativeOutput::allocate(const WindowsAudioOptions& options) {
    return std::make_unique<DirectSoundOutput>(options);
}
} // namespace x3fl::audio
#endif

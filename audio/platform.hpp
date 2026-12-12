#pragma once

#include "sound_system.hpp"
#include "wave_format.hpp"

namespace x3fl::audio {

// Sound effects and movies share a 50 dB range. Each backend handles muting separately.
constexpr int volumeToMillibels(int level) {
    return engine3d::wrappingProduct(5000, level) / 256 - 5000;
}

struct SoundCone {
    std::uint32_t outerAngle{};
    std::uint32_t innerAngle{};
    engine3d::Vec3 direction{};
    int minDistance{};
    int maxDistance{};
    int volume{};
};

struct WindowsAudioOptions : WaveFormat {
    std::function<void()> relieveMemoryPressure;
};

class NativeOutput : public ChannelOutput {
public:
    // Creates the platform's channel bank. The Windows path takes the game HWND.
    // Device initialization updates the capability flags consumed by SFX.
    static std::unique_ptr<NativeOutput> allocate(const WindowsAudioOptions& windows = {});
    virtual bool initializeDevice(SoundSettings& settings, void* window) = 0;

    static std::unique_ptr<NativeOutput> open(SoundSettings& settings, void* window = nullptr,
                                              const WindowsAudioOptions& windows = {}) {
        auto output = allocate(windows);
        return output && output->initializeDevice(settings, window) ? std::move(output) : nullptr;
    }

    // Shared with the platform movie mixer (ALCcontext or IDirectSound8).
    virtual void* playbackDevice() const = 0;
    virtual bool configure(int channel, const SoundCone& cone, int effectsVolume) = 0;
    virtual bool position(int channel, engine3d::Vec3 point) = 0;
    virtual bool direction(int channel, engine3d::Vec3 vector) = 0;
    virtual bool velocity(int channel, engine3d::Vec3 vector) = 0;
    virtual bool channelVolume(int channel, std::int16_t volume, int effectsVolume) = 0;
    virtual bool startLooping(int channel) = 0;
    virtual bool resetListener() = 0;
    virtual bool commitListener() = 0;
    virtual void suspend() = 0;
    virtual void resume() = 0;

protected:
    system::RecordCharge<0, 20> driverState_;
};

} // namespace x3fl::audio

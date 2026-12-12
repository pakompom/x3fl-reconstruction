#pragma once

#include "sound_system.hpp"

namespace x3::audio {

// Sound effects and movies share a 50 dB range.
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

class OpenALContext;

class NativeOutput : public ChannelOutput {
public:
    static std::unique_ptr<NativeOutput> allocate();
    // Effects and media share a device. On failure, disable sound for this session.
    virtual void initializeDevice(SoundSettings& settings) = 0;

    std::shared_ptr<OpenALContext> context() const {
        return context_;
    }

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
    std::shared_ptr<OpenALContext> context_;
    system::RecordCharge<0, 20> driverState_;
};

} // namespace x3::audio

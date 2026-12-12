#include "platform.hpp"

#ifndef _WIN32
#include "openal_context.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::audio {
namespace {
using engine3d::Vec3;

float gain(int millibels) {
    return millibels < -9999 ? 0.0f : std::pow(10.0f, static_cast<float>(millibels) / 2000.0f);
}

// Linux 0x08180f80 | Windows uses IDirectSoundBuffer::SetPan in 0x004f6af0
void setPan(ALuint source, int pan) {
    double angle = pan * 0.0001570796326794897;
    alSource3f(source, AL_POSITION, static_cast<float>(std::sin(angle)), 0,
               static_cast<float>(-std::cos(angle)));
}

class OpenALOutput final : public NativeOutput {
    struct Slot {
        ALuint source{};
        ALuint buffer{};
        system::RecordCharge<0, 8> handles{};
        std::weak_ptr<Sample> sample;
        bool pending3D{};
    };

    std::array<Slot, 32> slots_;
    std::shared_ptr<OpenALContext> context_;
    float savedGain_{};

    static bool valid(int n) {
        return n >= 0 && n < 32;
    }

    ALuint source(int n) const {
        return valid(n) ? slots_[n].source : 0;
    }

    // Linux 0x08181fd0 | Windows 0x004f78e0 (DirectSound buffer creation)
    bool create(const std::shared_ptr<Sample>& sample, int n) {
        auto& slot = slots_[n];
        slot.handles = system::RecordCharge<0, 8>(true);
        alGenSources(1, &slot.source);
        alGenBuffers(1, &slot.buffer);
        if (!slot.source || !slot.buffer) {
            release(n);
            return false;
        }
        alBufferData(slot.buffer, sample->bytesPerSample == 2 ? AL_FORMAT_MONO16 : AL_FORMAT_MONO8,
                     sample->pcm.data(), static_cast<ALsizei>(sample->pcm.size()), sample->sourceRate);
        alSourceQueueBuffers(slot.source, 1, &slot.buffer);
        alSourcef(slot.source, AL_GAIN, 1.0f);
        if (!(sample->pcmFlags & PcmFlag::Control3D)) {
            setPan(slot.source, 0);
        }
        slot.sample = sample;
        return true;
    }

public:
    bool initializeDevice(SoundSettings& settings, void*) override {
        driverState_ = system::RecordCharge<0, 20>(true);
        if (!(settings.deviceFlags & DeviceFlag::NoEffects) && !initialize()) {
            // ORIGINAL_DEVIATION: Linux persists disabled audio settings on failure.
            // Mute only this session so the next launch can retry the default device.
            settings.deviceFlags &= ~(DeviceFlag::EffectsEnabled | DeviceFlag::MusicEnabled);
            settings.deviceFlags |= DeviceFlag::NoEffects | DeviceFlag::NoMusic;
        }
        return true;
    }

    // Linux 0x08160780, 0x08181d00 | Windows 0x004f72e0
    bool initialize() {
        context_ = OpenALContext::acquire();
        if (!context_) {
            return false;
        }
        alDistanceModel(AL_INVERSE_DISTANCE_CLAMPED);
        alDopplerFactor(1);
        alSpeedOfSound(343300);
        return true;
    }

    void* playbackDevice() const override {
        return context_ ? context_->get() : nullptr;
    }

    ~OpenALOutput() override {
        if (context_) {
            for (int i = 0; i < 32; ++i) {
                release(i);
            }
        }
    }

    // Linux 0x08181020 | Windows 0x004f6af0
    bool play(const std::shared_ptr<Sample>& sample, int n, int frames, int rate, int volume,
              std::int16_t pan, int effectsVolume) override {
        if (!sample || !valid(n) || !context_) {
            return false;
        }
        auto& slot = slots_[n];
        if (slot.source) {
            alSourceStop(slot.source);
            if (slot.sample.lock() != sample || (sample->flags & EffectFlag::Continued)) {
                release(n);
            }
        }
        if (!slot.source && !create(sample, n)) {
            return false;
        }
        const auto src = slot.source;
        if (!volume) {
            volume = sample->volume;
        }
        if (!rate) {
            rate = sample->sampleRate;
        }
        int level = engine3d::wrap(std::int64_t(effectsVolume) * volume) / 320;
        // ORIGINAL_BEHAVIOR: [port] A zero mixed level still gives a 2D source
        // -5000 millibels on Linux. DirectSound sets it to -10000.
        int db = engine3d::wrap(5000LL * level) / 256 - 5000;
        alGetError();
        alSourcef(src, AL_GAIN, gain(std::min(0, db)));
        slot.pending3D = (sample->pcmFlags & PcmFlag::Control3D) != 0;
        if (slot.pending3D) {
            return true;
        }
        setPan(src, pan ? 156 * pan - 10000 : 0);
        // ORIGINAL_BUG: Reusing a source at normal speed leaves its previous pitch intact.
        if (rate != sample->sampleRate) {
            alSourcef(src, AL_PITCH, static_cast<float>(double(rate) / sample->sampleRate));
        }
        alSourcei(src, AL_LOOPING, frames == -1);
        alGetError();
        alSource3f(src, AL_VELOCITY, 0, 0, 0);
        alSourcef(src, AL_ROLLOFF_FACTOR, 0);
        alSourcei(src, AL_SOURCE_RELATIVE, AL_TRUE);
        alSourcef(src, AL_REFERENCE_DISTANCE, 1);
        alGetError();
        alSourcePlay(src);
        if (alGetError() == AL_NO_ERROR) {
            return true;
        }
        release(n);
        return false;
    }

    // Linux 0x08181be0, 0x08181c10, 0x08182110 | Windows 0x004f7b00
    void stop(int n) override {
        if (auto src = source(n)) {
            alSourceStop(src);
        }
    }

    void release(int n) override {
        if (!valid(n)) {
            return;
        }
        auto& slot = slots_[n];
        if (slot.source) {
            alSourceStop(slot.source);
            alSourcei(slot.source, AL_BUFFER, 0);
            alDeleteSources(1, &slot.source);
        }
        if (slot.buffer) {
            alDeleteBuffers(1, &slot.buffer);
        }
        slot = {};
    }

    // Linux 0x08181f80 | Windows inlined in 0x004b6750
    bool idle(int n) override {
        if (!source(n) || slots_[n].pending3D) {
            return false;
        }
        ALint state{};
        alGetSourcei(source(n), AL_SOURCE_STATE, &state);
        return state != AL_PLAYING;
    }

    // Linux 0x08181ec0 | Windows inlined in 0x004b85c0
    void setMasterVolume(std::int16_t volume) override {
        if (context_) {
            alListenerf(AL_GAIN, gain(static_cast<std::int16_t>(6 * volume - 1536)));
        }
    }

    // Linux 0x08181cc0 (stub) | Windows 0x004f7250
    void setRoom(int, int) override {}

    // Linux 0x08181360 | Windows 0x004f6cc0
    bool configure(int n, const SoundCone& c, int fxVolume) override {
        auto src = source(n);
        if (!src) {
            return false;
        }
        channelVolume(n, static_cast<std::int16_t>(c.volume), fxVolume);
        alSource3f(src, AL_POSITION, 0, 0, 0);
        alSource3f(src, AL_VELOCITY, 0, 0, 0);
        alSourcef(src, AL_CONE_INNER_ANGLE, static_cast<float>(c.innerAngle));
        alSourcef(src, AL_CONE_OUTER_ANGLE, static_cast<float>(c.outerAngle));
        direction(n, c.direction);
        alSourcef(src, AL_MAX_DISTANCE, c.maxDistance > 0 ? float(c.maxDistance) : float(INT32_MAX));
        alSourcef(src, AL_REFERENCE_DISTANCE, c.minDistance > 0 ? float(c.minDistance) : 1);
        alSourcef(src, AL_ROLLOFF_FACTOR, 1.5f);
        alGetError();
        return true;
    }

    // Linux 0x08181710 | Windows 0x004f6e10
    bool position(int n, Vec3 p) override {
        if (!source(n)) {
            return false;
        }
        alSource3f(source(n), AL_POSITION, float(p.x), float(p.y), -float(p.z));
        return true;
    }

    // Linux 0x08181780 | Windows 0x004f6e70
    bool direction(int n, Vec3 d) override {
        if (!source(n)) {
            return false;
        }
        alSource3f(source(n), AL_DIRECTION, d.x / 65536.0f, d.y / 65536.0f, -float(d.z) / 65536.0f);
        return true;
    }

    // Linux 0x08181990 | Windows 0x004f6f60
    bool velocity(int n, Vec3 v) override {
        if (!source(n)) {
            return false;
        }
        alSource3f(source(n), AL_VELOCITY, v.x / 10.0f, v.y / 10.0f, -float(v.z) / 10.0f);
        return true;
    }

    // Linux 0x08181800 | Windows 0x004f6ee0
    bool channelVolume(int n, std::int16_t volume, int fxVolume) override {
        if (!source(n)) {
            return false;
        }
        int level = engine3d::wrap(std::int64_t(volume) * fxVolume) / 256;
        int db = engine3d::wrap(5000LL * level) / 256 - 5000;
        float inside = gain(db);
        alSourcef(source(n), AL_GAIN, inside);
        // ORIGINAL_DEVIATION: Linux submits NaN for the cone gain when both gains are zero.
        // Use zero instead of dividing zero by zero.
        alSourcef(source(n), AL_CONE_OUTER_GAIN, inside ? gain(db - 500) / inside : 0);
        return true;
    }

    // Linux 0x08181a20 | Windows 0x004f6fc0
    bool startLooping(int n) override {
        if (source(n)) {
            slots_[n].pending3D = false;
            if (idle(n)) {
                alSourcei(source(n), AL_LOOPING, AL_TRUE);
                alSourcePlay(source(n));
            }
        }
        return true;
    }

    // Linux 0x08181ab0, 0x08181b30, 0x08181b80 | Windows inlined in 0x00495b90
    bool resetListener() override {
        if (!context_) {
            return false;
        }
        const float orientation[]{0, 0, -65536, 0, 65536, 0};
        alListenerfv(AL_ORIENTATION, orientation);
        alListener3f(AL_POSITION, 0, 0, 0);
        alListener3f(AL_VELOCITY, 0, 0, 0);
        return true;
    }

    // Linux 0x08181aa0 | Windows inlined in 0x0048bbf0
    bool commitListener() override {
        return true;
    }

    // Linux 0x08160830, 0x08160880 | Windows uses the focus/cooperative level of DirectSound
    void suspend() override {
        if (!context_) {
            return;
        }
        alGetListenerf(AL_GAIN, &savedGain_);
        alListenerf(AL_GAIN, 0);
        alcSuspendContext(context_->get());
    }

    void resume() override {
        if (!context_) {
            return;
        }
        alcProcessContext(context_->get());
        alListenerf(AL_GAIN, savedGain_);
    }
};

} // namespace

std::unique_ptr<NativeOutput> NativeOutput::allocate(const WindowsAudioOptions&) {
    return std::make_unique<OpenALOutput>();
}

} // namespace x3fl::audio
#endif

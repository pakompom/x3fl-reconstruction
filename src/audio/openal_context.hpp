#pragma once

#include <AL/al.h>
#include <AL/alc.h>
#include <AL/alext.h>
#include <cmath>
#include <cstdio>
#include <memory>

namespace x3::audio {

inline float millibelsToGain(int millibels) {
    return millibels <= -10000 ? 0.0f : std::pow(10.0f, millibels / 2000.0f);
}

// Int_OpenAL_Init. Linux 0x08160780 | Windows 0x004f72e0 shares DirectSound with movies.
class OpenALContext {
public:
    OpenALContext(const OpenALContext&) = delete;
    OpenALContext& operator=(const OpenALContext&) = delete;

    ~OpenALContext() {
        if (context_) {
            if (alcGetCurrentContext() == context_) {
                alcMakeContextCurrent(nullptr);
            }
            alcDestroyContext(context_);
        }
        if (device_) {
            alcCloseDevice(device_);
        }
    }

    static std::shared_ptr<OpenALContext> open() {
        // ORIGINAL_DEVIATION: Linux aborts here. Let the audio backend disable unavailable sound.
        auto audio = std::shared_ptr<OpenALContext>(new OpenALContext);
        audio->device_ = alcOpenDevice(nullptr);
        if (!audio->device_) {
            std::fputs("OpenAL could not open the default audio device. Continuing without audio.\n", stderr);
            return {};
        }
        audio->context_ = alcCreateContext(audio->device_, nullptr);
        if (!audio->context_ || !alcMakeContextCurrent(audio->context_)) {
            std::fputs("OpenAL could not initialize playback. Continuing without audio.\n", stderr);
            return {};
        }
        if (alcIsExtensionPresent(audio->device_, "ALC_SOFT_pause_device")) {
            audio->pause_ = reinterpret_cast<LPALCDEVICEPAUSESOFT>(
                alcGetProcAddress(audio->device_, "alcDevicePauseSOFT"));
            audio->resume_ = reinterpret_cast<LPALCDEVICERESUMESOFT>(
                alcGetProcAddress(audio->device_, "alcDeviceResumeSOFT"));
        }
        return audio;
    }

    // alcSuspendContext only defers property updates in OpenAL Soft. Pause the
    // device itself so streaming queues and effect cursors stop together.
    void suspend() {
        if (pause_ && resume_) {
            pause_(device_);
        } else {
            alGetListenerf(AL_GAIN, &savedGain_);
            alListenerf(AL_GAIN, 0);
        }
    }

    void resume() {
        if (pause_ && resume_) {
            resume_(device_);
        } else {
            alListenerf(AL_GAIN, savedGain_);
        }
    }

private:
    OpenALContext() = default;

    LPALCDEVICEPAUSESOFT pause_{};
    LPALCDEVICERESUMESOFT resume_{};
    ALfloat savedGain_{1};
    ALCdevice* device_{};
    ALCcontext* context_{};
};

} // namespace x3::audio

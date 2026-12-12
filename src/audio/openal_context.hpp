#pragma once

#if __has_include(<AL/al.h>)
#include <AL/al.h>
#include <AL/alc.h>
#elif __has_include(<al.h>)
#include <al.h>
#include <alc.h>
#else
#include <OpenAL/al.h>
#include <OpenAL/alc.h>
#endif

#include <cmath>
#include <cstdio>
#include <memory>

namespace x3fl::audio {

inline float millibelsToGain(int millibels) {
    return millibels <= -10000 ? 0.0f : std::pow(10.0f, millibels / 2000.0f);
}

// Int_OpenAL_Init. Linux 0x08160780 | Windows audio and movies share IDirectSound8.
class OpenALContext {
public:
    static std::shared_ptr<OpenALContext> acquire() {
        static auto context = open();
        return context;
    }

    ALCcontext* get() const {
        return context_;
    }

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

private:
    OpenALContext() = default;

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
        alGetError();
        return audio;
    }

    ALCdevice* device_{};
    ALCcontext* context_{};
};

} // namespace x3fl::audio

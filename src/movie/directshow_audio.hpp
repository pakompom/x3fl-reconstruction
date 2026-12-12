#pragma once

#ifdef _WIN32
#include "audio/openal_context.hpp"
#include "native_movie.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dshow.h>
#include <amstream.h>
#include <array>
#include <austream.h>

namespace x3::movie {

template <class T> void releaseMediaInterface(T*& value) {
    if (value) {
        value->Release();
        value = nullptr;
    }
}

class MovieAllocationRetry {
public:
    explicit MovieAllocationRetry(std::function<void()> pressure) : pressure_(std::move(pressure)) {}

    template <class F> HRESULT operator()(F operation) {
        HRESULT hr{};
        for (int i = 0; i < 2; ++i) {
            hr = operation();
            if (SUCCEEDED(hr)) {
                break;
            }
            if (hr == E_OUTOFMEMORY && pressure_ && !inHandler_) {
                inHandler_ = true;
                pressure_();
                inHandler_ = false;
            }
        }
        return hr;
    }

private:
    std::function<void()> pressure_;
    bool inHandler_{};
};

// DirectShow decodes into one asynchronous sample. OpenAL owns the queued PCM copies.
class DirectShowAudio {
public:
    enum class OpenResult { Ready, AudioUnavailable, StreamFailure };

    explicit DirectShowAudio(MovieAllocationRetry& retry) : retry_(retry) {}

    ~DirectShowAudio() {
        clear();
    }

    OpenResult open(IAudioMediaStream& stream, bool audioOnly);
    void clear();
    bool stop();
    bool volume(int millibels);
    UpdateResult pump(int startMs, int endMs);

private:
    MovieAllocationRetry& retry_;
    IAudioData* data_{};
    IAudioStreamSample* sample_{};
    system::NativeVector<BYTE, 0> decoded_;
    ALuint source_{};
    std::array<ALuint, 3> buffers_{};
    std::size_t next_{};
    ALenum format_{};
    ALsizei rate_{};
    int frameBytes_{};
    bool pending_{};
    bool ended_{};

    bool queueSample(int startMs, int endMs);
};

} // namespace x3::movie
#endif

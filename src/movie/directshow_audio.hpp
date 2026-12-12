#pragma once

#ifdef _WIN32
#include "native_movie.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dshow.h>
#include <amstream.h>
#include <austream.h>
#include <dsound.h>

namespace x3fl::movie {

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

// Two seconds of decoded AMStream samples feed a five-second software DirectSound ring.
class DirectShowAudio {
public:
    enum class OpenResult { Ready, AudioUnavailable, StreamFailure };

    explicit DirectShowAudio(MovieAllocationRetry& retry) : retry_(retry) {}

    ~DirectShowAudio() {
        clear();
    }

    OpenResult open(IAudioMediaStream& stream, IDirectSound8& output);
    void clear();
    bool stop();
    bool stopForSeek();

    void start() {
        outputState_ = OutputState::Idle;
        sampleState_ = SampleState::Request;
    }

    void busyVideoSample() {
        outputState_ = OutputState::Playing;
    }

    bool volume(LONG level) {
        return buffer_ && SUCCEEDED(buffer_->SetVolume(level));
    }

    UpdateResult pump(IMediaControl&, IMediaPosition&, int startMs, int endMs);

private:
    enum class OutputState { Idle, Playing, Draining } outputState_{OutputState::Idle};
    enum class SampleState { Request, Pending, Ready, Ended } sampleState_{SampleState::Request};
    MovieAllocationRetry& retry_;
    IAudioData* data_{};
    IAudioStreamSample* sample_{};
    IDirectSoundBuffer* buffer_{};
    system::NativeVector<BYTE, 0> decoded_;
    DWORD capacity_{};
    DWORD writeAt_{};
    DWORD remaining_{};
    int bytesPerSample_{};

    DWORD distance(DWORD from, DWORD to) const {
        return (capacity_ + to - from) % capacity_;
    }

    bool write(DWORD offset, DWORD count, const BYTE* source);
};

} // namespace x3fl::movie
#endif

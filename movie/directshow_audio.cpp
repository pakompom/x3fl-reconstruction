#include "directshow_audio.hpp"

#ifdef _WIN32
#include <algorithm>
#include <cstring>

namespace x3fl::movie {

// S_OpenMovie buffered audio setup. Linux 0x08182830 | Windows 0x004fdf90
DirectShowAudio::OpenResult DirectShowAudio::open(IAudioMediaStream& stream, IDirectSound8& output) {
    WAVEFORMATEX fmt{};
    if (FAILED(stream.GetFormat(&fmt)) || !fmt.nAvgBytesPerSec || !fmt.wBitsPerSample) {
        return OpenResult::AudioUnavailable;
    }
    bytesPerSample_ = fmt.wBitsPerSample / 8;
    auto chunk = std::uint32_t(2000u * fmt.nAvgBytesPerSec) / 1000;
    capacity_ = std::uint32_t(5000u * fmt.nAvgBytesPerSec) / 1000;
    if (!bytesPerSample_ || !capacity_ || !chunk) {
        return OpenResult::AudioUnavailable;
    }
    try {
        decoded_.resize(chunk);
    } catch (const std::bad_alloc&) {
        return OpenResult::AudioUnavailable;
    }
    if (FAILED(CoCreateInstance(CLSID_AMAudioData, nullptr, CLSCTX_INPROC_SERVER, IID_IAudioData,
                                reinterpret_cast<void**>(&data_))) ||
        FAILED(data_->SetBuffer(chunk, decoded_.data(), 0)) || FAILED(data_->SetFormat(&fmt))) {
        return OpenResult::AudioUnavailable;
    }
    // ORIGINAL_BEHAVIOR: A failure at CreateSample closes even a playable video, while a
    // subsequent DirectSound buffer allocation failure allows the same movie to play silently.
    if (FAILED(stream.CreateSample(data_, 0, &sample_))) {
        return OpenResult::StreamFailure;
    }
    DSBUFFERDESC desc{sizeof(desc)};
    desc.dwFlags = DSBCAPS_LOCSOFTWARE | DSBCAPS_CTRLVOLUME | DSBCAPS_GETCURRENTPOSITION2;
    desc.dwBufferBytes = capacity_;
    desc.lpwfxFormat = &fmt;
    return SUCCEEDED(output.CreateSoundBuffer(&desc, &buffer_, nullptr)) ? OpenResult::Ready
                                                                         : OpenResult::AudioUnavailable;
}

// Linux 0x08184ab0 | Windows 0x004fffe0
void DirectShowAudio::clear() {
    if (buffer_) {
        buffer_->Stop();
    }
    releaseMediaInterface(buffer_);
    releaseMediaInterface(sample_);
    releaseMediaInterface(data_);
    decltype(decoded_){}.swap(decoded_);
}

bool DirectShowAudio::stopForSeek() {
    if (outputState_ != OutputState::Idle && buffer_ && FAILED(buffer_->Stop())) {
        return false;
    }
    outputState_ = OutputState::Idle;
    return true;
}

bool DirectShowAudio::stop() {
    if (buffer_ && FAILED(buffer_->Stop())) {
        return false;
    }
    start();
    return true;
}

bool DirectShowAudio::write(DWORD at, DWORD count, const BYTE* source) {
    void* first{};
    void* second{};
    DWORD n{};
    DWORD m{};
    auto lock = [&] { return buffer_->Lock(at, count, &first, &n, &second, &m, 0); };
    auto result = retry_(lock);
    if (result == DSERR_BUFFERLOST && source) {
        buffer_->Restore();
        result = retry_(lock);
    }
    if (FAILED(result)) {
        return false;
    }
    if (source) {
        std::memcpy(first, source, n);
        if (second) {
            std::memcpy(second, source + n, m);
        }
    } else {
        std::memset(first, 0, n);
        if (second) {
            std::memset(second, 0, m);
        }
    }
    return SUCCEEDED(buffer_->Unlock(first, n, second, m));
}

// Linux 0x08183740 (OpenAL queue) | Windows 0x004fed40
UpdateResult DirectShowAudio::pump(IMediaControl& control, IMediaPosition& clock, int startMs, int endMs) {
    if (!buffer_ || !sample_) {
        return UpdateResult::Failed;
    }
    if (outputState_ == OutputState::Idle && sampleState_ == SampleState::Request) {
        buffer_->Stop();
        remaining_ = 0;
        writeAt_ = 0;
        buffer_->SetCurrentPosition(0);
    }
    DWORD play{};
    DWORD safeWrite{};
    if (FAILED(buffer_->GetCurrentPosition(&play, &safeWrite))) {
        return UpdateResult::Failed;
    }
    if (sampleState_ == SampleState::Pending && sample_->CompletionStatus(0, 0) == S_OK) {
        sampleState_ = SampleState::Ready;
    }
    auto finish = [&] {
        sampleState_ = SampleState::Ended;
        control.Pause();
        remaining_ = distance(play, writeAt_);
        outputState_ = OutputState::Draining;
    };
    if (sampleState_ == SampleState::Ready) {
        DWORD bytes{};
        if (FAILED(data_->GetInfo(nullptr, nullptr, &bytes)) || bytes > decoded_.size()) {
            return UpdateResult::Failed;
        }
        if (outputState_ == OutputState::Idle || distance(writeAt_, play) > bytes) {
            STREAM_TIME t0{};
            STREAM_TIME t1{};
            STREAM_TIME now{};
            sample_->GetSampleTimes(&t0, &t1, &now);
            int first = static_cast<int>(t0 / 10000);
            int last = static_cast<int>(t1 / 10000);
            auto offset = [&](int time) {
                std::int64_t result =
                    first == last ? 0 : (std::int64_t(time) - first) * bytes / (std::int64_t(last) - first);
                // ORIGINAL_BUG: Align to a scalar PCM sample, even on a stereo stream.
                return result - result % bytesPerSample_;
            };
            auto from = first < startMs ? offset(startMs) : 0;
            auto to = endMs > 0 && last > endMs ? offset(endMs) : bytes;
            if (to <= from) {
                sampleState_ = SampleState::Request;
            } else if (0 <= from && to <= bytes &&
                       write(writeAt_, static_cast<DWORD>(to - from), decoded_.data() + from)) {
                sampleState_ = SampleState::Request;
                writeAt_ = (writeAt_ + static_cast<DWORD>(to - from)) % capacity_;
                if (outputState_ == OutputState::Idle) {
                    if (FAILED(buffer_->Play(0, 0, DSBPLAY_LOOPING))) {
                        return UpdateResult::Failed;
                    }
                    outputState_ = OutputState::Playing;
                }
            }
            if (endMs > 0 && last >= endMs) {
                finish();
            }
        }
    }
    if (sampleState_ == SampleState::Request) {
        double current{};
        clock.get_CurrentPosition(&current);
        auto r = retry_([&] { return sample_->Update(SSUPDATE_ASYNC, nullptr, nullptr, 0); });
        if (r == MS_S_ENDOFSTREAM) {
            DWORD bytes{};
            if (FAILED(data_->GetInfo(nullptr, nullptr, &bytes))) {
                return UpdateResult::Failed;
            }
            if (bytes) {
                sampleState_ = SampleState::Ready;
            } else {
                finish();
            }
        } else {
            // ORIGINAL_BUG: Any nonzero result other than end-of-stream is treated as pending, including errors.
            sampleState_ = r == S_OK ? SampleState::Ready : SampleState::Pending;
        }
    }
    if (outputState_ != OutputState::Draining) {
        return UpdateResult::Running;
    }
    auto left = distance(play, writeAt_);
    if (left && left <= remaining_) {
        remaining_ = left;
        auto silence = distance(writeAt_, play);
        if (silence < distance(safeWrite, play)) {
            write(writeAt_, silence, nullptr);
        }
        return UpdateResult::Running;
    }
    buffer_->Stop();
    outputState_ = OutputState::Idle;
    writeAt_ = 0;
    return UpdateResult::Finished;
}
} // namespace x3fl::movie
#endif

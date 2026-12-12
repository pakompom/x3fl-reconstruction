#include "directshow_audio.hpp"

#ifdef _WIN32
#include <algorithm>

namespace x3::movie {

// S_OpenMovie buffered audio setup. Linux 0x08182830 | Windows 0x004fdf90
DirectShowAudio::OpenResult DirectShowAudio::open(IAudioMediaStream& stream, bool audioOnly) {
    WAVEFORMATEX fmt{};
    if (FAILED(stream.GetFormat(&fmt)) || fmt.wFormatTag != WAVE_FORMAT_PCM || fmt.wBitsPerSample != 16 ||
        (fmt.nChannels != 1 && fmt.nChannels != 2) || fmt.nBlockAlign != 2 * fmt.nChannels ||
        !fmt.nSamplesPerSec || fmt.nSamplesPerSec > INT_MAX / (2 * fmt.nBlockAlign)) {
        return OpenResult::AudioUnavailable;
    }
    rate_ = static_cast<ALsizei>(fmt.nSamplesPerSec);
    frameBytes_ = fmt.nBlockAlign;
    format_ = fmt.nChannels == 1 ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16;
    // Keep the original two-second audio reads. A video shares its decoder graph with
    // audio, so request smaller chunks to avoid waiting for two seconds of video frames.
    const DWORD chunk = (audioOnly ? 2 * rate_ : std::max(1, rate_ / 10)) * frameBytes_;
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
    if (FAILED(stream.CreateSample(data_, 0, &sample_))) {
        return OpenResult::StreamFailure;
    }
    alGetError();
    alGenSources(1, &source_);
    if (!source_) {
        return OpenResult::AudioUnavailable;
    }
    alSourcei(source_, AL_SOURCE_RELATIVE, AL_TRUE);
    alSourcef(source_, AL_ROLLOFF_FACTOR, 0);
    alGenBuffers(static_cast<ALsizei>(buffers_.size()), buffers_.data());
    return alGetError() == AL_NO_ERROR ? OpenResult::Ready : OpenResult::AudioUnavailable;
}

// Linux 0x08184ab0 | Windows 0x004fffe0
void DirectShowAudio::clear() {
    stop();
    if (source_) {
        alDeleteSources(1, &source_);
        source_ = 0;
    }
    if (buffers_[0]) {
        alDeleteBuffers(static_cast<ALsizei>(buffers_.size()), buffers_.data());
        buffers_ = {};
    }
    releaseMediaInterface(sample_);
    releaseMediaInterface(data_);
    decltype(decoded_){}.swap(decoded_);
}

bool DirectShowAudio::stop() {
    if (pending_) {
        sample_->CompletionStatus(COMPSTAT_ABORT | COMPSTAT_WAIT, INFINITE);
        pending_ = false;
    }
    ended_ = false;
    next_ = 0;
    if (!source_) {
        return true;
    }
    alGetError();
    alSourceStop(source_);
    alSourcei(source_, AL_BUFFER, 0);
    return alGetError() == AL_NO_ERROR;
}

bool DirectShowAudio::volume(int millibels) {
    if (!source_) {
        return false;
    }
    alGetError();
    alSourcef(source_, AL_GAIN, audio::millibelsToGain(millibels));
    return alGetError() == AL_NO_ERROR;
}

bool DirectShowAudio::queueSample(int startMs, int endMs) {
    DWORD bytes{};
    if (FAILED(data_->GetInfo(nullptr, nullptr, &bytes)) || bytes > decoded_.size()) {
        return false;
    }
    if (!bytes) {
        return true;
    }
    STREAM_TIME t0{};
    STREAM_TIME t1{};
    if (FAILED(sample_->GetSampleTimes(&t0, &t1, nullptr))) {
        return false;
    }
    const auto first = t0 / 10000;
    const auto last = t1 / 10000;
    // ORIGINAL_DEVIATION: Trim speech preroll and the final sample to whole PCM frames.
    // The Windows ring writer can split a stereo frame between channels.
    auto offset = [&](int time) -> DWORD {
        if (time <= first) {
            return 0;
        }
        if (time >= last) {
            return bytes;
        }
        return static_cast<DWORD>((time - first) * (bytes / frameBytes_) / (last - first)) * frameBytes_;
    };
    const auto from = offset(startMs);
    const auto to = endMs > 0 ? offset(endMs) : bytes;
    if (endMs > 0 && last >= endMs) {
        ended_ = true;
    }
    if (to > from) {
        auto buffer = buffers_[next_];
        alBufferData(buffer, format_, decoded_.data() + from, static_cast<ALsizei>(to - from), rate_);
        alSourceQueueBuffers(source_, 1, &buffer);
        next_ = (next_ + 1) % buffers_.size();
        ALint state{};
        alGetSourcei(source_, AL_SOURCE_STATE, &state);
        if (state != AL_PLAYING) {
            // The previous buffers may have finished while AMStream was decoding.
            // Restart with only the new buffer, or OpenAL will replay the entire queue.
            ALint count{};
            alGetSourcei(source_, AL_BUFFERS_QUEUED, &count);
            while (count-- > 1) {
                ALuint old{};
                alSourceUnqueueBuffers(source_, 1, &old);
            }
            alSourcePlay(source_);
        }
    }
    return alGetError() == AL_NO_ERROR;
}

// Linux 0x08183740 (OpenAL queue) | Windows 0x004fed40
UpdateResult DirectShowAudio::pump(int startMs, int endMs) {
    alGetError();
    ALint played{};
    alGetSourcei(source_, AL_BUFFERS_PROCESSED, &played);
    while (played-- > 0) {
        ALuint buffer{};
        alSourceUnqueueBuffers(source_, 1, &buffer);
    }
    ALint queued{};
    alGetSourcei(source_, AL_BUFFERS_QUEUED, &queued);
    if (!ended_ && queued < static_cast<ALint>(buffers_.size())) {
        HRESULT status{};
        if (pending_) {
            status = sample_->CompletionStatus(0, 0);
        } else {
            // End-of-stream can return a final short read. Clear the last byte count
            // so that a zero-length end marker never repeats the preceding sample.
            if (FAILED(data_->SetActual(0))) {
                return UpdateResult::Failed;
            }
            status = retry_([&] { return sample_->Update(SSUPDATE_ASYNC, nullptr, nullptr, 0); });
        }
        pending_ = status == MS_S_PENDING;
        if (status == S_OK || status == MS_S_ENDOFSTREAM) {
            ended_ = status == MS_S_ENDOFSTREAM;
            if (!queueSample(startMs, endMs)) {
                return UpdateResult::Failed;
            }
            alGetSourcei(source_, AL_BUFFERS_QUEUED, &queued);
        } else if (!pending_ && status != MS_S_NOUPDATE && status != E_ABORT) {
            return UpdateResult::Failed;
        }
    }
    if (alGetError() != AL_NO_ERROR) {
        return UpdateResult::Failed;
    }
    return ended_ && !queued ? UpdateResult::Finished : UpdateResult::Running;
}
} // namespace x3::movie
#endif

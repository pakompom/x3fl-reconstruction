#include "../audio/sound_flags.hpp"
#include "native_movie.hpp"

#ifndef _WIN32
#ifdef X3FL_HAVE_MOVIE_CODECS
#include "../audio/openal_context.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include <vorbis/vorbisfile.h>
}

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <thread>

namespace x3fl::movie {
namespace {
constexpr int kAudioBlockBytes = 131072;
using Clock = std::chrono::system_clock;

// The original owns a separate demuxer for each selected track in S_OpenMovie.
class Track {
public:
    AVFormatContext* input{};
    AVCodecContext* codec{};
    AVFrame* frame{};
    AVPacket* packet{};
    int index{-1};
    std::int64_t lastDts{AV_NOPTS_VALUE};

    ~Track() {
        av_packet_free(&packet);
        av_frame_free(&frame);
        avcodec_free_context(&codec);
        avformat_close_input(&input);
    }

    int first(AVMediaType type) const {
        for (unsigned i = 0; i < input->nb_streams; ++i) {
            if (input->streams[i]->codecpar->codec_type == type) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    bool open(const std::string& path, AVMediaType type) {
        if (avformat_open_input(&input, path.c_str(), nullptr, nullptr) < 0 ||
            avformat_find_stream_info(input, nullptr) < 0) {
            return false;
        }
        index = first(type);
        if (index < 0) {
            return false;
        }
        const auto* params = input->streams[index]->codecpar;
        const auto* decoder = avcodec_find_decoder(params->codec_id);
        if (!decoder) {
            return false;
        }
        codec = avcodec_alloc_context3(decoder);
        if (!codec || avcodec_parameters_to_context(codec, params) < 0) {
            return false;
        }
        codec->pkt_timebase = input->streams[index]->time_base;
        if (avcodec_open2(codec, decoder, nullptr) < 0) {
            return false;
        }
        packet = av_packet_alloc();
        frame = av_frame_alloc();
        return packet && frame;
    }

    bool next(bool flushAtEnd = false) {
        while (avcodec_receive_frame(codec, frame) < 0) {
            do {
                av_packet_unref(packet);
                // The shipped video player stops at demux EOF without flushing delayed B frames.
                const int result = av_read_frame(input, packet);
                if (result < 0) {
                    return flushAtEnd && result == AVERROR_EOF && avcodec_send_packet(codec, nullptr) >= 0 &&
                           avcodec_receive_frame(codec, frame) >= 0;
                }
            } while (packet->stream_index != index);
            lastDts = packet->dts;
            if (avcodec_send_packet(codec, packet) < 0) {
                continue;
            }
        }
        return true;
    }
};

class LinuxMovie final : public MovieStream {
    NativeMovieOptions options_;
    std::shared_ptr<audio::OpenALContext> context_;
    std::uint32_t flags_;
    Track video_;
    Track audio_;
    OggVorbis_File vorbis_{};
    bool ownsVorbis_{};
    SwrContext* converter_{};
    SwsContext* scaler_{};
    std::vector<std::uint8_t> pcm_;
    std::vector<std::uint8_t> rgb_;
    std::size_t pcmOffset_{};
    std::atomic<bool> stopPreload_{};
    std::thread preload_;
    ALuint source_{};
    ALenum audioFormat_{};
    int sampleRate_{};
    std::int64_t audioSample_{}; // First unqueued sample in the FFmpeg audio-only fallback.
    bool trimToAudioStart_{};
    int startMs_{};
    int endMs_{-1};
    int lastAudioMs_{};
    int videoMs_{};
    std::int64_t frames_{};
    double frameSeconds_{};
    Clock::time_point started_;
    bool videoPlaying_{};
    bool skipToSeek_{};
    std::deque<double> timestamps_;

    bool makeSource(int channels, int rate) {
        if (!context_ || channels <= 0 || rate <= 0) {
            return false;
        }
        sampleRate_ = rate;
        audioFormat_ = channels == 1 ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16;
        alGetError();
        alGenSources(1, &source_);
        if (alGetError() != AL_NO_ERROR || !source_) {
            return false;
        }
        alSource3f(source_, AL_POSITION, 0, 0, 0);
        alSource3f(source_, AL_VELOCITY, 0, 0, 0);
        alSource3f(source_, AL_DIRECTION, 0, 0, 0);
        alSourcef(source_, AL_ROLLOFF_FACTOR, 0);
        alSourcei(source_, AL_SOURCE_RELATIVE, AL_TRUE);
        return alGetError() == AL_NO_ERROR;
    }

    // Linux 0x08182240, 0x08182300 | Windows builds its seek graph in DirectShow.
    void preloadIndex() {
        auto duration = video_.input->duration;
        for (std::int64_t us = 10 * AV_TIME_BASE; !stopPreload_.load(); us += 10 * AV_TIME_BASE) {
            av_seek_frame(video_.input, -1, std::min(us, duration), 0);
            if (us >= duration) {
                break;
            }
        }
    }

    void waitPreload() {
        if (preload_.joinable()) {
            preload_.join();
        }
    }

    // Linux 0x08182340 | Windows uses IAudioStreamSample.
    double fillVorbisAudio(ALuint buffer) {
        const int start = engine3d::truncateToWord(ov_time_tell(&vorbis_) * 1000.);
        lastAudioMs_ = start;
        if (start < 0 || (endMs_ >= 0 && start >= endMs_)) {
            return -1;
        }
        pcm_.resize(kAudioBlockBytes);
        int size = 0;
        int section = 0;
        while (size < kAudioBlockBytes) {
            long count = ov_read(&vorbis_, reinterpret_cast<char*>(pcm_.data()) + size,
                                 kAudioBlockBytes - size, 0, 2, 1, &section);
            if (count < 0) {
                return -1;
            }
            if (!count) {
                break;
            }
            size += static_cast<int>(count);
        }
        const int end = engine3d::truncateToWord(ov_time_tell(&vorbis_) * 1000.);
        if (!size || end < start) {
            return -1;
        }
        lastAudioMs_ = end;
        if (endMs_ >= 0 && end > endMs_) {
            // ORIGINAL_BEHAVIOR: Trim by whole milliseconds, then round the byte count
            // up to 32. A short final block may have fewer decoded bytes available.
            const int trimmed = int(size * (double(endMs_ - start) / (end - start)));
            if (!trimmed) {
                return -1;
            }
            size = std::min(size, (trimmed + 31) & ~31);
            lastAudioMs_ = endMs_ + 1;
        }
        alBufferData(buffer, audioFormat_, pcm_.data(), size, sampleRate_);
        return alGetError() == AL_NO_ERROR ? start / 1000. : -1;
    }

    bool appendDecodedAudio() {
        if (!audio_.next(flags_ & MovieFlag::AudioOnly)) {
            return false;
        }
        auto* frame = audio_.frame;
        if (frame->ch_layout.nb_channels <= 0 || frame->nb_samples <= 0 || frame->sample_rate <= 0) {
            return false;
        }
        // OpenAL accepts interleaved mono or stereo S16 regardless of the source codec.
        if (!converter_) {
            AVChannelLayout output = AV_CHANNEL_LAYOUT_STEREO;
            if (audioFormat_ == AL_FORMAT_MONO16) {
                output = AV_CHANNEL_LAYOUT_MONO;
            }
            if (swr_alloc_set_opts2(&converter_, &output, AV_SAMPLE_FMT_S16, sampleRate_, &frame->ch_layout,
                                    static_cast<AVSampleFormat>(frame->format), frame->sample_rate, 0,
                                    nullptr) < 0 ||
                swr_init(converter_) < 0) {
                return false;
            }
        }
        int capacity = swr_get_out_samples(converter_, frame->nb_samples);
        if (capacity < 0) {
            return false;
        }
        auto previous = pcm_.size();
        const int frameBytes = audioFormat_ == AL_FORMAT_MONO16 ? 2 : 4;
        pcm_.resize(previous + std::size_t(capacity) * frameBytes);
        auto* out = pcm_.data() + previous;
        int count = swr_convert(converter_, &out, capacity,
                                const_cast<const std::uint8_t**>(frame->extended_data), frame->nb_samples);
        if (count < 0) {
            pcm_.resize(previous);
            return false;
        }
        if (trimToAudioStart_) {
            const auto* stream = audio_.input->streams[audio_.index];
            if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                const auto origin = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
                const auto first =
                    av_rescale_q(frame->best_effort_timestamp - origin, stream->time_base, {1, sampleRate_});
                const auto skip = std::clamp<std::int64_t>(audioSample_ - first, 0, count);
                count -= int(skip);
                if (skip && count) {
                    std::memmove(out, out + skip * frameBytes, std::size_t(count) * frameBytes);
                }
            }
            trimToAudioStart_ = count == 0;
        }
        pcm_.resize(previous + std::size_t(count) * frameBytes);
        return true;
    }

    // Linux 0x08182590 | Windows uses IAudioStreamSample.
    double fillAudio(ALuint buffer) {
        if (ownsVorbis_) {
            return fillVorbisAudio(buffer);
        }
        const bool audioOnly = flags_ & MovieFlag::AudioOnly;
        const int frameBytes = audioFormat_ == AL_FORMAT_MONO16 ? 2 : 4;
        std::size_t blockBytes = kAudioBlockBytes;
        if (audioOnly && endMs_ >= 0) {
            const auto remaining = av_rescale(endMs_, sampleRate_, 1000) - audioSample_;
            if (remaining <= 0) {
                return -1;
            }
            blockBytes =
                std::size_t(std::min<std::int64_t>(kAudioBlockBytes / frameBytes, remaining)) * frameBytes;
        }
        if (pcmOffset_) {
            pcm_.erase(pcm_.begin(), pcm_.begin() + pcmOffset_);
            pcmOffset_ = 0;
        }
        while (pcm_.size() < blockBytes && appendDecodedAudio()) {
        }
        if (pcm_.empty()) {
            return -1;
        }
        auto size = std::min(pcm_.size(), blockBytes);
        alBufferData(buffer, audioFormat_, pcm_.data(), static_cast<ALsizei>(size), sampleRate_);
        pcmOffset_ = size;
        if (audioOnly) {
            const double stamp = double(audioSample_) / sampleRate_;
            audioSample_ += size / frameBytes;
            lastAudioMs_ = static_cast<int>(av_rescale(audioSample_, 1000, sampleRate_));
            return alGetError() == AL_NO_ERROR ? stamp : -1;
        }
        // ORIGINAL_BEHAVIOR: The video's independent audio decoder queues a constant timestamp.
        return alGetError() == AL_NO_ERROR ? 1.0 : -1;
    }

    bool queueOne() {
        alGetError();
        ALuint buffer{};
        alGenBuffers(1, &buffer);
        if (alGetError() != AL_NO_ERROR) {
            return false;
        }
        double stamp = fillAudio(buffer);
        if (stamp < 0) {
            alDeleteBuffers(1, &buffer);
            return false;
        }
        alSourceQueueBuffers(source_, 1, &buffer);
        if (alGetError() != AL_NO_ERROR) {
            alDeleteBuffers(1, &buffer);
            return false;
        }
        timestamps_.push_back(stamp);
        return true;
    }

    // Linux 0x08184f50, 0x08184fa0, 0x08183740 | Windows uses DirectSound buffer cursors.
    void discardPlayed() {
        ALint count{};
        alGetSourcei(source_, AL_BUFFERS_PROCESSED, &count);
        while (count-- > 0) {
            ALuint buffer{};
            alSourceUnqueueBuffers(source_, 1, &buffer);
            if (!timestamps_.empty()) {
                timestamps_.pop_front();
            }
            alDeleteBuffers(1, &buffer);
        }
    }

    void drainSource() {
        alSourceStop(source_);
        discardPlayed();
        alSourcei(source_, AL_BUFFER, 0);
        timestamps_.clear();
    }

    bool fillQueue() {
        if (!source_ || (options_.soundFlags && (options_.soundFlags() & (audio::DeviceFlag::NoEffects |
                                                                          audio::DeviceFlag::NoMusic)))) {
            return false;
        }
        discardPlayed();
        if (endMs_ != -1 && pollTime() >= endMs_) {
            return false;
        }
        ALint queued{};
        alGetSourcei(source_, AL_BUFFERS_QUEUED, &queued);
        while (queued < 2 && queueOne()) {
            ++queued;
        }
        if (!queued) {
            return false;
        }
        ALint state{};
        alGetSourcei(source_, AL_SOURCE_STATE, &state);
        if (state == AL_STOPPED || state == AL_INITIAL) {
            alSourcePlay(source_);
        }
        return true;
    }

    // Linux 0x081839d0 | Windows 0x004ffaf0 (DirectDraw media-stream sample).
    void runVideo(VideoSurface& target) {
        double elapsed = std::chrono::duration<double>(Clock::now() - started_).count();
        videoMs_ = engine3d::add(startMs_, engine3d::truncateToWord(elapsed * 1000));
        if (endMs_ > 0 && videoMs_ >= endMs_) {
            if (source_) {
                alSourceStop(source_);
            }
            return;
        }
        if (source_) {
            fillQueue();
        }
        auto& v = video_;
        auto threshold = av_rescale_q(std::int64_t(startMs_) * 1000, AV_TIME_BASE_Q,
                                      v.input->streams[av_find_default_stream_index(v.input)]->time_base);
        bool decoded = false;
        while (skipToSeek_ || elapsed > frames_ * frameSeconds_) {
            if (!v.next()) {
                videoPlaying_ = false;
                break;
            }
            decoded = true;
            if (skipToSeek_ && v.lastDts < threshold) {
                continue;
            }
            skipToSeek_ = false;
            ++frames_;
        }
        if (!decoded || !v.frame->data[0]) {
            return;
        }
        auto* frame = v.frame;
        bool bgr = target.format == PixelFormat::Bgr24 || target.format == PixelFormat::Bgra32;
        scaler_ = sws_getCachedContext(
            scaler_, frame->width, frame->height, static_cast<AVPixelFormat>(frame->format), frame->width,
            frame->height, bgr ? AV_PIX_FMT_BGR24 : AV_PIX_FMT_RGB24, SWS_BICUBIC, nullptr, nullptr, nullptr);
        int size = av_image_get_buffer_size(AV_PIX_FMT_RGB24, frame->width, frame->height, 1);
        if (!scaler_ || size < 0) {
            return;
        }
        rgb_.resize(std::size_t(size) + AV_INPUT_BUFFER_PADDING_SIZE);
        std::uint8_t* planes[4]{rgb_.data()};
        int strides[4]{3 * frame->width};
        if (sws_scale(scaler_, frame->data, frame->linesize, 0, frame->height, planes, strides) > 0) {
            copyLinuxMovieFrame(std::span(rgb_).first(size), frame->width, frame->height, target);
        }
    }

public:
    LinuxMovie(std::uint32_t flags, NativeMovieOptions options, std::shared_ptr<audio::OpenALContext> context)
        : options_(std::move(options)), context_(std::move(context)), flags_(flags) {
        system::accountRepresentedAllocation(0, 0x1150);
    }

    // S_OpenMovie. Linux 0x08182830 | Windows 0x004fdf90
    bool open(const MediaFile& file) {
        auto path = file.path.string();
        if (flags_ & MovieFlag::AudioOnly) {
            flags_ |= MovieFlag::BufferedAudio;
            if (flags_ & MovieFlag::NoAudio) {
                return true;
            }
            // ORIGINAL_DEVIATION: [port] Linux requires Vorbis for audio-only streams
            // even under .mp3 names. The FFmpeg fallback accepts Windows depot audio.
            if (ov_fopen(path.c_str(), &vorbis_) == 0) {
                ownsVorbis_ = true;
                const auto* info = ov_info(&vorbis_, -1);
                return info && makeSource(info->channels, static_cast<int>(info->rate));
            }
            return audio_.open(path, AVMEDIA_TYPE_AUDIO) &&
                   makeSource(audio_.codec->ch_layout.nb_channels, audio_.codec->sample_rate);
        }
        if (!video_.open(path, AVMEDIA_TYPE_VIDEO)) {
            return false;
        }
        // ORIGINAL_BUG: A video with an audio track opens the second demuxer even when
        // the movie was explicitly loaded with noAudio.
        if (context_ && video_.first(AVMEDIA_TYPE_AUDIO) >= 0 &&
            (!audio_.open(path, AVMEDIA_TYPE_AUDIO) ||
             !makeSource(audio_.codec->ch_layout.nb_channels, audio_.codec->sample_rate))) {
            return false;
        }
        auto rate = av_guess_frame_rate(video_.input, video_.input->streams[video_.index], nullptr);
        frameSeconds_ = rate.num > 0 && rate.den > 0 ? double(rate.den) / rate.num : 0;
        try {
            preload_ = std::thread([this] { preloadIndex(); });
        } catch (const std::system_error&) {
            preloadIndex();
        }
        return true;
    }

    // Linux 0x08184ab0, 0x08184bf0, 0x08184cf0 | Windows 0x005002e0
    ~LinuxMovie() override {
        stopPreload_.store(true);
        waitPreload();
        if (source_) {
            drainSource();
            alDeleteSources(1, &source_);
        }
        if (ownsVorbis_) {
            ov_clear(&vorbis_);
        }
        swr_free(&converter_);
        sws_freeContext(scaler_);
        system::accountRepresentedRelease(0, 0x1150);
    }

    std::uint32_t flags() const override {
        return flags_;
    }

    // Linux 0x08183380, 0x081834a0 | Windows 0x004feb60 (end-time setter inlined).
    bool seek(int time, bool) override {
        startMs_ = time;
        endMs_ = -1;
        if (flags_ & MovieFlag::AudioOnly) {
            if (!source_) {
                return true;
            }
            if (ownsVorbis_) {
                // ORIGINAL_BEHAVIOR: Only an explicit stop drains queued lines and timestamps.
                // ORIGINAL_DEVIATION: Reject failed seeks instead of playing unrelated speech
                // from the decoder's previous position.
                return ov_time_seek(&vorbis_, time / 1000.) == 0;
            }
            drainSource();
            lastAudioMs_ = std::max(time, 0);
            audioSample_ = av_rescale(lastAudioMs_, sampleRate_, 1000);
            pcm_.clear();
            pcmOffset_ = 0;
            const auto* stream = audio_.input->streams[audio_.index];
            const auto origin = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
            // WMA speech spans packets. Decode a short lead-in, then trim to the named line.
            const int leadIn = std::max(0, lastAudioMs_ - 1000);
            const auto target = origin + av_rescale_q(leadIn, {1, 1000}, stream->time_base);
            if (av_seek_frame(audio_.input, audio_.index, target, AVSEEK_FLAG_BACKWARD) < 0) {
                return false;
            }
            avcodec_flush_buffers(audio_.codec);
            swr_free(&converter_);
            trimToAudioStart_ = lastAudioMs_ != 0;
        } else {
            waitPreload();
            av_seek_frame(video_.input, -1, std::int64_t(time) * 1000,
                          AVSEEK_FLAG_BACKWARD | AVSEEK_FLAG_ANY);
            // ORIGINAL_BUG: Seeking video leaves the independent audio decoder and buffer queue at their current positions.
            videoMs_ = time;
            skipToSeek_ = true;
        }
        return true;
    }

    void setEndTime(int ms) override {
        endMs_ = ms;
    }

    // Linux 0x08184820 | Windows 0x004ffe20
    bool start() override {
        if (!(flags_ & MovieFlag::AudioOnly)) {
            frames_ = 0;
            videoPlaying_ = true;
            started_ = Clock::now();
        } else if (flags_ & MovieFlag::NoAudio) {
            return true;
        }
        if (!source_) {
            return true;
        }
        discardPlayed();
        if (!queueOne()) {
            return false;
        }
        ALint state{};
        alGetSourcei(source_, AL_SOURCE_STATE, &state);
        if (state != AL_PLAYING) {
            alSourcePlay(source_);
        }
        return alGetError() == AL_NO_ERROR;
    }

    // Linux 0x081846c0 | Windows inlined in MOV_SetPaused at 0x004b4750
    void stop() override {
        videoPlaying_ = false;
        // ORIGINAL_BEHAVIOR: The independent video demux audio keeps its queue on stop.
        if ((flags_ & MovieFlag::AudioOnly) && source_) {
            drainSource();
        }
    }

    // Linux 0x081834d0 | Windows 0x004fecc0
    bool setVolume(int volume) override {
        if (flags_ & MovieFlag::NoAudio) {
            return false;
        }
        if (source_ && (flags_ & MovieFlag::AudioOnly)) {
            int level = engine3d::wrap(5000LL * volume) / 256 - 5000;
            alSourcef(source_, AL_GAIN, (volume && level >= -9999) ? std::pow(10.0f, level / 2000.0f) : 0.0f);
        }
        return true;
    }

    // Linux 0x081834c0 | Windows changes IMediaPosition rate in MOV_SysCall.
    bool setRate(int) override {
        return true;
    }

    // Linux 0x081845e0 | Windows 0x004ffaf0
    UpdateResult update(VideoSurface* target, int) override {
        if (options_.videoInitialized && !options_.videoInitialized()) {
            return UpdateResult::Finished;
        }
        waitPreload();
        if (flags_ & MovieFlag::AudioOnly) {
            return ((flags_ & MovieFlag::NoAudio) || fillQueue()) ? UpdateResult::Running
                                                                  : UpdateResult::Finished;
        }
        if (!target || target->pixels.empty() || !videoPlaying_ || (endMs_ > 0 && endMs_ < pollTime())) {
            return UpdateResult::Finished;
        }
        runVideo(*target);
        return UpdateResult::Running;
    }

    // Linux 0x08183590 | Windows DirectShow GetTime and DirectSound cursor branches.
    int pollTime() override {
        if (!(flags_ & MovieFlag::AudioOnly)) {
            return videoMs_;
        }
        if (!source_) {
            return lastAudioMs_;
        }
        discardPlayed();
        if (timestamps_.empty()) {
            return lastAudioMs_;
        }
        ALfloat offset{};
        alGetSourcef(source_, AL_SEC_OFFSET, &offset);
        alGetError();
        return engine3d::truncateToWord(static_cast<float>(timestamps_.front() + offset) * 1000);
    }
};
}

// S_InitMovieSystem and S_OpenMovie. Linux 0x081836d0, 0x08182830 | Windows 0x004fdf90
OpenStream nativeOpener(const vfs::AssetStore& assets, NativeMovieOptions options) {
    auto context = audio::OpenALContext::acquire();
    return [&assets, options = std::move(options),
            context](int id, std::uint32_t flags) -> std::unique_ptr<MovieStream> {
        auto movie = std::make_unique<LinuxMovie>(flags, options, context);
        auto file = findMediaFile(assets, id, options.discRoot);
        return file && movie->open(*file) ? std::move(movie) : nullptr;
    };
}
} // namespace x3fl::movie
#else
namespace x3fl::movie {
OpenStream nativeOpener(const vfs::AssetStore&, NativeMovieOptions) {
    return [](int, std::uint32_t) -> std::unique_ptr<MovieStream> { return {}; };
}
}
#endif
#endif

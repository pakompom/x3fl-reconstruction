#include "native_movie.hpp"

#ifdef _WIN32
#include "directshow_audio.hpp"
#include "windows_frame.hpp"

#include <ddraw.h>
#include <ddstream.h>
#include <dmodshow.h>
#include <dmoreg.h>

namespace x3::movie {
namespace {
constexpr CLSID kMpegLayer3Decoder{
    0x38be3000, 0xdbf4, 0x11d0, {0x86, 0x0e, 0x00, 0xa0, 0x24, 0xcf, 0xef, 0x6d}};
constexpr CLSID kWmSpeechDecoder{
    0x874131cb, 0x4ecc, 0x443b, {0x89, 0x48, 0x74, 0x6b, 0x89, 0x59, 0x5d, 0x20}};

class MovieApartment {
public:
    MovieApartment() : initialized_(SUCCEEDED(CoInitialize(nullptr))) {}

    ~MovieApartment() {
        if (initialized_) {
            CoUninitialize();
        }
    }

private:
    bool initialized_;
};

class DirectShowMovie final : public MovieStream {
    system::RecordCharge<0, 0xb4> decoderRecord_{true};
    enum class VideoState { Request, Pending, Ready } videoState_{VideoState::Request};
    NativeMovieOptions options_;
    MovieAllocationRetry retry_;
    DirectShowAudio buffered_;
    std::shared_ptr<MovieApartment> apartment_;
    IAMMultiMediaStream* media_{};
    IMediaStream* videoStream_{};
    IDirectDrawMediaStream* video_{};
    IDirectDrawSurface* surface_{};
    IDirectDrawStreamSample* videoSample_{};
    IMediaStream* audioStream_{};
    IAudioMediaStream* audio_{};
    IMediaPosition* position_{};
    IMediaControl* control_{};
    IGraphBuilder* graph_{};
    IBaseFilter* audioFilter_{};
    IBaseFilter* videoFilter_{};
    IBaseFilter* splitter_{};
    IBaseFilter* fileSource_{};
    std::uint32_t flags_;
    int startMs_{};
    int endMs_{-1};

    template <class T> bool get(IUnknown* owner, REFIID iid, T*& object) {
        releaseMediaInterface(object);
        return owner && SUCCEEDED(owner->QueryInterface(iid, reinterpret_cast<void**>(&object)));
    }

    bool createFilter(REFCLSID clsid, IBaseFilter*& filter) {
        return SUCCEEDED(retry_([&] {
            return CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER | CLSCTX_INPROC_HANDLER,
                                    IID_IBaseFilter, reinterpret_cast<void**>(&filter));
        }));
    }

    void remove(IBaseFilter*& filter) {
        if (!filter) {
            return;
        }
        if (graph_) {
            graph_->RemoveFilter(filter);
        }
        releaseMediaInterface(filter);
    }

    bool manualCodecsDisabled() const {
        return options_.disableManualCodecControl && options_.disableManualCodecControl();
    }

    // S_OpenMovie graph builder. Linux 0x08182830 | Windows 0x004fdf90
    bool render(const MediaFile& file) {
        bool mp3 = file.kind == MediaKind::Mp3;
        bool wma = file.kind == MediaKind::Wma;
        bool mpegAudio = false;
        bool mpegVideo = false;
        if (mp3) {
            createFilter(kMpegLayer3Decoder, audioFilter_);
        } else if (!(flags_ & MovieFlag::NoAudio)) {
            if ((flags_ & (MovieFlag::Voice | MovieFlag::AudioOnly)) ==
                (MovieFlag::Voice | MovieFlag::AudioOnly)) {
                if (createFilter(CLSID_DMOWrapperFilter, audioFilter_)) {
                    IDMOWrapperFilter* wrapper{};
                    if (get(audioFilter_, IID_IDMOWrapperFilter, wrapper)) {
                        retry_([&] { return wrapper->Init(kWmSpeechDecoder, DMOCATEGORY_AUDIO_DECODER); });
                        wrapper->Release();
                    }
                }
            } else if (!(flags_ & MovieFlag::AudioOnly)) {
                mpegAudio = createFilter(CLSID_CMpegAudioCodec, audioFilter_);
            }
        }
        if (audioFilter_) {
            graph_->AddFilter(audioFilter_, nullptr);
        }
        if (!(flags_ & MovieFlag::AudioOnly) && !wma && !mp3) {
            mpegVideo = createFilter(CLSID_CMpegVideoCodec, videoFilter_);
        }
        if (videoFilter_) {
            graph_->AddFilter(videoFilter_, nullptr);
        }
        if (mpegAudio || mpegVideo || (mp3 && audioFilter_)) {
            if (createFilter(CLSID_MPEG1Splitter, splitter_)) {
                graph_->AddFilter(splitter_, nullptr);
            }
        }
        auto name = file.path.wstring();
        if (splitter_ && mpegAudio && mpegVideo && !manualCodecsDisabled() &&
            SUCCEEDED(graph_->AddSourceFilter(name.c_str(), L"X File Source", &fileSource_))) {
            IPin* pin{};
            if (SUCCEEDED(fileSource_->FindPin(L"Output", &pin))) {
                // Only connect to our AMStream pins. Render() can otherwise insert a
                // second audio renderer, even for a movie requested without sound.
                IFilterGraph2* graph{};
                HRESULT result = E_NOINTERFACE;
                if (get(graph_, IID_IFilterGraph2, graph)) {
                    result = retry_(
                        [&] { return graph->RenderEx(pin, AM_RENDEREX_RENDERTOEXISTINGRENDERERS, nullptr); });
                    graph->Release();
                }
                pin->Release();
                if (SUCCEEDED(result)) {
                    return true;
                }
            }
            // ORIGINAL_BEHAVIOR: The failed source's local reference is dropped before OpenFile.
            // It remains attached to its filter graph.
            releaseMediaInterface(fileSource_);
        }
        return SUCCEEDED(retry_([&] { return media_->OpenFile(name.c_str(), AMMSF_RENDERTOEXISTING); }));
    }

    DirectShowAudio::OpenResult openBufferedAudio() {
        releaseMediaInterface(audioStream_);
        releaseMediaInterface(audio_);
        if (FAILED(media_->GetMediaStream(MSPID_PrimaryAudio, &audioStream_)) ||
            !get(audioStream_, IID_IAudioMediaStream, audio_)) {
            return DirectShowAudio::OpenResult::AudioUnavailable;
        }
        return buffered_.open(*audio_, (flags_ & MovieFlag::AudioOnly) != 0);
    }

    // Linux 0x08184ab0, 0x08184bf0 | Windows 0x004fffe0, 0x00500120
    void closeAudio() {
        buffered_.clear();
        releaseMediaInterface(audio_);
        releaseMediaInterface(audioStream_);
        remove(audioFilter_);
    }

    void closeVideo() {
        releaseMediaInterface(videoSample_);
        releaseMediaInterface(surface_);
        releaseMediaInterface(video_);
        releaseMediaInterface(videoStream_);
        remove(videoFilter_);
    }

    // Linux 0x081839d0 | Windows 0x004ff280
    bool copy(VideoSurface& target) {
        DDSURFACEDESC desc{sizeof(desc)};
        if (!surface_ || retry_([&] { return surface_->Lock(nullptr, &desc, 0, nullptr); }) != DD_OK) {
            return false;
        }
        bool ok = false;
        const auto& format = desc.ddpfPixelFormat;
        if (desc.lPitch >= 0 && desc.lpSurface) {
            DirectDrawFrame frame{
                static_cast<int>(desc.dwWidth),
                static_cast<int>(desc.dwHeight),
                desc.lPitch,
                static_cast<int>(format.dwRGBBitCount),
                format.dwRBitMask,
                format.dwGBitMask,
                format.dwBBitMask,
                {static_cast<std::uint8_t*>(desc.lpSurface), std::size_t(desc.lPitch) * desc.dwHeight}};
            ok = copyDirectDrawFrame(frame, target);
        }
        surface_->Unlock(nullptr);
        return ok;
    }

    // Linux 0x081845e0 | Windows 0x004ffaf0
    UpdateResult updateVideo(VideoSurface* target) {
        if (!target || target->pixels.empty() || !videoSample_) {
            return UpdateResult::Finished;
        }
        if (videoState_ == VideoState::Pending) {
            auto r = retry_([&] { return videoSample_->CompletionStatus(0, 0); });
            if (r == MS_S_ENDOFSTREAM) {
                control_->Pause();
                videoState_ = VideoState::Request;
                return UpdateResult::Finished;
            }
            if (r == MS_S_NOUPDATE || r == E_ABORT) {
                videoState_ = VideoState::Request;
                return UpdateResult::Running;
            }
            if (r == MS_S_PENDING) {
                return UpdateResult::Running;
            }
            if (r == S_OK) {
                videoState_ = VideoState::Ready;
            }
        }
        if (videoState_ == VideoState::Request) {
            STREAM_TIME start{};
            STREAM_TIME end{};
            STREAM_TIME now{};
            retry_([&] { return videoSample_->GetSampleTimes(&start, &end, &now); });
            auto r = retry_([&] { return videoSample_->Update(SSUPDATE_ASYNC, nullptr, nullptr, 0); });
            if (r == E_ABORT) {
                return UpdateResult::Running;
            }
            if (r == E_INVALIDARG || r == E_POINTER) {
                return UpdateResult::Failed;
            }
            if (r == MS_E_BUSY) {
                return UpdateResult::Running;
            }
            if (r == MS_S_ENDOFSTREAM) {
                control_->Pause();
                return UpdateResult::Finished;
            }
            if (r == MS_S_PENDING) {
                videoState_ = VideoState::Pending;
                return UpdateResult::Running;
            }
            if (r != S_OK) {
                return UpdateResult::Failed;
            }
            // ORIGINAL_BEHAVIOR: Only a previously pending sample enters the ready-to-blit state.
        }
        if (videoState_ == VideoState::Ready) {
            if (endMs_ > 0) {
                double current{};
                if (retry_([&] { return position_->get_CurrentPosition(&current); }) != S_OK ||
                    engine3d::truncateToWord(current * 1000) > endMs_) {
                    control_->Pause();
                    return UpdateResult::Finished;
                }
            }
            if (!copy(*target)) {
                if (FAILED(control_->Pause())) {
                    return UpdateResult::Failed;
                }
                releaseMediaInterface(surface_);
                releaseMediaInterface(videoSample_);
                return UpdateResult::Finished;
            }
            videoState_ = VideoState::Request;
        }
        return UpdateResult::Running;
    }

public:
    DirectShowMovie(std::uint32_t flags, NativeMovieOptions options,
                    std::shared_ptr<MovieApartment> apartment)
        : options_(std::move(options)), retry_(options_.relieveMemoryPressure), buffered_(retry_),
          apartment_(std::move(apartment)), flags_(flags) {
        if (!options_.audio) {
            flags_ |= MovieFlag::NoAudio;
        }
        if (flags_ & MovieFlag::AudioOnly) {
            flags_ |= MovieFlag::BufferedAudio;
        }
    }

    // Linux 0x08182830 | Windows 0x004fdf90
    bool open(const vfs::AssetStore& assets, int id) {
        if (FAILED(CoCreateInstance(CLSID_AMMultiMediaStream, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_IAMMultiMediaStream, reinterpret_cast<void**>(&media_))) ||
            FAILED(media_->Initialize(STREAMTYPE_READ, AMMSF_NOGRAPHTHREAD, nullptr))) {
            return false;
        }
        if (!(flags_ & MovieFlag::AudioOnly) &&
            FAILED(media_->AddMediaStream(static_cast<IDirectDraw*>(options_.directDraw), &MSPID_PrimaryVideo,
                                          0, nullptr))) {
            return false;
        }
        if (!(flags_ & MovieFlag::NoAudio)) {
            // ORIGINAL_DEVIATION: AMStream decodes every audio track to PCM for the
            // shared OpenAL device, including movies formerly sent to a graph renderer.
            if (FAILED(retry_([&] {
                    return media_->AddMediaStream(nullptr, &MSPID_PrimaryAudio, 0, &audioStream_);
                }))) {
                flags_ |= MovieFlag::NoAudio;
            }
        }
        if ((flags_ & MovieFlag::AudioOnly) && (flags_ & MovieFlag::NoAudio)) {
            return false;
        }
        auto file = findMediaFile(assets, id, options_.discRoot);
        if (!file) {
            return false;
        }
        // ORIGINAL_DEVIATION: Let the decoder negotiate the movie's stereo PCM format.
        // The Windows mono request for .dat files also covers the voice archives.
        if (flags_ & MovieFlag::AudioOnly) {
            WORD channels = file->kind == MediaKind::Mp3 ? 2 : 1;
            DWORD rate = static_cast<DWORD>(options_.windowsSampleRate);
            WAVEFORMATEX format{
                WAVE_FORMAT_PCM, channels, rate, rate * channels * 2, static_cast<WORD>(2 * channels), 16, 0};
            if (!get(audioStream_, IID_IAudioMediaStream, audio_) || FAILED(audio_->SetFormat(&format))) {
                return false;
            }
        }
        if (FAILED(media_->GetFilterGraph(&graph_)) || !render(*file)) {
            return false;
        }
        bool hasVideo = (flags_ & MovieFlag::AudioOnly) ||
                        (SUCCEEDED(media_->GetMediaStream(MSPID_PrimaryVideo, &videoStream_)) &&
                         get(videoStream_, IID_IDirectDrawMediaStream, video_));
        if (!hasVideo) {
            if (flags_ & MovieFlag::NoAudio) {
                return false;
            }
            flags_ |= MovieFlag::AudioOnly;
            closeVideo();
        }
        if (!(flags_ & MovieFlag::NoAudio)) {
            const auto result = openBufferedAudio();
            if (result == DirectShowAudio::OpenResult::StreamFailure) {
                return false;
            }
            if (result == DirectShowAudio::OpenResult::AudioUnavailable) {
                if (flags_ & MovieFlag::AudioOnly) {
                    return false;
                }
                flags_ |= MovieFlag::NoAudio;
                closeAudio();
            }
        }
        if (!get(graph_, IID_IMediaPosition, position_) || !get(graph_, IID_IMediaControl, control_)) {
            return false;
        }
        LONG forwards{};
        position_->CanSeekForward(&forwards);
        return SUCCEEDED(media_->SetState(STREAMSTATE_RUN)) && SUCCEEDED(control_->Pause());
    }

    // Linux 0x08184cf0 | Windows 0x005002e0, 0x005001d0
    ~DirectShowMovie() override {
        buffered_.stop();
        if (control_) {
            control_->Stop();
        }
        if (media_) {
            media_->SetState(STREAMSTATE_STOP);
        }
        releaseMediaInterface(position_);
        releaseMediaInterface(control_);
        remove(splitter_);
        remove(videoFilter_);
        remove(audioFilter_);
        remove(fileSource_);
        closeAudio();
        closeVideo();
        releaseMediaInterface(graph_);
        releaseMediaInterface(media_);
    }

    std::uint32_t flags() const override {
        return flags_;
    }

    // Linux 0x08183380 | Windows 0x004feb60
    bool seek(int ms, bool alreadyPlaying) override {
        if (!buffered_.stop() || FAILED(control_->Pause())) {
            return false;
        }
        startMs_ = ms;
        endMs_ = -1;
        if (flags_ & MovieFlag::MediaStream) {
            if (FAILED(media_->Seek(std::int64_t(ms) * 10000))) {
                return false;
            }
        } else {
            // ORIGINAL_BEHAVIOR: Roll back half a second on longer voice seeks.
            // Trim the preroll when queueing PCM. Ignore the final graph seek HRESULT.
            int target = (flags_ & MovieFlag::AudioOnly) && ms > 500 ? ms - 500 : ms;
            retry_([&] { return position_->put_CurrentPosition(target * 0.001); });
        }
        // MovieSystem loops with seek alone, without a subsequent start call.
        return !alreadyPlaying || SUCCEEDED(retry_([&] { return control_->Run(); }));
    }

    // Linux 0x081834a0 | Windows inlined in 0x004b5190
    void setEndTime(int ms) override {
        endMs_ = ms;
    }

    // Linux 0x08184820 | Windows 0x004ffe20
    bool start() override {
        if (!(flags_ & MovieFlag::AudioOnly) && !videoSample_) {
            if (!video_ ||
                FAILED(retry_([&] { return video_->CreateSample(nullptr, nullptr, 0, &videoSample_); }))) {
                return false;
            }
            RECT rect{};
            if (FAILED(retry_([&] { return videoSample_->GetSurface(&surface_, &rect); }))) {
                return false;
            }
            DDSURFACEDESC desc{sizeof(desc)};
            retry_([&] { return surface_->GetSurfaceDesc(&desc); });
        }
        // ORIGINAL_BUG: The graph's Run failure is retried but does not make the start fail.
        retry_([&] { return control_->Run(); });
        return true;
    }

    // Linux 0x081846c0 | Windows inlined in 0x004b4750
    void stop() override {
        buffered_.stop();
        control_->Pause();
    }

    // Linux 0x081834d0 | Windows 0x004fecc0
    bool setVolume(int volume) override {
        if (flags_ & MovieFlag::NoAudio) {
            return false;
        }
        return buffered_.volume(volume ? audio::volumeToMillibels(volume) : -10000);
    }

    // Linux 0x081834c0 (stub) | Windows inlined in 0x004b4b10
    bool setRate(int rate) override {
        return !(flags_ & MovieFlag::MediaStream) &&
               SUCCEEDED(position_->put_Rate(static_cast<float>(rate) * 0.00001f));
    }

    // Linux 0x081845e0 | Windows 0x004ffaf0
    UpdateResult update(VideoSurface* target, int) override {
        if (options_.videoInitialized && !options_.videoInitialized()) {
            stop();
            return UpdateResult::Finished;
        }
        if (flags_ & MovieFlag::AudioOnly) {
            const auto result = buffered_.pump(startMs_, endMs_);
            if (result == UpdateResult::Finished) {
                control_->Pause();
            }
            return result;
        }
        const auto video = updateVideo(target);
        if (video != UpdateResult::Running) {
            buffered_.stop();
            return video;
        }
        // A pending video sample must not block audio reads from the same graph.
        // Conversely a shorter audio track must not end the video.
        if (!(flags_ & MovieFlag::NoAudio) && buffered_.pump(startMs_, endMs_) == UpdateResult::Failed) {
            return UpdateResult::Failed;
        }
        return UpdateResult::Running;
    }

    // Linux 0x08183590 | Windows inlined in 0x004b4820
    int pollTime() override {
        if (flags_ & MovieFlag::MediaStream) {
            STREAM_TIME time{};
            return SUCCEEDED(media_->GetTime(&time)) ? static_cast<int>(time / 10000) : 0;
        }
        double time{};
        position_->get_CurrentPosition(&time);
        return engine3d::truncateToWord(time * 1000);
    }
};
}

OpenStream nativeOpener(const vfs::AssetStore& assets, NativeMovieOptions options) {
    auto apartment = std::make_shared<MovieApartment>();
    return [&assets, options = std::move(options),
            apartment](int id, std::uint32_t flags) -> std::unique_ptr<MovieStream> {
        auto movie = std::make_unique<DirectShowMovie>(flags, options, apartment);
        return movie->open(assets, id) ? std::move(movie) : nullptr;
    };
}
} // namespace x3::movie
#endif

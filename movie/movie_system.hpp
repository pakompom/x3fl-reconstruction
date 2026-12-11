#pragma once

#include "../audio/media_reply.hpp"
#include "../save/sections.hpp"
#include "movie_flags.hpp"
#include "voices.hpp"

#include <functional>
#include <list>
#include <memory>
#include <optional>

namespace x3fl::movie {

enum class UpdateResult { Failed, Running, Finished };

enum class PixelFormat { Rgb24, Bgr24, Rgba32, Bgra32 };

struct VideoSurface {
    int width{};
    int height{};
    int rowBytes{};
    PixelFormat format{};
    std::span<std::uint8_t> pixels;
    std::function<void()> upload;
};

class MovieStream {
public:
    virtual ~MovieStream() = default;
    virtual std::uint32_t flags() const = 0;
    virtual bool seek(int milliseconds, bool alreadyPlaying) = 0;
    virtual void setEndTime(int milliseconds) = 0;
    virtual bool start() = 0;
    virtual void stop() = 0;
    virtual bool setVolume(int volume) = 0;
    virtual bool setRate(int rate) = 0;
    virtual UpdateResult update(VideoSurface* target, int textureId) = 0;
    virtual int pollTime() = 0;
};

using OpenStream = std::function<std::unique_ptr<MovieStream>(int id, std::uint32_t flags)>;
// A missing slot preserves the previous bitmap; a valid empty slot clears it.
using LookupTexture = std::function<std::optional<VideoSurface*>(std::int16_t)>;

struct MovieTime {
    int minutes{};
    int seconds{};
    int milliseconds{};
    int total() const;
};

class MovieSystem {
public:
    MovieSystem(OpenStream open, audio::IntegerReply reply, LookupTexture textures, int musicVolume,
                int voiceVolume, Voices::Initialization = Voices::Initialization::Immediate);
    ~MovieSystem();

    bool MOV_RegisterEngine() {
        return voices.initialize();
    }

    MovieSystem(const MovieSystem&) = delete;
    MovieSystem& operator=(const MovieSystem&) = delete;

    bool load(int id, std::uint32_t flags = 0);
    bool free(int id);
    bool stop(int id);
    bool playFrom(audio::ReplyAddress caller, int id, MovieTime start, MovieTime end, bool repeat);
    bool playVoice(audio::ReplyAddress caller, int id, int language, int page, int entry);

    void clearLocation();
    void pause();
    void update();
    bool connect(int id, int textureId);
    bool disconnect(int id, int textureId);
    bool connected(int id, int textureId) const;
    bool playingOn(int textureId, int id) const;
    void startOn(int textureId, int id, MovieTime start, MovieTime end, bool repeat);
    bool stopOn(int textureId, int id);
    bool setRate(int id, int rate);
    bool setVolume(int id, int volume);
    void setMusicVolume(int volume, bool updateOpenStreams = true);
    void setVoiceVolume(int volume);

    Voices voices;
    save::MovieState saveState() const;

private:
    struct Movie : save::Movie {
        std::unique_ptr<MovieStream> stream;
        VideoSurface* bitmap{};

        audio::ReplyAddress pending() const {
            return {replyEngine, replyCall};
        }

        void pending(audio::ReplyAddress address) {
            replyEngine = address.engine;
            replyCall = address.call;
        }
    };

    using Movies = std::list<Movie, system::RecordAllocator<Movie, 0, 0x40>>;
    Movies movies_;
    OpenStream open_;
    audio::IntegerReply reply_;
    LookupTexture textures_;
    int musicVolume_;
    int voiceVolume_;
    Movie* find(int id);
    const Movie* find(int id) const;
    bool startRange(Movie& movie, int start, int end, bool repeat, audio::ReplyAddress caller);
    void sendCompletion(Movie& movie);
    void close(Movies::iterator movie);
};

} // namespace x3fl::movie

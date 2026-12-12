#pragma once

#include "stream.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace x3fl::sector {
class GalaxyRoutes;
}

namespace x3fl::save {

struct Movie {
    std::int32_t id{};
    std::int32_t replyCall{};
    std::int32_t replyEngine{};
    std::int32_t startMs{};
    std::int32_t endMs{};
    std::uint32_t flags{};
    std::int32_t texture{};
    std::int32_t voiceLanguage{};
    std::int32_t voicePage{};
    std::int32_t voiceEntry{};
};

struct MovieState {
    std::vector<Movie> movies;              // linked-list order
    std::vector<std::int32_t> voiceFileIds; // X_TableNext order
};

struct SoundChannel {
    std::int16_t priority{};
    std::int32_t replyEngine{};
    std::int32_t replyCall{};
};

struct SoundState {
    std::array<SoundChannel, 32> channels{};
    SoundChannel extra;
};

class MediaHost {
public:
    virtual ~MediaHost() = default;
    virtual int soundLanguage() const = 0;
    virtual bool loadVoices(int fileId) = 0;
    virtual void ensureMovieOpen(std::int32_t movie, std::uint32_t flags) = 0;
    virtual void connectTexture(std::int32_t movie, std::int32_t texture) = 0;
    virtual void soundReply(std::int32_t engine, std::int32_t call, int value) = 0;
};

bool writeMovies(Writer& out, const MovieState* movies);
bool loadMovies(Reader& in, MediaHost& host);
bool writeSound(Writer& out, const SoundState* sound);
bool loadSound(Reader& in, bool soundSystemPresent, MediaHost& host);
bool writeGalaxy(Writer& out, const sector::GalaxyRoutes& galaxy);
bool loadGalaxy(Reader& in, sector::GalaxyRoutes& galaxy);

} // namespace x3fl::save

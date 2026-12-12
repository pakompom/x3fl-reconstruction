#include "movie_system.hpp"

#include <algorithm>
#include <bit>
#include <utility>

namespace x3fl::movie {

int MovieTime::total() const {
    return std::bit_cast<std::int32_t>(std::uint32_t(milliseconds) +
                                       1000u * (std::uint32_t(seconds) + 60u * std::uint32_t(minutes)));
}

// Linux 0x08097bc0 | Windows 0x004b44f0
MovieSystem::MovieSystem(OpenStream open, audio::IntegerReply reply, LookupTexture textures, int musicVolume,
                         int voiceVolume, Voices::Initialization init)
    : voices(init), open_(std::move(open)), reply_(std::move(reply)), textures_(std::move(textures)),
      musicVolume_(musicVolume), voiceVolume_(voiceVolume) {}

// Linux 0x08097c00 | Windows 0x004b4550
MovieSystem::~MovieSystem() {
    clearLocation();
}

// Inlined during P_UnloadLocation and MOV_Shutdown. Linux 0x0805e8a0, 0x08097c00 | Windows 0x004b35f0, 0x004b4550
void MovieSystem::clearLocation() {
    while (!movies_.empty()) {
        close(movies_.begin());
    }
    voices.clear();
}

// Linux 0x080981a0 | Windows inlined in 0x004b4c70
const MovieSystem::Movie* MovieSystem::find(int id) const {
    auto it =
        std::find_if(movies_.begin(), movies_.end(), [id](const Movie& movie) { return movie.id == id; });
    return it == movies_.end() ? nullptr : &*it;
}

MovieSystem::Movie* MovieSystem::find(int id) {
    return const_cast<Movie*>(std::as_const(*this).find(id));
}

// Linux 0x08098620, 0x08098580, 0x08097c60 | Windows 0x004b4c70, 0x004b4bf0, 0x004b45c0
bool MovieSystem::load(int id, std::uint32_t flags) {
    if (!voices.active()) {
        return false;
    }
    // ORIGINAL_BEHAVIOR: The first load fixes the decoder flags. Loading the same ID again
    // reports success even if the caller now requests a different playback mode.
    if (find(id)) {
        return true;
    }
    int texture = 0;
    if (!flags) {
        switch (id) {
        case 1:
        case 3:
            texture = 66;
            flags = MovieFlag::NoAudio;
            break;
        case 2:
            texture = 61;
            flags = MovieFlag::NoAudio;
            break;
        case 800:
        case 10001:
            flags = MovieFlag::NoAudio;
            break;
        case 810:
        case 811:
            flags = MovieFlag::Voice;
            break;
        default:
            if (id >= 101 && id <= 999) {
                flags = MovieFlag::AudioOnly | MovieFlag::Voice;
            }
        }
    }
    Movies pending;
    auto& movie = pending.emplace_front();
    auto stream = open_(id, flags);
    if (!stream) {
        return false;
    }
    movies_.splice(movies_.begin(), pending);
    movie.id = id;
    movie.texture = texture;
    // ORIGINAL_BUG: Movies 1–3 preselect a texture, but the decoder flags then overwrite
    // the pre-set connection bit. Connecting that texture is a separate operation.
    movie.flags = stream->flags() & ~MovieFlag::Playing;
    if (movie.flags & MovieFlag::Voice) {
        stream->setVolume(voiceVolume_);
    }
    if (movie.flags & MovieFlag::Music) {
        stream->setVolume(musicVolume_);
    }
    movie.stream = std::move(stream);
    return true;
}

void MovieSystem::sendCompletion(Movie& movie) {
    if (reply_) {
        reply_(movie.pending(), 1);
    }
    movie.pending({});
}

// Linux 0x08098120 | Windows 0x004b49d0
void MovieSystem::close(Movies::iterator movie) {
    if (movie->pending()) {
        sendCompletion(*movie);
    }
    movies_.erase(movie);
}

// Linux 0x080984e0, 0x08098550 | Windows 0x004b4b80
bool MovieSystem::free(int id) {
    auto it =
        std::find_if(movies_.begin(), movies_.end(), [id](const Movie& movie) { return movie.id == id; });
    if (it == movies_.end()) {
        return false;
    }
    close(it);
    return true;
}

// Linux 0x08097f10, 0x080986e0 | Windows 0x004b46f0, 0x004b4ce0
bool MovieSystem::stop(int id) {
    auto* movie = find(id);
    if (!movie) {
        return false;
    }
    movie->flags &= ~MovieFlag::Playing;
    movie->stream->stop();
    sendCompletion(*movie);
    return true;
}

// Linux 0x08097e70 | Windows inlined in 0x004b5190 and 0x004b5350
bool MovieSystem::startRange(Movie& movie, int start, int end, bool repeat, audio::ReplyAddress caller) {
    if (movie.stream->seek(start, (movie.flags & MovieFlag::Playing) != 0)) {
        if (end > 0) {
            movie.stream->setEndTime(end);
        }
        if (movie.stream->start()) {
            movie.startMs = start;
            movie.endMs = end;
            // ORIGINAL_BUG: A previous loop request survives a later one-shot play on this stream.
            movie.flags |= repeat ? MovieFlag::Playing | MovieFlag::Loop : MovieFlag::Playing;
            // ORIGINAL_BEHAVIOR: Replacing a range completes the previous Story call with success
            // as soon as the new range starts, even if the old one had time left.
            if (movie.pending()) {
                sendCompletion(movie);
            }
            movie.pending(caller);
            return true;
        }
    }
    free(movie.id);
    return false;
}

// Linux 0x08098ca0 | Windows 0x004b5190
bool MovieSystem::playFrom(audio::ReplyAddress caller, int id, MovieTime start, MovieTime end, bool repeat) {
    if (!load(id)) {
        return false;
    }
    return startRange(*find(id), start.total(), end.total(), repeat, caller);
}

// Linux 0x08098ec0 | Windows 0x004b5350
bool MovieSystem::playVoice(audio::ReplyAddress caller, int id, int language, int page, int entry) {
    auto* voiceEntry = voices.find(language, page, entry);
    if (!voiceEntry || voiceEntry->startMs < 0 || !load(id)) {
        return false;
    }
    auto& movie = *find(id);
    movie.voiceLanguage = language;
    movie.voicePage = page;
    movie.voiceEntry = entry;
    // ORIGINAL_BEHAVIOR: The caller supplies the movie ID. The selected entry supplies only the time range.
    auto end =
        std::bit_cast<std::int32_t>(std::uint32_t(voiceEntry->startMs) + std::uint32_t(voiceEntry->lengthMs));
    return startRange(movie, voiceEntry->startMs, end, false, caller);
}

// Linux 0x08097f30 | Windows 0x004b4750
void MovieSystem::pause() {
    for (auto& movie : movies_) {
        if (!(movie.flags & MovieFlag::Playing)) {
            continue;
        }
        movie.stream->stop();
        movie.flags &= ~MovieFlag::Playing;
        sendCompletion(movie);
    }
}

// Linux 0x08097fa0, 0x080ce2b0 | Windows 0x004b4820
void MovieSystem::update() {
    for (auto next = movies_.begin(); next != movies_.end();) {
        auto current = next++;
        auto& movie = *current;
        if (!(movie.flags & MovieFlag::Playing)) {
            continue;
        }
        if ((movie.flags & MovieFlag::ConnectedTexture) && textures_) {
            if (auto slot = textures_(static_cast<std::int16_t>(movie.texture))) {
                movie.bitmap = *slot;
            }
        }
        switch (movie.stream->update(movie.bitmap, movie.texture)) {
        case UpdateResult::Running:
            movie.stream->pollTime();
            break;
        case UpdateResult::Finished:
            if (movie.flags & MovieFlag::Loop) {
                movie.stream->seek(movie.startMs, true);
                if (movie.endMs > 0) {
                    movie.stream->setEndTime(movie.endMs);
                }
            } else if (movie.id) {
                movie.flags &= ~MovieFlag::Playing;
                sendCompletion(movie);
            }
            break;
        case UpdateResult::Failed:
            // ORIGINAL_BEHAVIOR: An update failure still completes the waiting call with 1.
            if (movie.id) {
                movie.flags &= ~MovieFlag::Playing;
                sendCompletion(movie);
            }
            close(current);
            break;
        }
    }
}

// Linux 0x08098200 | Windows 0x004b4a50
bool MovieSystem::connect(int id, int textureId) {
    auto* movie = find(id);
    if (!movie) {
        return false;
    }
    movie->texture = textureId;
    movie->flags |= MovieFlag::ConnectedTexture;
    return true;
}

// Linux 0x08098310 | Windows inlined in 0x00514bd0 (TC_StopMovie)
bool MovieSystem::connected(int id, int textureId) const {
    auto* movie = find(id);
    return movie && movie->texture == textureId && (movie->flags & MovieFlag::ConnectedTexture);
}

// Linux 0x08098280 | Windows inlined in 0x00514bd0
bool MovieSystem::disconnect(int id, int textureId) {
    if (!connected(id, textureId)) {
        return false;
    }
    auto* movie = find(id);
    movie->texture = 0;
    movie->flags &= ~MovieFlag::ConnectedTexture;
    // ORIGINAL_BEHAVIOR: The stream keeps its last resolved bitmap after disconnection.
    return true;
}

// Linux 0x080d01b0 | Windows matching standalone address unconfirmed
bool MovieSystem::playingOn(int textureId, int id) const {
    auto* movie = find(id);
    return movie && movie->texture == textureId &&
           (movie->flags & (MovieFlag::Playing | MovieFlag::ConnectedTexture)) ==
               (MovieFlag::Playing | MovieFlag::ConnectedTexture);
}

// Linux 0x080d01f0 | Windows 0x00514b40
void MovieSystem::startOn(int textureId, int id, MovieTime start, MovieTime end, bool repeat) {
    if (load(id) && connect(id, textureId)) {
        playFrom({}, id, start, end, repeat);
    }
}

// Linux 0x080d0290 | Windows 0x00514bd0
bool MovieSystem::stopOn(int textureId, int id) {
    if (connected(id, textureId)) {
        stop(id);
    }
    return disconnect(id, textureId);
}

// Linux 0x08098350 | Windows inlined in 0x004b5e20
bool MovieSystem::setVolume(int id, int volume) {
    auto* movie = find(id);
    return movie && movie->stream->setVolume(volume);
}

// Linux 0x080983b0 | Windows 0x004b4a80
void MovieSystem::setMusicVolume(int volume, bool updateOpenStreams) {
    musicVolume_ = volume;
    if (!updateOpenStreams) {
        return;
    }
    for (auto& movie : movies_) {
        if (movie.flags & MovieFlag::Music) {
            movie.stream->setVolume(volume);
        }
    }
}

// Linux 0x08098410 | Windows 0x004b4ac0
void MovieSystem::setVoiceVolume(int volume) {
    voiceVolume_ = volume;
    for (auto& movie : movies_) {
        if (movie.flags & MovieFlag::Voice) {
            movie.stream->setVolume(volume);
        }
    }
}

// Linux 0x08098470 | Windows 0x004b4b10
bool MovieSystem::setRate(int id, int rate) {
    auto* movie = find(id);
    return movie && movie->stream->setRate(rate);
}

// Linux 0x080987e0 | Windows 0x004b4da0
save::MovieState MovieSystem::saveState() const {
    save::MovieState state;
    for (const auto& movie : movies_) {
        state.movies.push_back(movie);
    }
    state.voiceFileIds = voices.loadedFiles();
    return state;
}

} // namespace x3fl::movie

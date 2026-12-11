#pragma once

#include "../movie/movie_system.hpp"
#include "sound_system.hpp"

namespace x3fl::audio {

// Live devices behind the MOVI/SFX operations in P_Save and P_Load. Keep this alongside
// GameSaveState for the duration of the slot operation, so the section pointers stay valid.
class SlotMedia final : public save::MediaHost {
public:
    SlotMedia(movie::MovieSystem* movies, SoundSystem* sound, IntegerReply reply)
        : movies_(movies), sound_(sound), reply_(std::move(reply)) {
        refresh();
    }

    // MOV_SetPaused emits pending script replies before MOV_SaveGame snapshots the list.
    void pauseMovies() {
        if (movies_) {
            movies_->pause();
        }
        refresh();
    }

    void refresh() {
        if (movies_) {
            movieState_ = movies_->saveState();
        }
        if (sound_) {
            soundState_ = sound_->saveState();
        }
    }

    const save::MovieState* movies() const {
        return movies_ ? &movieState_ : nullptr;
    }

    const save::SoundState* sound() const {
        return sound_ ? &soundState_ : nullptr;
    }

    // Linux 0x08098a30 | Windows 0x004b4f90
    void ensureMovieOpen(std::int32_t id, std::uint32_t flags) override {
        if (movies_) {
            movies_->load(id, flags);
        }
    }

    void connectTexture(std::int32_t id, std::int32_t texture) override {
        if (movies_) {
            movies_->connect(id, texture);
        }
    }

    // Linux 0x0809c660 | Windows 0x004b7f30
    void soundReply(std::int32_t engine, std::int32_t call, int value) override {
        if (reply_) {
            reply_({engine, call}, value);
        }
    }

private:
    movie::MovieSystem* movies_;
    SoundSystem* sound_;
    IntegerReply reply_;
    save::MovieState movieState_;
    save::SoundState soundState_;
};

} // namespace x3fl::audio

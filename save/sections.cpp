#include "sections.hpp"

#include "../game_profile.hpp"
#include "../movie/movie_flags.hpp"
#include "../sector/galaxy.hpp"

namespace x3fl::save {

// Linux 0x080987e0 | Windows 0x004b4da0
bool writeMovies(Writer& out, const MovieState* movies) {
    if (!movies) {
        return false;
    }
    out.cookie("MOVI");
    out.u32(out.checkedCount(movies->movies.size()));
    for (const auto& movie : movies->movies) {
        out.u32(movie.id);
        out.u32(movie.replyCall);
        out.u32(movie.replyEngine);
        out.u32(movie.startMs);
        out.u32(movie.endMs);
        out.u32(movie.flags);
        out.u32(movie.texture);
        out.u32(movie.voiceLanguage);
        out.u32(movie.voicePage);
        out.u32(movie.voiceEntry);
    }
    out.u32(out.checkedCount(movies->voiceFileIds.size()));
    for (auto id : movies->voiceFileIds) {
        out.u32(id);
    }
    out.cookie("/MOV");
    return out.good();
}

// Linux 0x08098a30 | Windows 0x004b4f90
bool loadMovies(Reader& in, MediaHost& host) {
    if (!in.cookie("MOVI")) {
        return false;
    }
    const bool tc = gameEdition() == GameEdition::TC;
    auto count = static_cast<std::int32_t>(in.u32());
    for (int i = 0; i < count && in.good(); ++i) {
        auto id = static_cast<std::int32_t>(in.u32());
        in.bytes(16); // callback and playback interval
        auto flags = in.u32();
        auto texture = static_cast<std::int32_t>(in.u32());
        in.bytes(12); // voice coordinates
        if (!in.good()) {
            return false;
        }
        // TC 0x08096410 / 0x00499140 remaps the voice stream to the current language.
        // AP 0x08096780 / 0x00498ad0 and FL skip both language-specific ranges.
        if (tc && id >= 101 && id <= 199) {
            id = 100 + host.soundLanguage();
        } else if (!tc && id >= 101 && id <= 299) {
            continue;
        }
        host.ensureMovieOpen(id, flags & ~movie::MovieFlag::Playing);
        if (texture) {
            host.connectTexture(id, texture);
        }
    }
    auto voiceCount = static_cast<std::int32_t>(in.u32());
    // TC reloads the active voice index once per saved entry, ignoring the saved ID.
    for (int i = 0; i < voiceCount && in.good(); ++i) {
        in.u32();
        if (tc && in.good()) {
            const int language = host.soundLanguage();
            if (!host.loadVoices(language) && language != 44) {
                host.loadVoices(44);
            }
        }
    }
    return in.cookie("/MOV");
}

// Linux 0x0809c570 | Windows 0x004b7d50
bool writeSound(Writer& out, const SoundState* sound) {
    if (!sound) {
        return false;
    }
    out.cookie("SFX ");
    auto channel = [&out](const SoundChannel& channelState) {
        out.u32(static_cast<std::int32_t>(channelState.priority));
        out.u32(channelState.replyEngine);
        out.u32(channelState.replyCall);
    };
    for (const auto& channelState : sound->channels) {
        channel(channelState);
    }
    channel(sound->extra);
    return out.good();
}

// Linux 0x0809c660 | Windows 0x004b7f30
bool loadSound(Reader& in, bool soundSystemPresent, MediaHost& host) {
    if (!soundSystemPresent || !in.cookie("SFX ")) {
        return false;
    }
    // ORIGINAL_BEHAVIOR: All busy channels, including the separate 33rd one,
    // complete their native call immediately. No audio playback is restored.
    for (int i = 0; i < 33; ++i) {
        auto priority = in.u32();
        auto engine = static_cast<std::int32_t>(in.u32());
        auto call = static_cast<std::int32_t>(in.u32());
        if (!in.good()) {
            return false;
        }
        if (priority) {
            host.soundReply(engine, call, 1);
        }
    }
    return true;
}

// Linux 0x08150240 | Windows 0x004182f0
bool writeGalaxy(Writer& out, const sector::GalaxyRoutes& galaxy) {
    using Routes = sector::GalaxyRoutes;
    out.cookie("GALA");
    for (int x = 0; x < Routes::kWidth; ++x) {
        for (int y = 0; y < Routes::kHeight; ++y) {
            for (int i = 0; i < Routes::kGateCount; ++i) {
                const auto& gate = galaxy.gate({x, y}, i);
                out.u8(gate.destinationX);
                out.u8(gate.destinationY);
                out.u16(gate.destinationGate);
                out.u32(gate.scaledPosition.x);
                out.u32(gate.scaledPosition.y);
                out.u32(gate.scaledPosition.z);
            }
            out.u16(galaxy.owner({x, y}));
        }
    }
    out.cookie("/GAL");
    return out.good();
}

// Linux 0x081503a0 | Windows 0x00418510
bool loadGalaxy(Reader& in, sector::GalaxyRoutes& galaxy) {
    using Routes = sector::GalaxyRoutes;
    if (!in.cookie("GALA")) {
        return false;
    }
    for (int x = 0; x < Routes::kWidth; ++x) {
        for (int y = 0; y < Routes::kHeight; ++y) {
            for (int i = 0; i < Routes::kGateCount; ++i) {
                auto& gate = galaxy.gate({x, y}, i);
                gate.destinationX = static_cast<std::int8_t>(in.u8());
                gate.destinationY = static_cast<std::int8_t>(in.u8());
                gate.destinationGate = static_cast<std::int16_t>(in.u16());
                gate.scaledPosition.x = static_cast<std::int32_t>(in.u32());
                gate.scaledPosition.y = static_cast<std::int32_t>(in.u32());
                gate.scaledPosition.z = static_cast<std::int32_t>(in.u32());
                if (!in.good()) {
                    return false;
                }
            }
            galaxy.recomputeMinGateDistance({x, y});
            galaxy.setOwner({x, y}, in.u16());
        }
    }
    // ORIGINAL_BUG: A bad footer leaves the new gates with the old route cache.
    if (!in.cookie("/GAL")) {
        return false;
    }
    galaxy.invalidateRoutes();
    return true;
}

} // namespace x3fl::save

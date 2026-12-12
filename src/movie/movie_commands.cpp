#include "movie_commands.hpp"

#include "story/native/native_commands.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace x3fl::movie {

// Linux 0x08099b50 | Windows 0x004b5e20
story::NativeResult dispatchMovieCommand(MovieSystem& movies, const vfs::AssetStore& assets, int language,
                                         audio::ReplyAddress caller, std::uint16_t command,
                                         std::span<const story::Value> args,
                                         const QueueStoryInteger& queueStory) {
    auto play = [&](bool started) {
        return started ? story::NativeResult{story::NativeAction::Wait} : story::nativeReturn(0);
    };
    int id = story::nativeInteger(args, 0);
    switch (command) {
    case story::MOV_LoadMovie:
        return story::nativeReturn(movies.load(id, story::nativeInteger(args, 1)));
    case story::MOV_PlayMovie:
        return play(movies.playFrom(caller, id, {}, {-1, -1, -1}, false));
    case story::MOV_FreeMovie:
        return story::nativeReturn(movies.free(id));
    case story::MOV_StopMovie:
        return story::nativeReturn(movies.stop(id));
    case story::MOV_ConnectMovieToTexture:
        return story::nativeReturn(movies.connect(id, story::nativeInteger(args, 1)));

    case story::MOV_PlayMovieFrom:
        if (id < 0) {
            // Linux inlined in 0x08099b50 | Windows 0x004b5de0
            if (story::nativeInteger(args, 1) == 338996212 && story::nativeInteger(args, 2) == 354419269 &&
                queueStory) {
                queueStory(150, "MovieNotify", 1907052836);
            }
            return story::nativeReturn(0);
        }
        return play(movies.playFrom(
            caller, id,
            {story::nativeInteger(args, 1), story::nativeInteger(args, 2), story::nativeInteger(args, 3)},
            {story::nativeInteger(args, 4), story::nativeInteger(args, 5), story::nativeInteger(args, 6)},
            false));

    case story::MOV_PlayMovieVoice:
        return play(movies.playVoice(caller, id, story::nativeInteger(args, 1), story::nativeInteger(args, 2),
                                     story::nativeInteger(args, 3)));

    case story::MOV_SetRateMovie:
        if (id >= 0) {
            return story::nativeReturn(movies.setRate(id, story::nativeInteger(args, 1)));
        }
        // Linux 0x08169ee0 | Windows inlined in 0x004b5e20
        if (id == -35) {
            return story::nativeReturn(story::nativeInteger(args, 1));
        }
#ifdef _WIN32
        return story::nativeReturn(static_cast<int>(GetOEMCP()));
#else
        return story::nativeReturn(0);
#endif
    case story::MOV_SetVolumeMovie:
        return story::nativeReturn(movies.setVolume(id, story::nativeInteger(args, 1)));
    case story::MOV_LoadVoiceInfo:
        return story::nativeReturn(movies.voices.load(assets, id, language));
    case story::MOV_FreeVoiceInfo:
        movies.voices.clear();
        return story::nativeReturn(0);
    case story::MOV_GetVoiceStart:
        return story::nativeReturn(
            movies.voices.start(id, story::nativeInteger(args, 1), story::nativeInteger(args, 2)));
    case story::MOV_GetVoiceLength:
        return story::nativeReturn(
            movies.voices.length(id, story::nativeInteger(args, 1), story::nativeInteger(args, 2)));
    case story::MOV_GetVoiceStream:
        return story::nativeReturn(
            movies.voices.stream(id, story::nativeInteger(args, 1), story::nativeInteger(args, 2)));
    default:
        return story::nativeReturn(0);
    }
}

} // namespace x3fl::movie

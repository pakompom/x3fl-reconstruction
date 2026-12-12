#pragma once

#include "movie_system.hpp"
#include "story/native/native_result.hpp"

namespace x3fl::movie {

using QueueStoryInteger = std::function<void(story::ClassId, std::string_view, std::int32_t)>;

// MOV native group 6. caller is the original callback group and current task ID.
story::NativeResult dispatchMovieCommand(MovieSystem& movies, const vfs::AssetStore& assets, int language,
                                         audio::ReplyAddress caller, std::uint16_t command,
                                         std::span<const story::Value> arguments,
                                         const QueueStoryInteger& queueStory);

} // namespace x3fl::movie

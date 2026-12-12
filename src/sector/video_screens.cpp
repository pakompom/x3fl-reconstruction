#include "game/data.hpp"
#include "movie/movie_system.hpp"
#include "sector/commands/command_args.hpp"
#include "sector_world.hpp"

#include <algorithm>
#include <limits>

namespace x3fl::sector {
using namespace engine3d;

namespace {
constexpr int kBillboardTexture = 90;
using Video = types::Video;
using Screens = std::vector<SectorObject*>;

int channels(const Video& video) {
    return std::clamp(video.channelCount, 0, int(video.channels.size()));
}

const Video* definition(const types::ObjectDatabase& database, int index) {
    return index >= 0 && std::size_t(index) < database.videos.size() ? &database.videos[index] : nullptr;
}

void show(movie::MovieSystem* player, int texture, const Video& v, bool repeat) {
    if (player) {
        player->startOn(texture, v.movie, {v.start[0], v.start[1], v.start[2]},
                        {v.end[0], v.end[1], v.end[2]}, repeat);
    }
}

// Linux 0x08123cb0 | Windows 0x0046a2d0
int findVideo(const types::ObjectDatabase& database, int channel) {
    for (std::size_t i = 0; channel && i < database.videos.size(); ++i) {
        auto& v = database.videos[i];
        for (int s = 0; s < channels(v); ++s) {
            if (v.channels[s]) {
                // ORIGINAL_BEHAVIOR: Only the first nonzero channel of each video participates.
                if (v.channels[s] == channel) {
                    return int(i);
                }
                break;
            }
        }
    }
    return -1;
}

// Linux 0x080835d0 | Windows inlined in Sector_UpdateObjectsAndVideo 0x00465030
void showTile(GameData& data, SectorObject& object, int tile, int count) {
    if (object.instance) {
        visitInstanceTree(*object.instance, [&](SceneInstance& instance) {
            data.animations.setRange(instance.textures, tile, count);
        });
    }
}

struct Candidate {
    std::array<SectorObject*, 4> screens{};
    int matches{};
    int score{};
};
}

// Linux 0x08083640 | Windows 0x004a3360
void SectorWorld::setTextureMovieIndex(SectorObject& object, int index) {
    if (object.instance) {
        visitInstanceTree(*object.instance, [&](SceneInstance& instance) {
            data.animations.setMovieIndex(instance.textures, index);
        });
    }
}

// Linux 0x08124060, 0x08123d70, 0x08123e60, 0x0811da30 | Windows 0x0046a640, 0x0046a380, 0x0046a440
std::optional<story::NativeResult> SectorWorld::dispatchVideo(std::uint16_t command,
                                                              std::span<const story::Value> args) {
    if (command != 0x11c && (command < 0x169 || command > 0x16c)) {
        return {};
    }
    detail::Arguments a{args};
    story::Value result = 0;
    if (command == 0x11c) {
        auto* screen = find(a[0]);
        int channel = a[1];
        if (screen && screen->type == MainType::Special) {
            screen->videoChannel = channel;
            if (channel > 0) {
                setTextureMovieIndex(*screen, add(channel, 1));
            } else if (channel && unsigned(~channel) < data.objects.videoLists.size()) {
                auto& list = data.objects.videoLists[~channel];
                setTextureMovieIndex(*screen,
                                     list.empty() ? 0 : add(list[randomInteger(int(list.size()))], 1));
            } else {
                setTextureMovieIndex(*screen, 0);
            }
            screen->videoAssignment = 0;
            screen->flags2 &= ~0x400000u;
        }
    } else if (command == 0x169) {
        int i = findVideo(data.objects, a[0]);
        if (auto* v = definition(data.objects, i)) {
            show(movies, a[1], *v, true);
        }
        result = i;
    } else if (command == 0x16a) {
        if (auto* v = definition(data.objects, a[0]); v && movies) {
            movies->stopOn(a[1], v->movie);
        }
    } else if (command == 0x16b) {
        if (simulationEnabled) {
            for (auto* s : unlinked()) {
                if (s->type == MainType::Space) {
                    auto* v = definition(data.objects, s->videoIndex);
                    if (a[0] && movies && v) {
                        movies->stopOn(kBillboardTexture, v->movie);
                    }
                    s->videoPaused = a[0] != 0;
                }
            }
        }
    } else if (auto* v = definition(data.objects, findVideo(data.objects, a[0]))) {
        auto out = story::makeArray();
        out->elements = {v->movie, v->start[0], v->start[1], v->start[2], v->end[0], v->end[1], v->end[2]};
        result = std::move(out);
    }
    return story::NativeResult{story::NativeAction::Return, std::move(result)};
}

// Linux 0x0811da90 | Windows 0x00465030
void SectorWorld::updateSectorVideo(SectorObject& space) {
    const auto& database = data.objects;
    auto* previous = definition(database, space.videoIndex);
    bool playing =
        !space.videoPaused && movies && previous && movies->playingOn(kBillboardTexture, previous->movie);
    Screens visible;
    Screens assigned;
    Screens owned;
    Screens mirrors;
    auto byDistance = [&](Screens& list, SectorObject& screen) {
        int distance = distanceToSectorCamera(screen, true);
        auto at = std::lower_bound(list.begin(), list.end(), distance, [&](const SectorObject* item, int n) {
            return sub(0, distanceToSectorCamera(*item, true)) > sub(0, n);
        });
        list.insert(at, &screen);
    };
    for (auto& group : space.children) {
        for (std::size_t i = 0; i < group.size(); ++i) {
            auto& object = *group[i];
            if (object.flags & SectorObject::PendingRemoval) {
                continue;
            }
            if (!space.videoPaused && object.type == MainType::Special && object.videoChannel) {
                if (object.videoAssignment) {
                    if (playing) {
                        byDistance(assigned, object);
                        if (object.flags2 & 0x400000) {
                            byDistance(owned, object);
                        } else {
                            mirrors.push_back(&object);
                        }
                    } else {
                        setTextureMovieIndex(object, add(engine3d::wrappingAbs(object.videoAssignment), 1));
                        object.videoAssignment = 0;
                        object.flags2 &= ~0x400000u;
                    }
                }
                if (withinAnimationRange(object, true)) {
                    byDistance(visible, object);
                }
            }
            if (object.parent && (object.flags2 & SectorObject::HasDetailCut)) {
                updateDetailLevel(object, false, false);
            }
        }
    }
    unsigned nearby = std::min<std::size_t>(5, visible.size());
    unsigned oldNearby = std::min<std::size_t>(5, assigned.size());
    if (space.videoPaused ||
        (oldNearby == nearby && std::equal(visible.begin(), visible.begin() + nearby, assigned.begin()))) {
        return;
    }
    for (auto* s : assigned) {
        s->videoAssignment = s->videoAssignment < 0 ? 0 : sub(0, s->videoAssignment);
    }

    std::vector<Candidate> candidates(database.videos.size());
    constexpr int kMaximum = std::numeric_limits<int>::max();
    int best = 0;
    bool anyFull = false;
    for (std::size_t v = 0; v < database.videos.size(); ++v) {
        auto& video = database.videos[v];
        auto& c = candidates[v];
        int count = channels(video);
        // ORIGINAL_BEHAVIOR: A one-channel video only checks the nearest screen.
        // A matching channel on a farther screen cannot qualify that video.
        int checked = std::min(int(nearby), count);
        for (int slot = 0; slot < count; ++slot) {
            auto& found = c.screens[slot];
            int channel = video.channels[slot];
            for (int j = 0; j < checked; ++j) {
                auto* screen = visible[j];
                if (screen->videoAssignment && sub(0, screen->videoAssignment) == channel) {
                    found = screen;
                    break;
                }
            }
            for (int j = 0; j < checked && !found; ++j) {
                auto* screen = visible[j];
                int selector = screen->videoChannel;
                if (selector > 0) {
                    if (selector == channel) {
                        found = screen;
                    }
                } else if (selector && unsigned(~selector) < database.videoLists.size()) {
                    auto& options = database.videoLists[~selector];
                    if (std::ranges::find(options, channel) != options.end() &&
                        std::find(c.screens.begin(), c.screens.begin() + slot, screen) ==
                            c.screens.begin() + slot) {
                        found = screen;
                    }
                }
            }
            if (!found) {
                continue;
            }
            anyFull |= ++c.matches == count;
            if (c.score != kMaximum) {
                int dist = distanceToSectorCamera(*found, true);
                if (dist && kMaximum / dist <= sub(kMaximum, c.score)) {
                    c.score = add(c.score, kMaximum / dist);
                } else {
                    c.score = kMaximum;
                }
            }
        }
        best = std::max(best, c.score);
    }
    bool change = !playing || (previous ? candidates[space.videoIndex].score != best : best > 0);
    if (change) {
        if (previous && movies) {
            movies->stopOn(kBillboardTexture, previous->movie);
        }
        std::vector<int> ties;
        for (unsigned idx = 0; idx < candidates.size(); ++idx) {
            auto& c = candidates[idx];
            if (c.score == best && (!anyFull || c.matches == channels(database.videos[idx]))) {
                ties.push_back(int(idx));
            }
        }
        space.videoIndex = ties.empty()       ? -1
                           : ties.size() == 1 ? ties.front()
                                              : ties[randomInteger(int(ties.size()))];
    }
    auto* selected = definition(database, space.videoIndex);
    if (selected) {
        auto& winner = candidates[space.videoIndex];
        for (int slot = 0; slot < channels(*selected); ++slot) {
            if (auto* s = winner.screens[slot]) {
                if (s->videoAssignment) {
                    setTextureMovieIndex(*s, add(engine3d::wrappingAbs(s->videoAssignment), 1));
                }
                s->videoAssignment = selected->channels[slot];
                if (s->videoAssignment) {
                    showTile(data, *s, slot + 1, channels(*selected));
                }
                s->flags2 |= 0x400000;
            }
        }
    }
    auto matchingSlot = [&](const SectorObject& s) {
        if (selected) {
            for (int slot = 0; slot < channels(*selected); ++slot) {
                auto* a = candidates[space.videoIndex].screens[slot];
                if (a && a->videoChannel == s.videoChannel) {
                    return slot;
                }
            }
        }
        return -1;
    };
    auto restore = [&](SectorObject& s) {
        setTextureMovieIndex(s, sub(1, s.videoAssignment));
        s.videoAssignment = 0;
        s.flags2 &= ~0x400000u;
    };
    for (auto* s : owned) {
        if (s->videoAssignment < 0) {
            restore(*s);
        }
    }
    for (auto* s : mirrors) {
        if (s->videoAssignment < 0) {
            if (matchingSlot(*s) >= 0) {
                s->videoAssignment = sub(0, s->videoAssignment);
            } else {
                restore(*s);
            }
        }
    }
    if (selected) {
        for (auto* s : visible) {
            if (s->videoAssignment <= 0) {
                int slot = matchingSlot(*s);
                if (slot >= 0) {
                    showTile(data, *s, slot + 1, channels(*selected));
                    s->videoAssignment = selected->channels[slot];
                }
            }
        }
        if (change) {
            show(movies, kBillboardTexture, *selected, false);
        }
    }
}
} // namespace x3fl::sector

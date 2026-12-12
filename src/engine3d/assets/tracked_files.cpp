#include "tracked_files.hpp"

#include "body_store.hpp"
#include "engine3d/scene/scene_graph.hpp"
#include "table_scenes.hpp"

#include <cstdio>

namespace x3fl::engine3d {
namespace {
// B3DB_ClearTrackedFileNames. Linux 0x08063030 | Windows 0x00485ff0
void clear(TrackedFiles::Paths& paths) {
    for (auto key = paths.nextKey(); key;) {
        auto next = paths.nextKey(key);
        paths.remove(key);
        key = next;
    }
}

template <class Load>
bool readLines(const vfs::AssetStore& assets, std::string_view filename, const char* pattern, Load load) {
    auto bytes = assets.readRaw(filename);
    if (!bytes) {
        return false;
    }
    std::string text(bytes->begin(), bytes->end());
    std::size_t begin = 0;
    while (begin < text.size()) {
        auto end = text.find_first_of("\r\n", begin);
        if (end != text.npos) {
            text[end] = 0;
        }
        int id{};
        if (std::sscanf(text.c_str() + begin, pattern, &id) == 1) {
            load(id);
        }
        if (end == text.npos) {
            break;
        }
        begin = end + 1;
    }
    return true;
}
}

// B3DB_InitState, B3D_LoadBody, J3D_LoadCut. Linux 0x0805f930, 0x08081b00, 0x08090c80
// Windows 0x00482ad0, 0x004a1f40, 0x004af000
TrackedFiles::TrackedFiles(const vfs::AssetStore& assets, SceneGraph& graph, BodyStore& bodies,
                           TableScenes& cuts)
    : assets_(assets), graph_(graph), bodies_(bodies), scenes_(cuts) {
    bodies_.trackBodyPath = [this](Word id, std::string_view path, bool binary) {
        if (graph_.flags & 0x20) {
            (binary ? binaryBodies_ : textBodies_).add(id, std::string(path));
        }
    };
    scenes_.trackCutPath = [this](Word id, std::string_view path) {
        if (graph_.flags & 0x20) {
            cuts_.add(id, std::string(path));
        }
    };
}

// B3DB_TrackBodyLoad. Linux 0x08062f80 | Windows retained the flag test at 0x004a1f40 and 0x004af000
void TrackedFiles::trackBodyLoad(bool enabled) {
    if (enabled) {
        if (graph_.flags & 0x20) {
            return;
        }
        clear(binaryBodies_);
        clear(textBodies_);
        clear(cuts_);
        graph_.flags |= 0x20;
    } else {
        graph_.flags &= ~0x20u;
    }
}

// B3DB_LoadTrackedBodies. Linux 0x08063090 | Windows routine removed from retail image
bool TrackedFiles::loadTrackedBodies(std::string_view file) {
    // ORIGINAL_BEHAVIOR: Preload accepts the uppercase V prefix; capture records fully qualified objects paths.
    return readLines(assets_, file, "V\\%d", [this](int id) { bodies_.load(id); });
}

// B3DB_LoadTrackedCuts. Linux 0x080631b0 | Windows routine removed from retail image
bool TrackedFiles::loadTrackedCuts(std::string_view file) {
    return readLines(assets_, file, "cut\\%d", [this](int id) {
        if (id <= 6599) {
            scenes_.loadCut(id);
        }
    });
}
} // namespace x3fl::engine3d

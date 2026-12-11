#pragma once
#include "../system/hash_table.hpp"

#include <string>
#include <string_view>

namespace x3fl::vfs {
class AssetStore;
}

namespace x3fl::engine3d {
class SceneGraph;
class BodyStore;
class TableScenes;

class TrackedFiles {
public:
    using Paths = system::HashTable<std::string>;
    TrackedFiles(const vfs::AssetStore& assets, SceneGraph& graph, BodyStore& bodies, TableScenes& cuts);
    void trackBodyLoad(bool enabled);
    bool loadTrackedBodies(std::string_view file);
    bool loadTrackedCuts(std::string_view file);

    const Paths& binaryBodyPaths() const {
        return binaryBodies_;
    }

    const Paths& textBodyPaths() const {
        return textBodies_;
    }

    const Paths& cutPaths() const {
        return cuts_;
    }

private:
    const vfs::AssetStore& assets_;
    SceneGraph& graph_;
    BodyStore& bodies_;
    TableScenes& scenes_;
    Paths binaryBodies_;
    Paths textBodies_;
    Paths cuts_;
};
} // namespace x3fl::engine3d

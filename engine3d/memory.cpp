#include "body_store.hpp"
#include "scene_jobs.hpp"

namespace x3fl::engine3d {

// B3DB_CountBodyUsesRecursive. Linux 0x080632d0 | Windows 0x00486090
void ResourceCatalog::countBodyUses(const SceneJobs& jobs) {
    for (auto& b : bodies_) {
        b.usage = 0;
    }
    auto count = [&](const SceneInstance& node) {
        auto index = bodyIndex(node.bodyId);
        if (hasBody(index)) {
            bodies_[index].usage = add(bodies_[index].usage, 1);
        }
    };
    for (auto* root : jobs.detached) {
        visitInstanceTree(*root, count);
    }
    // ORIGINAL_BEHAVIOR: The flush skips the separate list of attached cameras and their children.
    for (auto* scene : jobs.scenes) {
        for (auto* root : scene->instances) {
            visitInstanceTree(*root, count);
        }
    }
}

Word ResourceCatalog::bodyUses(Word id) const {
    auto index = bodyIndex(id);
    return hasBody(index) ? bodies_[index].usage : -1;
}

// B3D_DumpUsedBodies. Linux 0x080634a0 | Windows flush-only at 0x004b2b88
void ResourceCatalog::visitUsedBodies(const std::function<void(Word, Word)>& report) const {
    for (Word index = 0; hasBody(index); ++index) {
        if (auto uses = bodies_[index].usage) {
            report(bodyNumber(index), uses);
        }
    }
}

// B3D_MemoryFlush. Linux 0x08063360 | Windows 0x00486110
void BodyStore::flushUnused(const SceneJobs& jobs, const std::function<void(Word, Word)>& reportUsage) {
    catalog_.countBodyUses(jobs);
    for (auto it = bodies_.begin(); it != bodies_.end();) {
        if (catalog_.bodyUses(it->id) == 0) {
            removeSceneBatches(it->id);
            byId_.erase(it->id);
            it = bodies_.erase(it);
        } else {
            ++it;
        }
    }
    if (reportUsage) {
        catalog_.visitUsedBodies(reportUsage);
    }
}

} // namespace x3fl::engine3d

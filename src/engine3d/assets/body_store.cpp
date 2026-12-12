#include "body_store.hpp"

#include "engine3d/render/scene_buffers.hpp"
#include "engine3d/scene/scene_jobs.hpp"

#include <algorithm>

namespace x3fl::engine3d {

BodyStore::BodyStore(const vfs::AssetStore& assets, ResourceCatalog& catalog, RenderDefinitions& definitions,
                     int language)
    : assets_(assets), catalog_(catalog), definitions_(definitions), language_(language) {}

Word BodyStore::resolveBody(std::string_view name) {
    return catalog_.bodyId(name);
}

Word BodyStore::resolveCut(std::string_view name) {
    return catalog_.cutId(name);
}

bool BodyStore::bodyExists(Word id) const {
    return find(id) != nullptr;
}

void BodyStore::clear() {
    for (const auto& body : bodies_) {
        removeSceneBatches(body.id);
    }
    byId_.clear();
    bodies_.clear();
}

std::shared_ptr<SceneBuffers> BodyStore::createSceneBuffers() {
    auto buffers = std::make_shared<SceneBuffers>();
    std::erase_if(sceneBuffers_, [](const auto& entry) { return entry.expired(); });
    sceneBuffers_.emplace_back(buffers);
    return buffers;
}

// B3DB_RemoveBodyFromSceneBatches. Linux 0x08062f10 | Windows 0x00485fa0
void BodyStore::removeSceneBatches(Word id) {
    for (auto& entry : sceneBuffers_) {
        if (auto scene = entry.lock()) {
            scene->removeBody(id);
        }
    }
}

// Linux 0x0807a380 | Windows 0x00499d90
ModelBody* BodyStore::find(Word id) const {
    auto entry = byId_.find(id);
    return entry == byId_.end() ? nullptr : &*entry->second;
}

// B3DB_CanLoadBody. Linux 0x08064370 | Windows 0x00486f00
bool BodyStore::canLoad(Word id) {
    // ORIGINAL_BEHAVIOR: Embedded body IDs pass this check even before their cut supplies the geometry.
    return id >= 100000 || (id >= 0 && !catalog_.bodyLoadFailure(id) && load(id));
}

// Linux 0x0807bb90, 0x0807ee20 | Windows 0x0049b320, 0x0049e000 (append to loaded body list)
ModelBody* BodyStore::install(ModelBody&& body) {
    auto entry = bodies_.insert(bodies_.end(), std::move(body));
    byId_[entry->id] = entry;
    return &*entry;
}

// Linux 0x0807d990, 0x08081a80 | Windows inlined into J3D_LoadCutBin and J3D_LoadCut2
bool BodyStore::loadEmbeddedBody(Word id, std::span<const std::uint8_t> bytes, bool binary,
                                 std::string_view name) {
    const bool dummy = catalog_.bodyIsDummy(id) != 0;
    auto source = catalog_.bodyFilename(id, true);
    if (source.empty()) {
        source = "v\\";
    }
    auto body = binary
                    ? readBinaryBody(bytes, id, dummy, definitions_, report)
                    : readTextBody(bytes, id, dummy, definitions_, report, &workspace_, "objects\\" + source);
    if (!body) {
        return false;
    }
    if (binary && !name.empty()) {
        body->name = name;
    }
    install(std::move(*body));
    return true;
}

// Linux 0x08081b00 | Windows 0x004a1f40
ModelBody* BodyStore::load(Word id) {
    if (id < 0) {
        return nullptr;
    }
    auto* result = find(id);
    if (!result) {
        if (catalog_.bodyLoadFailure(id)) {
            return nullptr;
        }
        auto filename = catalog_.bodyFilename(id, true);
        if (filename.empty()) {
            return nullptr;
        }
        auto stem = "objects\\" + filename;
        auto data = assets_.readPreferred(stem, "pbb bob pbd bod", language_);
        if (data) {
            bool binary = data->size() >= 3 && std::equal(data->begin(), data->begin() + 3, "BOB");
            if (trackBodyPath && id) {
                trackBodyPath(id, stem + (binary ? ".pbb" : ".pbd"), binary);
            }
            bool dummy = catalog_.bodyIsDummy(id) != 0;
            auto body = binary ? readBinaryBody(*data, id, dummy, definitions_, report)
                               : readTextBody(types::terminateUnpackedText(*data), id, dummy, definitions_,
                                              report, &workspace_, stem);
            if (body && !binary && (convertTextBodies || writeConvertedBinary)) {
                if (writeConvertedBinary) {
                    writeConvertedBinary(*body);
                } else {
                    B3D_SaveBodyBin(*body);
                }
                if (updateMovies) {
                    updateMovies();
                }
            }
            if (body && !body->meshes.empty()) {
                result = install(std::move(*body));
            }
        }
        if (!result) {
            catalog_.setBodyLoadFailure(id, 1);
            return nullptr;
        }
    }
    result->unusedSince = 0;
    // ORIGINAL_BEHAVIOR: Every lookup replaces the coarsest LOD's face materials with 1157 for
    // legacy multimaterial bodies with at least four LODs.
    if (!(result->flags & ModelBody::LocalMaterials) && result->meshes.size() > 3 &&
        result->materials.size() > 1) {
        for (auto& part : result->meshes.back().parts) {
            for (auto& group : part.groups) {
                group.material = 1157;
            }
        }
    }
    return result;
}

// Linux 0x08079f20 | Windows 0x004998d0
void BodyStore::release(ModelBody& body) {
    removeSceneBatches(body.id);
    byId_.erase(body.id);
    auto it = std::find_if(bodies_.begin(), bodies_.end(), [&](auto& other) { return &other == &body; });
    if (it != bodies_.end()) {
        bodies_.erase(it);
    }
}

// B3D_EvictUnusedBodies. Linux 0x08082340 | Windows 0x004a23c0
void BodyStore::evictUnused(Word gameClock, Word threshold) {
    for (auto it = bodies_.begin(); it != bodies_.end();) {
        if (it->unusedSince && static_cast<std::uint32_t>(it->id) <= 99999 &&
            sub(gameClock, it->unusedSince) > threshold) {
            removeSceneBatches(it->id);
            byId_.erase(it->id);
            it = bodies_.erase(it);
        } else {
            ++it;
        }
    }
}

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

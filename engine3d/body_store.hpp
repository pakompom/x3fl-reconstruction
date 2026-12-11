#pragma once

#include "../vfs/asset_store.hpp"
#include "body_workspace.hpp"
#include "cut_scene.hpp"
#include "model.hpp"

#include <functional>
#include <list>
#include <unordered_map>

namespace x3fl::engine3d {

class SceneBuffers;

class BodyStore final : public SceneResources {
public:
    BodyStore(const vfs::AssetStore& assets, ResourceCatalog& catalog, RenderDefinitions& definitions,
              int language = 44);
    ModelBody* find(Word id) const;
    ModelBody* load(Word id);
    bool canLoad(Word id);
    void release(ModelBody& body);

    void releaseEmbeddedBody(Word id) override {
        if (auto* body = find(id)) {
            release(*body);
        }
    }

    void clear();
    std::shared_ptr<SceneBuffers> createSceneBuffers();

    void reserveBodyWorkspace() {
        workspace_.reserve();
    }

    bool convertTextBodies{};
    bool B3D_SaveBodyBin(const ModelBody& body) const;
    void B3DB_ConvertAllBodiesToBinary();
    void evictUnused(Word gameClock, Word threshold);
    void flushUnused(const SceneJobs& jobs, const std::function<void(Word, Word)>& reportUsage = {});

    ResourceCatalog& catalog() {
        return catalog_;
    }

    RenderDefinitions& rendering() {
        return definitions_;
    }

    Word resolveBody(std::string_view name) override;
    Word resolveCut(std::string_view name) override;
    bool bodyExists(Word id) const override;
    bool loadEmbeddedBody(Word id, std::span<const std::uint8_t> bytes, bool binary,
                          std::string_view displayName) override;
    Diagnostic report{};
    std::function<void(Word, std::string_view, bool binary)> trackBodyPath;
    std::function<void(const ModelBody&)> writeConvertedBinary;
    std::function<void()> updateMovies;

private:
    const vfs::AssetStore& assets_;
    ResourceCatalog& catalog_;
    RenderDefinitions& definitions_;
    int language_;
    BodyLoadWorkspace workspace_;
    std::list<ModelBody> bodies_;
    std::unordered_map<Word, std::list<ModelBody>::iterator> byId_;
    std::vector<std::weak_ptr<SceneBuffers>> sceneBuffers_;
    void removeSceneBatches(Word id);
    ModelBody* install(ModelBody&& body);
};

} // namespace x3fl::engine3d

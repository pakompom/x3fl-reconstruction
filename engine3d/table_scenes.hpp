#pragma once

#include "../types/object_types.hpp"
#include "../vfs/asset_store.hpp"
#include "cut_scene.hpp"
#include "load_workspace.hpp"
#include "resource_catalog.hpp"

#include <functional>
#include <map>

namespace x3fl::engine3d {

// SA_BuildObjectCutScene stores one pointer to the animated dummy per port. Repeated
// references represent distinct ports. The index survives reallocations of the type table.
struct DockPortDefinitions {
    std::vector<std::size_t> animatedDummies;
    Word combinedFlags{};
};

struct EmbeddedBody {
    std::vector<std::uint8_t> bytes;
    std::string name;
    bool binary{};
};

class TableScenes final : public types::SceneHost, private SceneResources {
public:
    TableScenes(const vfs::AssetStore& assets, ResourceCatalog& catalog, const types::ObjectDatabase& types,
                int language = 44);

    Word bodyId(std::string_view name) override;
    Word cutId(std::string_view name) override;
    const Cut* loadAnimation(const types::Cut& scene) override;
    void buildDockPorts(types::MainType type, Word subtype, const types::Cut& scene) override;
    void scanComponentBodies(types::ComponentGroups&, std::unordered_set<Word>& seen, Word body,
                             Word cut) override;
    void deriveShipCockpitsAndGuns(types::Ship& ship, const types::Body& mainBody) override;
    Cut* loadCut(Word id);
    void freeCut(Word id);
    void freeAllCuts();
    Cut* findLoadedCut(Word id);
    const Cut* findLoadedCut(Word id) const;
    const DockPortDefinitions* dockPorts(types::MainType type, Word subtype) const;
    const EmbeddedBody* embeddedBody(Word id) const;
    void clear();

    void reserveCutKeys() {
        keys_.reserve();
    }

    const auto& loadedCuts() const {
        return cuts_;
    }

    void clearDockPorts() {
        ports_.clear();
    }

    Diagnostic report{};
    std::function<void()> updateMovies;
    std::function<void(Word, std::string_view)> trackCutPath;
    std::function<void(Cut&, DockPortDefinitions&)> buildDefinitionScene;
    std::function<void(Word exclusiveMaximum)> consumeRandom;
    // An installed mesh backend owns embedded bodies. With no backend, retain the original
    // body records for deferred mesh decoding by a consumer.
    SceneResources* meshBackend{};

private:
    const vfs::AssetStore& assets_;
    ResourceCatalog& catalog_;
    CutLoadWorkspace keys_;
    const types::ObjectDatabase& types_;
    int language_;
    std::map<Word, Cut> cuts_;
    std::map<Word, Cut> unloadedCuts_;
    std::map<Word, EmbeddedBody> embedded_;
    std::map<std::pair<types::MainType, Word>, DockPortDefinitions> ports_;

    Word resolveBody(std::string_view name) override;
    Word resolveCut(std::string_view name) override;
    bool bodyExists(Word id) const override;
    void releaseEmbeddedBody(Word id) override;
    bool loadEmbeddedBody(Word id, std::span<const std::uint8_t> bytes, bool binary,
                          std::string_view name) override;
    Word idOf(const types::Body& body);
    Word idOf(const types::Cut& cut);
    bool collectPort(const MotionPath& path, DockPortDefinitions& ports, std::vector<Word>& ancestry);
    const types::BodyComponents* components(Word body, std::size_t kind);
};

} // namespace x3fl::engine3d

#pragma once

#include "engine3d/assets/body_store.hpp"
#include "engine3d/assets/render_definitions.hpp"
#include "engine3d/assets/table_scenes.hpp"
#include "engine3d/assets/tracked_files.hpp"
#include "engine3d/scene/scene_graph.hpp"
#include "engine3d/scene/texture_animations.hpp"
#include "system/random.hpp"

namespace x3fl {

// Resource state shared by the startup, game-object and scene loaders.
class GameData {
public:
    explicit GameData(std::filesystem::path assetRoot, int language = 44,
                      system::RandomABI abi = system::kNativeRandomABI);
    GameData(const GameData&) = delete;
    GameData& operator=(const GameData&) = delete;

    int language() const {
        return language_;
    }

    void B3DB_InitCatalogs(const types::Report& report = {});
    void B3D_LoadMaterialAndInterfaceResources(const types::Report& report = {});
    int registerDockTunnelBody();
    void loadDefinitions(const types::Report& report = {});

    system::GameRandom random;
    vfs::AssetStore assets;
    engine3d::ResourceCatalog models;
    engine3d::RenderDefinitions rendering;
    engine3d::TextureAnimations animations;
    engine3d::BodyStore bodies;
    engine3d::SceneGraph graph;
    types::ObjectDatabase objects;
    engine3d::TableScenes scenes;
    engine3d::TrackedFiles trackedFiles;

private:
    int language_;
    void readDefinition(std::string_view stem, const std::function<bool(types::EgoReader*)>& parse,
                        const types::Report& report);
    void readTypesFile(std::string_view stem, const std::function<void(types::EgoReader*)>& consume) const;
    void reloadLensflaresAndDummies();
};

} // namespace x3fl

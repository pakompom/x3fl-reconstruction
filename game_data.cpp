#include "game_data.hpp"

#include "game_profile.hpp"
#include "sector/sector_world.hpp"

#include <utility>

namespace x3fl {

GameData::GameData(std::filesystem::path root, int language, save::RandomABI abi)
    : random(abi), assets(std::move(root)), models(engine3d::ResourceCatalog::Initialization::Deferred),
      bodies(assets, models, rendering, language), graph(bodies), scenes(assets, models, objects, language),
      trackedFiles(assets, graph, bodies, scenes), language_(language) {
    graph.textureAnimations = &animations;
    scenes.meshBackend = &bodies;
    models.reloadLensflaresAndDummies = [this] { reloadLensflaresAndDummies(); };
    scenes.buildDefinitionScene = [this](auto& cut, auto& ports) {
        sector::buildDockPortDefinitions(*this, cut, ports);
    };
}

// B3DB_OpenTypesFile. Linux 0x08065630 | Windows 0x00488260
void GameData::readTypesFile(std::string_view stem,
                             const std::function<void(types::EgoReader*)>& consume) const {
    auto data = assets.readPreferred(gamePath("types/") + std::string(stem), "pck txt", language_);
    if (!data) {
        consume(nullptr);
        return;
    }
    types::EgoReader input(types::terminateUnpackedText(*data));
    consume(&input);
}

// Linux 0x08064b00 | Windows 0x004875e0
void GameData::reloadLensflaresAndDummies() {
    readTypesFile("Lensflares", [&](auto* input) { rendering.readLensflares(input, models); });
    readTypesFile("BodyDummies", [&](auto* input) { models.readBodyDummies(input); });
}

void GameData::readDefinition(std::string_view stem, const std::function<bool(types::EgoReader*)>& parse,
                              const types::Report& report) {
    readTypesFile(stem, [&](auto* input) {
        if (!parse(input) && report) {
            report("Could not load " + gamePath("types/") + std::string(stem));
        }
    });
}

// Linux 0x08067ba0 | Windows 0x0048aac0
void GameData::B3DB_InitCatalogs(const types::Report& report) {
    graph.reset(true);
    scenes.clear();
    bodies.clear();
    models.resetDefinitions();
    rendering = {};
    readDefinition("BodyData", [&](auto* input) { return models.readBodyDefinitions(input); }, report);
    readDefinition("CutData", [&](auto* input) { return models.readCutDefinitions(input); }, report);
    readDefinition("LightTypes", [&](auto* input) { return rendering.readLights(input); }, report);
    readDefinition("Particles3", [&](auto* input) { return rendering.readParticles(input); }, report);
    reloadLensflaresAndDummies();
    bodies.reserveBodyWorkspace();
    scenes.reserveCutKeys();
    // ORIGINAL_BEHAVIOR: InitCatalogs performs the archive masking pass twice in succession.
    assets.fixModelCatalogs();
    assets.fixModelCatalogs();
}

// Linux 0x08087450 | Windows 0x004a6ef0
void GameData::B3D_LoadMaterialAndInterfaceResources(const types::Report& report) {
    readDefinition("Materials", [&](auto* input) { return rendering.readMaterials(input); }, report);
    animations.load(assets, rendering, language_, report);
    readDefinition("IconData", [&](auto* input) { return rendering.readIcons(input); }, report);
    readDefinition("Skins", [&](auto* input) { return rendering.readSkins(input); }, report);
}

// SA_InitSectorManager. Linux 0x080e7c20 | Windows 0x0043dc30
int GameData::registerDockTunnelBody() {
    return models.bodyId("stations/docks/dock_tunnel");
}

// Resource sequence in CL_GameMain. Linux 0x08052fd0 | Windows 0x00476c60
void GameData::loadDefinitions(const types::Report& report) {
    B3DB_InitCatalogs(report);
    B3D_LoadMaterialAndInterfaceResources(report);
    registerDockTunnelBody();
    objects.load(assets, &scenes, report, language_);
}

} // namespace x3fl

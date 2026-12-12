#include "input.hpp"

#include "../../game_profile.hpp"
#include "../../vfs/asset_store.hpp"

namespace x3fl::story::aot {

std::vector<Program> loadPrograms(const std::filesystem::path& root, const LoadHooks& hooks) {
    vfs::AssetStore assets(root);
    std::vector<Program> programs;
    for (const std::string name : {"x3config", "x3intro", "x3story", "x3galedit"}) {
        const auto stem = storyPath(name);
        const auto bytes = assets.readPreferred(stem, "obj");
        if (!bytes) {
            throw StoryFormatError("cannot read " + stem + ".obj under " + root.string());
        }
        const auto& groups = name == "x3config" ? configurationNativeGroups() : shippedNativeGroups();
        programs.push_back(Program::load(*bytes, name, groups, hooks));
    }
    return programs;
}

} // namespace x3fl::story::aot

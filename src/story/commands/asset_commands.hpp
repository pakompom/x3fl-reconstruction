#pragma once

#include "story/runtime.hpp"
#include "text/text_database.hpp"
#include "vfs/asset_store.hpp"

namespace x3::story {

#ifndef _WIN32
void setLaunchArguments(std::span<const char* const> argv);
#endif
int gameLanguage(const vfs::AssetStore& assets);
std::string formatStoryValue(const Program& program, const Value& value, int depth, int limit);
std::string formatAssetString(const Program& program, std::string_view format, std::span<const Value> values);
std::string formatTemporaryAssetString(const Program& program, std::string_view format,
                                       std::span<const Value> values);

// Return nullopt to let a larger game host handle groups and commands outside this subsystem.
std::optional<NativeResult> dispatchAssetCommand(const Program& program, const vfs::AssetStore& assets,
                                                 text::TextDatabase& texts, std::uint16_t group,
                                                 std::uint16_t command, std::span<Value> arguments,
                                                 const std::filesystem::path* userDirectory = nullptr);

// Retains the imported language, program, root variables and task result until the
// caller is finished with this config location. Native startup unloads it after its config UI.
class GameConfig {
public:
    explicit GameConfig(const vfs::AssetStore& assets, std::optional<int> languageOverride = {},
                        const std::filesystem::path* userDirectory = nullptr);
    GameConfig(const GameConfig&) = delete;
    GameConfig& operator=(const GameConfig&) = delete;

    const Program& program() const {
        return program_;
    }

    const Runtime& runtime() const {
        return runtime_;
    }

    const text::TextDatabase& texts() const {
        return texts_;
    }

    const Task& initTask() const {
        return *init_;
    }

private:
    text::TextDatabase texts_;
    Program program_;
    Runtime runtime_;
    TaskHandle init_;
};

} // namespace x3::story

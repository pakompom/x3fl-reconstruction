#pragma once

#include "asset_commands.hpp"

namespace x3fl::story {

class FileCommands {
public:
    void clearLocation() {
        handles_.clearEntries();
    }

    std::optional<NativeResult> dispatch(const Program& program, const vfs::AssetStore& assets,
                                         text::TextDatabase& texts, std::uint16_t command,
                                         std::span<const Value> args, const std::filesystem::path* userDir);

private:
    struct Close {
        void operator()(std::FILE* file) const {
            std::fclose(file);
        }
    };

    struct File {
        std::unique_ptr<std::FILE, Close> stream;
        bool catalog{};
    };

    system::HashTable<File> handles_;
};

} // namespace x3fl::story

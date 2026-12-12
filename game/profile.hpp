#pragma once

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace x3fl {

enum class GameEdition { TC, AP, FL };

struct GameProfile {
    GameEdition edition;
    const char* name;
    const char* title;
    const char* version;
    const char* prefix;
    std::uint32_t steamAppId;

    std::string_view code() const {
        return std::string_view(name).substr(2);
    }

    std::string registryKey() const {
        return std::string("Software\\EGOSOFT\\") + name;
    }
};

inline constexpr GameProfile kGames[] = {
    {GameEdition::FL, "X3FL", "X3: Farnham's Legacy", "1.3", "addon2/", 483330},
    {GameEdition::AP, "X3AP", "X3: Albion Prelude", "3.3", "addon/", 201310},
    {GameEdition::TC, "X3TC", "X3: Terran Conflict", "3.4", "", 2820},
};

// Choose once before creating any platform services, asset stores or Story runtimes.
// The offline compiler can select a different profile between complete sets of programs.
namespace detail {
inline const GameProfile* selectedGame = &kGames[0];
}

inline const GameProfile& gameProfile() {
    return *detail::selectedGame;
}

inline GameEdition gameEdition() {
    return gameProfile().edition;
}

inline bool gameInstalled(const std::filesystem::path& root, const GameProfile& game) {
    auto hasBaseCatalog = [](const auto& directory) {
        return std::filesystem::is_regular_file(directory / "01.cat") &&
               std::filesystem::is_regular_file(directory / "01.dat");
    };
    return hasBaseCatalog(root) && (game.edition == GameEdition::TC || hasBaseCatalog(root / game.prefix));
}

inline void selectGame(const std::filesystem::path& root, std::string_view requested = {}) {
    std::string name(requested);
    for (auto& c : name) {
        if (c >= 'a' && c <= 'z') {
            c -= 'a' - 'A';
        }
    }
    for (const auto& game : kGames) {
        if (!name.empty() && name != game.code() && name != game.name) {
            continue;
        }
        if (gameInstalled(root, game)) {
            detail::selectedGame = &game;
            return;
        }
        if (!name.empty()) {
            throw std::invalid_argument(std::string(game.name) + " catalogs missing in " + root.string());
        }
    }
    if (name.empty()) {
        throw std::invalid_argument("No X3 installation found in " + root.string());
    }
    throw std::invalid_argument("Expected -game tc, -game ap or -game fl");
}

inline std::string gamePath(std::string_view relative) {
    return std::string(gameProfile().prefix).append(relative);
}

// AP mounts its own catalogs over TC's L/ names. Only FL moved Story and res.dat.
inline std::string storyPath(std::string_view name) {
    return std::string(gameEdition() == GameEdition::FL ? "addon2/L/" : "L/").append(name);
}

} // namespace x3fl

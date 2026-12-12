#include "game_stats.hpp"

#include "api_context.hpp"
#include "client/game.hpp"
#include "game/profile.hpp"
#include "story/native/native_commands.hpp"

#include <array>
#include <cstdio>
#include <cstring>

namespace x3::steam {
namespace {

// The SDK's CCallbackBase has three virtual slots followed by its registration byte and callback ID.
struct Callback {
    virtual void Run(void* payload) {
        if (receive) {
            receive(payload);
        }
    }

    virtual void Run(void* payload, bool, std::uint64_t) {
        Run(payload);
    }

    virtual int GetCallbackSizeBytes() {
        return size;
    }

    std::uint8_t flags{};
    int number{};
    int size{};
    std::function<void(const void*)> receive;
};

template <class T> T read(const void* bytes, unsigned offset) {
    T value;
    std::memcpy(&value, static_cast<const char*>(bytes) + offset, sizeof(value));
    return value;
}
}

struct GameStats::Impl {
    SteamLibrary lib;
    SteamAPIContext context;
    void* user{};
    void* stats{};
    void* utils{};
    std::uint32_t gameId{};
    bool opened{};
    bool ready{};
    bool requested{};
    bool dirty{};
    bool resetPending{};
    bool resetAchievements{};
    bool inTextCallback{};
    std::function<void(bool)> eventCallback;
    std::function<void(bool, bool)> textCallback;
    std::array<Callback, 4> callbacks;
    client::Game* game{};

    // SteamStats_HasInterfaces. Linux 0x081a0240 | Windows 0x00511fc0
    bool hasInterfaces() const {
        return user && stats && utils;
    }

    // SteamStats_OnUserStatsReceived. Linux 0x081a1130 | Windows 0x00512380
    void receiveStats(std::uint64_t id, int result) {
        if (!hasInterfaces() || id != gameId) {
            return;
        }
        if (result == 1) {
            ready = true;
            if (resetPending) {
                reset(false);
            }
        } else if (result == 3 && !ready) {
            requested = false;
        }
    }

    // SteamStats_OnUserStatsStored. Linux 0x081a11e0 | Windows 0x005123f0
    void storedStats(std::uint64_t id, int result) {
        if (!hasInterfaces() || id != gameId) {
            return;
        }
        if (result == 8) {
            // ORIGINAL_BEHAVIOR: A rejected store simulates a successful stats-received callback.
            receiveStats(id, 1);
        }
        if (eventCallback) {
            eventCallback(result == 1);
        }
    }

    // SteamStats_RequestStats. Linux 0x081a0a80 | Windows in SteamStats_Init 0x00511d10
    void requestStats() {
        if (hasInterfaces() && gameId == gameProfile().steamAppId) {
            requested = lib.call<bool>("SteamAPI_ISteamUserStats_RequestCurrentStats", stats);
        } else {
            // ORIGINAL_BEHAVIOR: Missing interfaces or a different app ID suppress future requests.
            requested = true;
        }
    }

    // SteamStats_SubmitStats. Linux 0x081a0b40 | Windows in CL_GameLoop 0x00477c60
    void submitStats() {
        if (ready) {
            dirty = !lib.call<bool>("SteamAPI_ISteamUserStats_StoreStats", stats);
        }
    }

    // SteamStats_ResetAllStats. Linux 0x081a0bb0 | Windows 0x00512050
    void reset(bool achievements) {
        if (!hasInterfaces()) {
            return;
        }
        if (ready) {
            lib.call<bool>("SteamAPI_ISteamUserStats_ResetAllStats", stats,
                           achievements || resetAchievements);
            dirty = false;
            resetAchievements = false;
            resetPending = false;
        } else {
            resetPending = true;
            if (achievements) {
                resetAchievements = true;
            }
        }
    }

    // Steam_OnGamepadTextInputDismissed. Linux 0x081a1370 | Windows 0x00512490
    void endText(bool delivered, bool submitted) {
        if (!textCallback || inTextCallback) {
            return;
        }
        inTextCallback = true;
        textCallback(delivered, submitted);
        inTextCallback = false;
        textCallback = {};
    }

    // Steam_ShowGamepadTextInput. Linux 0x081a13f0 | Windows 0x005124d0
    bool showText(std::string_view description, int max, std::optional<std::string_view> existing,
                  bool multiple) {
        if (inTextCallback) {
            return false;
        }
        // ORIGINAL_BEHAVIOR: Starting another text request dismisses the outstanding callback first.
        endText(false, false);
        auto text = std::string(existing.value_or(""));
        bool ok =
            utils && lib.call<bool>("SteamAPI_ISteamUtils_ShowGamepadTextInput", utils, 0, int(multiple),
                                    std::string(description).c_str(), unsigned(max), text.c_str());
        textCallback = [this](bool callback, bool submitted) {
            if (!callback || !game || !game->runtime()) {
                return;
            }
            auto* type = game->runtime()->classOf(150);
            if (type && game->program()->findMethod(*type, "OnGamepadTextInputDismissed")) {
                game->callInput(150, "OnGamepadTextInputDismissed", {int(submitted)});
            }
        };
        if (!ok) {
            endText(false, false);
        }
        return ok;
    }

    // Steam_GetLastGamepadTextInput. Linux 0x081a14f0 | Windows 0x00512570
    std::optional<std::string> lastText() {
        if (!utils) {
            return {};
        }
        auto size = lib.call<unsigned>("SteamAPI_ISteamUtils_GetEnteredGamepadTextLength", utils) + 1;
        if (!size) {
            return {};
        }
        std::string text(size, '\0');
        if (!lib.call<bool>("SteamAPI_ISteamUtils_GetEnteredGamepadTextInput", utils, text.data(), size)) {
            return {};
        }
        text.resize(std::strlen(text.c_str()));
        return text;
    }

    // Steam_GetCommunityUserName. Linux 0x081a02e0 | Windows 0x00511ff0
    std::string communityName() {
        auto* friends = context.get(lib, &SteamAPIContext::friends);
        auto* name =
            friends ? lib.call<const char*>("SteamAPI_ISteamFriends_GetPersonaName", friends) : nullptr;
        return name ? name : "";
    }

    // SteamStats_GetAchievement. Linux 0x081a0cb0 | Windows 0x005120b0
    bool getAchievement(const char* key) {
        bool unlocked = false;
        if (key && ready) {
            lib.call<bool>("SteamAPI_ISteamUserStats_GetAchievement", stats, key, &unlocked);
        }
        return unlocked;
    }

    // SteamStats_UnlockAchievement and SteamStats_ResetAchievement. Linux 0x081a0d00, 0x081a0d50 | Windows 0x005120e0, 0x00512130
    void setAchievement(const char* key, bool unlock) {
        if (!key || !ready || getAchievement(key) == unlock) {
            return;
        }
        lib.call<bool>(unlock ? "SteamAPI_ISteamUserStats_SetAchievement"
                              : "SteamAPI_ISteamUserStats_ClearAchievement",
                       stats, key);
        if (ready) {
            dirty = true;
        }
    }

    // SteamStats_IndicateAchievementProgress. Linux 0x081a0da0 | Windows in X2_SysCall 0x0047b680
    void indicateProgress(const char* key, unsigned current, unsigned maximum) {
        if (key && ready) {
            lib.call<bool>("SteamAPI_ISteamUserStats_IndicateAchievementProgress", stats, key, current,
                           maximum);
        }
    }

    // SteamStats_GetAchievementDisplayName and GetAchievementDescription. Linux 0x081a0dd0, 0x081a0e10 | Windows in X2_SysCall 0x0047b680
    std::string achievementAttribute(const char* key, const char* attribute) {
        auto value = key && ready
                         ? lib.call<const char*>("SteamAPI_ISteamUserStats_GetAchievementDisplayAttribute",
                                                 stats, key, attribute)
                         : nullptr;
        return value ? value : "";
    }

    // SteamStats_LoadAchievementIcon. Linux 0x081a0e50 | Windows 0x00512180
    bool loadAchievementIcon(const char* key, std::int16_t textureId) {
        if (!ready || !key || !game) {
            return false;
        }
        auto icon = lib.call<int>("SteamAPI_ISteamUserStats_GetAchievementIcon", stats, key);
        unsigned width = 0;
        unsigned height = 0;
        if (!icon || !lib.call<bool>("SteamAPI_ISteamUtils_GetImageSize", utils, icon, &width, &height)) {
            return false;
        }
        auto bitmap = game->raster.movieSurface(textureId);
        if (!bitmap || !*bitmap) {
            return false;
        }
        auto& dest = **bitmap;
        if (width != unsigned(dest.width) || height != unsigned(dest.height) ||
            dest.rowBytes != int(width) * 4) {
            return false;
        }
        // GetImageRGBA already matches the canvas. The original swaps the channels in its BGRA surface.
        bool fetched = lib.call<bool>("SteamAPI_ISteamUtils_GetImageRGBA", utils, icon, dest.pixels.data(),
                                      int(dest.pixels.size()));
        if (fetched && dest.upload) {
            dest.upload();
        }
        return fetched;
    }

    // SteamStats_GetStat and SteamStats_SetStat. Linux 0x081a0fe0, 0x081a1050 | Windows 0x00512280 and in X2_SysCall 0x0047b680
    int getStat(const char* key) {
        if (!key || !ready) {
            return 0;
        }
        // ORIGINAL_BEHAVIOR: The first pilot ejection is reported immediately once stats are ready.
        if (gameEdition() == GameEdition::FL && std::strcmp(key, "ACH_PILOT_EJECT") == 0) {
            return 1;
        }
        int value = 0;
        lib.call<bool>("SteamAPI_ISteamUserStats_GetStat", stats, key, &value);
        return value;
    }

    void setStat(const char* key, int value) {
        if (!key || !ready) {
            return;
        }
        lib.call<bool>("SteamAPI_ISteamUserStats_SetStat", stats, key, value);
        if (ready) {
            dirty = true;
        }
    }

    // SteamStats_GetAvgRateStat and SteamStats_UpdateAvgRateStat. Linux 0x081a1090, 0x081a10e0 | Windows 0x005122f0, 0x00512330
    int getAvgRateStat(const char* key) {
        float value = 0;
        if (key && ready) {
            lib.call<bool>("SteamAPI_ISteamUserStats_GetStat0", stats, key, &value);
        }
        return engine3d::truncateToWord(value);
    }

    void updateAvgRateStat(const char* key, int count, int seconds) {
        if (!key || !ready) {
            return;
        }
        lib.call<bool>("SteamAPI_ISteamUserStats_UpdateAvgRateStat", stats, key, float(count),
                       double(seconds));
        if (ready) {
            dirty = true;
        }
    }

    // STA commands in X2_SysCall. Linux 0x08058bc0 | Windows 0x0047b680
    story::Value command(std::uint16_t cmd, std::span<const story::Value> args) {
        auto argInt = [&](unsigned index) { return story::nativeInteger(args, index); };
        std::optional<std::string_view> name;
        if (!args.empty() && game && game->program()) {
            name = story::stringValue(*game->program(), args.front());
        }
        std::string buffer(name.value_or(""));
        const char* key = name ? buffer.c_str() : nullptr;
        switch (cmd) {
        case story::STA_IsEnabled:
            return int(hasInterfaces());
        case story::STA_IsReady:
            return int(ready); // SteamStats_IsReady. Linux 0x081a0270
        case story::STA_IsConnected:
            return int(user && lib.call<bool>("SteamAPI_ISteamUser_BLoggedOn", user)); // Linux 0x081a0280
        case story::STA_GetCommunityUserName:
            return communityName();
        case story::STA_GetAchievement:
            return int(getAchievement(key));
        case story::STA_UnlockAchievement:
        case story::STA_ResetAchievement:
            setAchievement(key, cmd == story::STA_UnlockAchievement);
            break;
        case story::STA_IndicateAchievementProgress:
            indicateProgress(key, argInt(1), argInt(2));
            break;
        case story::STA_GetAchievementDisplayName:
        case story::STA_GetAchievementDescription:
            return achievementAttribute(key, cmd == story::STA_GetAchievementDisplayName ? "name" : "desc");
        case story::STA_LoadAchievementIcon:
            return int(loadAchievementIcon(key, std::int16_t(argInt(1))));
        case story::STA_GetStat:
            return getStat(key);
        case story::STA_SetStat:
            setStat(key, argInt(1));
            break;
        case story::STA_GetAvgRateStat:
            return getAvgRateStat(key);
        case story::STA_UpdateAvgRateStat:
            updateAvgRateStat(key, argInt(1), argInt(2));
            break;
        case story::STA_IsDLCInstalled:
            break; // Steam_IsDLCInstalled. Linux 0x081a13e0 | Windows folded into X2_SysCall
        }
        return 0;
    }
};

GameStats::GameStats() : impl_(std::make_unique<Impl>()) {}

// Steam_Init / SteamStats_Init. Linux 0x0819f1c0 / 0x0819f2e0 | Windows 0x00511b70 / 0x00511d10
bool GameStats::Steam_Init() {
    auto& s = *impl_;
    if (s.opened) {
        return true;
    }
    if (!s.lib.open()) {
#ifdef _WIN32
        const char* message = sizeof(void*) == 8 ? "Could not load steam_api64.dll for the 64-bit build."
                                                 : "Could not load steam_api.dll for the 32-bit build.";
        MessageBoxA(nullptr, message, "X3 Engine Reconstruction", MB_ICONERROR);
        return false;
#else
        std::fputs("Steam API unavailable. Playing offline.\n", stderr);
        return true;
#endif
    }
#ifdef _WIN32
    if (s.lib.call<bool>("SteamAPI_RestartAppIfNecessary", gameProfile().steamAppId)) {
        return false;
    }
    const bool running = s.lib.call<bool>("SteamAPI_IsSteamRunning");
    if (!running || !s.lib.call<bool>("SteamAPI_Init")) {
        const bool appIdFile = GetFileAttributesA("steam_appid.txt") != INVALID_FILE_ATTRIBUTES;
        std::string message;
        if (running) {
            message =
                appIdFile
                    ? "Failed to initialize Steam interface. Please remove steam_appid.txt and try again."
                    : "Failed to initialize Steam interface.";
        } else {
            message = "Steam client is required, please start the Steam client and try again.";
            if (appIdFile) {
                message += "\n\n(Remove steam_appid.txt to avoid this error.)";
            } else if (GetEnvironmentVariableA("SteamAppId", nullptr, 0)) {
                message += "\n\n(Clear the environment variable SteamAppId to avoid this error.)";
            }
        }
        MessageBoxA(nullptr, message.c_str(), gameProfile().name, running ? MB_ICONERROR : MB_ICONWARNING);
        return false;
    }
    auto apps = s.context.get(s.lib, &SteamAPIContext::apps);
    if (!apps) {
        MessageBoxA(nullptr, "Steam interface not available.", gameProfile().name, MB_ICONERROR);
        return false;
    }
    if (!s.lib.call<bool>("SteamAPI_ISteamApps_BIsSubscribedApp", apps, gameProfile().steamAppId)) {
        MessageBoxA(nullptr, "Game is not owned.", gameProfile().name, MB_ICONERROR);
        return false;
    }
#else
    if (s.lib.call<bool>("SteamAPI_IsSteamRunning") && s.lib.call<bool>("SteamAPI_Init")) {
        s.communityName();
    }
#endif
    s.opened = true;
    auto reg = [&](unsigned slot, int id, int size, std::function<void(const void*)> f) {
        auto& cb = s.callbacks[slot];
        cb.size = size;
        cb.receive = std::move(f);
        s.lib.call<void>("SteamAPI_RegisterCallback", &cb, id);
    };
#ifdef _WIN32
    constexpr int kReceivedSize = 24;
    constexpr int kStoredSize = 16;
    constexpr int kAchievementSize = 152;
#else
    constexpr int kReceivedSize = 20;
    constexpr int kStoredSize = 12;
    constexpr int kAchievementSize = 148;
#endif
    reg(0, 1101, kReceivedSize,
        [&s](auto p) { s.receiveStats(read<std::uint64_t>(p, 0), read<std::int32_t>(p, 8)); });
    reg(1, 1102, kStoredSize,
        [&s](auto p) { s.storedStats(read<std::uint64_t>(p, 0), read<std::int32_t>(p, 8)); });
    reg(2, 1103, kAchievementSize, {}); // FL's achievement-stored callback only prints diagnostics.
    reg(3, 714, 8, [&s](auto p) {
        if (s.utils) {
            s.endText(true, read<unsigned char>(p, 0) != 0);
        }
    });
    s.user = s.context.get(s.lib, &SteamAPIContext::user);
    s.stats = s.context.get(s.lib, &SteamAPIContext::userStats);
    s.utils = s.context.get(s.lib, &SteamAPIContext::utils);
    if (s.utils) {
        s.gameId = s.lib.call<std::uint32_t>("SteamAPI_ISteamUtils_GetAppID", s.utils);
    }
    s.requestStats();
    return true;
}

// Linux 0x0819f280 | Windows teardown in CL_GameMain at 0x00476c60
GameStats::~GameStats() {
    auto& s = *impl_;
    if (!s.opened) {
        return;
    }
    // SteamStats_UnregisterCallbacks. Linux 0x081a01c0 | Windows 0x00511f60
    for (auto it = s.callbacks.rbegin(); it != s.callbacks.rend(); ++it) {
        if (it->flags & 1) {
            s.lib.call<void>("SteamAPI_UnregisterCallback", &*it);
        }
    }
    s.lib.call<void>("SteamAPI_Shutdown");
}

void GameStats::bind(client::Game& game) {
    impl_->game = &game;
    // Steam_SetEventCallback / CL_OnSteamStatsEvent. Linux 0x081a13d0, 0x08051e40 | Windows CL_GameMain 0x00476c60.
    impl_->eventCallback = [](bool) {};
    game.steamCallbacks = [this] { Steam_RunCallbacks(); };
    game.services.steam = [this](auto cmd, auto args) { return impl_->command(cmd, args); };
    game.services.showGamepadText = [this](auto text, int max, auto initial, bool lines) {
        return impl_->showText(text, max, initial, lines);
    };
    game.services.lastGamepadText = [this] { return impl_->lastText(); };
}

// Linux 0x081a0a30 | Windows frame loop in CL_GameMain at 0x00476c60
void GameStats::Steam_RunCallbacks() {
    auto& s = *impl_;
    s.lib.call<void>("SteamAPI_RunCallbacks");
    if (!s.requested) {
        s.requestStats();
    }
    if (s.dirty) {
        s.submitStats();
    }
}

// Linux 0x081a0bb0 | Windows 0x00512050
void GameStats::SteamStats_ResetAllStats(bool achievements) {
    impl_->reset(achievements);
}

} // namespace x3::steam

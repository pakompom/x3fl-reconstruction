#include "api_context.hpp"

namespace x3fl::steam {

// Steam_InitAPIContext. Linux 0x081a1580 | Windows 0x00511950
bool SteamAPIContext::initialize(const SteamLibrary& lib) {
    int player = lib.call<int>("SteamAPI_GetHSteamUser");
    int pipe = lib.call<int>("SteamAPI_GetHSteamPipe");
    if (!pipe) {
        return false;
    }
    client = lib.call<void*>("SteamInternal_CreateInterface", "SteamClient017");
    if (!client) {
        return false;
    }
    auto query = [&](const char* api, const char* version) {
        return lib.call<void*>(api, client, player, pipe, version);
    };
    user = query("SteamAPI_ISteamClient_GetISteamUser", "SteamUser019");
    if (!user) {
        return false;
    }
    friends = query("SteamAPI_ISteamClient_GetISteamFriends", "SteamFriends015");
    if (!friends) {
        return false;
    }
    utils = lib.call<void*>("SteamAPI_ISteamClient_GetISteamUtils", client, pipe, "SteamUtils008");
    if (!utils) {
        return false;
    }

    struct Request {
        void* SteamAPIContext::* member;
        const char* api;
        const char* version;
    };

    static constexpr Request kRequests[]{
        {&SteamAPIContext::matchmaking, "SteamAPI_ISteamClient_GetISteamMatchmaking", "SteamMatchMaking009"},
        {&SteamAPIContext::matchmakingServers, "SteamAPI_ISteamClient_GetISteamMatchmakingServers",
         "SteamMatchMakingServers002"},
        {&SteamAPIContext::userStats, "SteamAPI_ISteamClient_GetISteamUserStats",
         "STEAMUSERSTATS_INTERFACE_VERSION011"},
        {&SteamAPIContext::apps, "SteamAPI_ISteamClient_GetISteamApps", "STEAMAPPS_INTERFACE_VERSION008"},
        {&SteamAPIContext::networking, "SteamAPI_ISteamClient_GetISteamNetworking", "SteamNetworking005"},
        {&SteamAPIContext::remoteStorage, "SteamAPI_ISteamClient_GetISteamRemoteStorage",
         "STEAMREMOTESTORAGE_INTERFACE_VERSION013"},
        {&SteamAPIContext::screenshots, "SteamAPI_ISteamClient_GetISteamScreenshots",
         "STEAMSCREENSHOTS_INTERFACE_VERSION002"},
        {&SteamAPIContext::http, "SteamAPI_ISteamClient_GetISteamHTTP", "STEAMHTTP_INTERFACE_VERSION002"},
        {&SteamAPIContext::unifiedMessages, "SteamAPI_ISteamClient_GetISteamUnifiedMessages",
         "STEAMUNIFIEDMESSAGES_INTERFACE_VERSION001"},
        {&SteamAPIContext::controller, "SteamAPI_ISteamClient_GetISteamController", "SteamController003"},
        {&SteamAPIContext::ugc, "SteamAPI_ISteamClient_GetISteamUGC", "STEAMUGC_INTERFACE_VERSION008"},
        {&SteamAPIContext::appList, "SteamAPI_ISteamClient_GetISteamAppList",
         "STEAMAPPLIST_INTERFACE_VERSION001"},
        {&SteamAPIContext::music, "SteamAPI_ISteamClient_GetISteamMusic", "STEAMMUSIC_INTERFACE_VERSION001"},
        {&SteamAPIContext::musicRemote, "SteamAPI_ISteamClient_GetISteamMusicRemote",
         "STEAMMUSICREMOTE_INTERFACE_VERSION001"},
        {&SteamAPIContext::htmlSurface, "SteamAPI_ISteamClient_GetISteamHTMLSurface",
         "STEAMHTMLSURFACE_INTERFACE_VERSION_003"},
        {&SteamAPIContext::inventory, "SteamAPI_ISteamClient_GetISteamInventory",
         "STEAMINVENTORY_INTERFACE_V001"},
        {&SteamAPIContext::video, "SteamAPI_ISteamClient_GetISteamVideo", "STEAMVIDEO_INTERFACE_V001"},
    };
    for (const auto& request : kRequests) {
        this->*request.member = query(request.api, request.version);
        if (!(this->*request.member)) {
            return false;
        }
    }
    return true;
}

// The SDK accessors are expanded separately in SteamStats_Init. Linux 0x0819f2e0 | Windows 0x00511d10
void* SteamAPIContext::get(const SteamLibrary& lib, void* SteamAPIContext::* member) {
    if (!lib.call<int>("SteamAPI_GetHSteamPipe")) {
        return nullptr;
    }
    if (!(this->*member)) {
        initialize(lib);
    }
    return this->*member;
}

} // namespace x3fl::steam

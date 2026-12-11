#pragma once

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace x3fl::steam {

class SteamLibrary {
public:
    bool open() {
#ifdef _WIN64
        handle_ = LoadLibraryW(L"steam_api64.dll");
#elif defined(_WIN32)
        handle_ = LoadLibraryW(L"steam_api.dll");
#elif defined(__APPLE__)
        handle_ = dlopen("libsteam_api.dylib", RTLD_NOW | RTLD_LOCAL);
#else
        handle_ = dlopen("libsteam_api.so", RTLD_NOW | RTLD_LOCAL);
#endif
        return handle_ != nullptr;
    }

    ~SteamLibrary() {
        if (handle_) {
#ifdef _WIN32
            FreeLibrary(handle_);
#else
            dlclose(handle_);
#endif
        }
    }

    template <class Result, class... Args> Result call(const char* name, Args... args) const {
        using Function = Result (*)(Args...);
        if (handle_) {
#ifdef _WIN32
            auto function = reinterpret_cast<Function>(GetProcAddress(handle_, name));
#else
            auto function = reinterpret_cast<Function>(dlsym(handle_, name));
#endif
            if (function) {
                return function(args...);
            }
        }
        return Result();
    }

private:
#ifdef _WIN32
    HMODULE handle_{};
#else
    void* handle_{};
#endif
};

// The interface layout follows CSteamAPIContext in the SDK distributed with FL.
struct SteamAPIContext {
    void* client{};
    void* user{};
    void* friends{};
    void* utils{};
    void* matchmaking{};
    void* matchmakingServers{};
    void* userStats{};
    void* apps{};
    void* networking{};
    void* remoteStorage{};
    void* screenshots{};
    void* http{};
    void* unifiedMessages{};
    void* controller{};
    void* ugc{};
    void* appList{};
    void* music{};
    void* musicRemote{};
    void* htmlSurface{};
    void* inventory{};
    void* video{};
    bool initialize(const SteamLibrary&);
    void* get(const SteamLibrary&, void* SteamAPIContext::* member);
};

} // namespace x3fl::steam

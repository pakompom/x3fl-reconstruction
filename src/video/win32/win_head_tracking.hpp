#pragma once

#include "video/display.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace x3fl::video {

class WinHeadTracking {
public:
    ~WinHeadTracking();
    bool initialize(HWND window);
    std::optional<HeadPose> read();

private:
    HMODULE client_{};
    using ReadData = int(WINAPI*)(void*);
    ReadData freeTrack_{};
    ReadData trackIR_{};
    std::uint16_t lastSignature_{};
    unsigned repeatedFrames_{};
    bool initFreeTrack();
    bool initTrackIR(HWND window);
};

} // namespace x3fl::video

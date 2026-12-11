#include "game.hpp"

#include <algorithm>
#include <cstdio>

namespace x3fl::client {

// Linux 0x080d7cd0 | Windows 0x00511380
void Game::X_SaveScreenshot() {
    auto& capture = settings.captureDirectory;
    if (capture.empty()) {
        return;
    }
    const bool userFolder = capture.find_first_of(":\\/") == std::string::npos;
    const auto root = data.assets.resolvePath(capture, userFolder ? &directory : nullptr);
    if (lastScreenshot_ <= 0) {
        lastScreenshot_ = 0;
        const auto entries = data.assets.directoryEntries((root / "x3screen*.*").string());
        for (const auto& name : entries) {
            int n = 0;
            if (std::sscanf(name.c_str(), "x3screen%05d.", &n) == 1) {
                lastScreenshot_ = std::max(n, lastScreenshot_);
            }
        }
        if (entries.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(root, ec);
        }
    }
    char name[32];
    std::snprintf(name, sizeof(name), "x3screen%05d", ++lastScreenshot_);
    const auto path = root / name;
    const bool written = video.writeScreenshot(path);
    // ORIGINAL_BEHAVIOR: [port] Linux reports write failures. Windows ignores the return value.
#ifndef _WIN32
    if (!written && services.report) {
        services.report("Error capturing frame " + std::string(name + 8) + " to file " + path.string());
    }
#else
    (void)written;
#endif
    // ORIGINAL_BEHAVIOR: Both clients round the fractional millisecond to float before carrying it.
    captureRemainder_ = float(captureRemainder_ + 0.3333333333333357);
    const bool carry = captureRemainder_ >= 1.f;
    if (carry) {
        captureRemainder_ -= 1.f;
    }
    clock.S_OverrideNextGameTimeStep(carry ? 34 : 33);
}

} // namespace x3fl::client

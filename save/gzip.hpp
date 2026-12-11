#pragma once

#include "stream.hpp"

#include <algorithm>
#include <filesystem>
#include <limits>
#include <utility>
#include <zlib.h>

namespace x3fl::save {

// Linux 0x080dc1c0 | Windows 0x00506b60 (XF_gzOpen)
class Gzip {
public:
    Gzip(const std::filesystem::path& path, const char* mode) : file_(gzopen(path.string().c_str(), mode)) {}

    ~Gzip() {
        if (file_) {
            gzclose(file_);
        }
    }

    Gzip(const Gzip&) = delete;
    Gzip& operator=(const Gzip&) = delete;

    explicit operator bool() const {
        return file_ != nullptr;
    }

    Reader reader() {
        return Reader([this](std::span<std::uint8_t> dest) -> std::size_t {
            int count = gzread(file_, dest.data(), static_cast<unsigned>(dest.size()));
            return count > 0 ? static_cast<std::size_t>(count) : 0;
        });
    }

    Writer writer() {
        return Writer([this](std::span<const std::uint8_t> src) {
            while (!src.empty()) {
                auto count = std::min<std::size_t>(src.size(), std::numeric_limits<int>::max());
                if (gzwrite(file_, src.data(), static_cast<unsigned>(count)) != static_cast<int>(count)) {
                    return false;
                }
                src = src.subspan(count);
            }
            return true;
        });
    }

    bool close() {
        return gzclose(std::exchange(file_, nullptr)) == Z_OK;
    }

private:
    gzFile file_{};
};

} // namespace x3fl::save

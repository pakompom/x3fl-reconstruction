#pragma once

#include "../types/ego_reader.hpp"

#include <algorithm>
#include <optional>

namespace x3fl::engine3d {
// EGOFile's token/seek operations work on the same source bytes as its numeric readers.
class ChunkStream {
    using Bytes = std::span<const std::uint8_t>;
    Bytes bytes_;
    std::size_t base_{};

public:
    types::EgoReader in;

    ChunkStream(Bytes bytes, bool binary) : bytes_(bytes), in(bytes, binary) {}

    Bytes remaining() const {
        return bytes_.subspan(base_ + in.position());
    }

    void advance(std::size_t count) {
        base_ += in.position() + count;
        in = types::EgoReader(bytes_.subspan(base_), in.binary());
    }

    bool consume(std::string_view marker) {
        if (in.failed()) {
            return false;
        }
        const auto rest = remaining();
        if (rest.size() < marker.size() || !std::equal(marker.begin(), marker.end(), rest.begin())) {
            return false;
        }
        advance(marker.size());
        return true;
    }

    std::optional<std::size_t> distanceTo(std::string_view marker) const {
        auto rest = remaining();
        auto end = std::search(rest.begin(), rest.end(), marker.begin(), marker.end());
        if (end == rest.end()) {
            return {};
        }
        return static_cast<std::size_t>(end - rest.begin());
    }
};

} // namespace x3fl::engine3d

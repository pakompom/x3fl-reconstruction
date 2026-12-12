#pragma once

#include <array>
#include <cstdint>

namespace x3fl::save {

using Vec3 = std::array<std::int32_t, 3>;
using Matrix3 = std::array<Vec3, 3>;

struct ObjectRef {
    std::int32_t id{};
};

namespace InstanceSaveFlag {
inline constexpr std::int32_t ReferencedOnLoad = 1u << 7;
inline constexpr std::int32_t NewlyLoaded = 1u << 8;
inline constexpr std::int32_t LoadMarks = ReferencedOnLoad | NewlyLoaded;
inline constexpr std::int32_t OmitFromSave = 1u << 10;
} // namespace InstanceSaveFlag

struct InstanceRef {
    std::int32_t id{};
    std::uint32_t flags2{};
};

struct SceneRef {
    std::int32_t id{};
};

struct CameraRef {
    std::int32_t id{};
};

struct TakeRef {
    std::int32_t id{};
};

} // namespace x3fl::save

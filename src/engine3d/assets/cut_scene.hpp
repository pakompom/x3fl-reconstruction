#pragma once

#include "engine3d/fixed_math.hpp"
#include "system/native_memory.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace x3fl::types {
class EgoReader;
}

namespace x3fl::engine3d {

struct SplineParameters {
    Word tension{};
    Word continuity{};
    Word bias{};
    Word easeTo{};
    Word easeFrom{};
};

struct PositionKey {
    Word time{};
    std::uint32_t flags{};
    SplineParameters spline;
    Vec3 position{};
    Vec3 incoming{};
    Vec3 outgoing{};
};

struct RotationKey {
    Word time{};
    std::uint32_t flags{};
    SplineParameters spline;
    AxisAngle axisAngle{};
    Euler euler{};
    Quaternion quaternion{};
};

struct ScalarKey {
    Word time{};
    std::uint32_t flags{};
    Word value{};
};

struct ColorKey {
    Word time{};
    std::uint32_t flags{};
    Vec3 rgb{};
};

struct TrackEvent {
    Word time{};
    std::string command;
};

struct PositionConstraint {
    Word path{};
    Word weight{};
};

struct MotionPath {
    Word serial{};
    Word bodyOrCutId{};
    Word cockpit{};
    Word parent{-1};
    std::string resource;
    std::string name;
    std::uint32_t flags{};
    system::NativeVector<PositionKey, 4> position;
    system::NativeVector<PositionKey, 4> target;
    system::NativeVector<RotationKey, 4> rotation;
    system::NativeVector<ScalarKey, 4> roll;
    system::NativeVector<ScalarKey, 4> focus;
    system::NativeVector<ColorKey, 4> color;
    std::vector<TrackEvent> events;
    std::vector<PositionConstraint> constraints;
    bool hasName{};
};

struct Cut {
    Word id{};
    Word version{};
    std::uint32_t flags{};
    std::string info;
    std::vector<MotionPath> paths;
    Vec3 position{};
    Basis rotation{};
    bool unloaded{};
};

// These calls reach the external B3D body/cut registry and the mesh body loader.
struct SceneResources {
    virtual Word resolveBody(std::string_view name) = 0;
    virtual Word resolveCut(std::string_view name) = 0;
    virtual bool bodyExists(Word id) const = 0;
    virtual bool loadEmbeddedBody(Word id, std::span<const std::uint8_t> bytes, bool binary,
                                  std::string_view displayName) = 0;

    virtual void releaseEmbeddedBody(Word) {} // A reader may discard embedded meshes immediately.

    virtual ~SceneResources() = default;
};

class CutLoadWorkspace;
std::optional<Cut> readTextCut(std::span<const std::uint8_t> bytes, Word id, SceneResources& resources,
                               Diagnostic report = nullptr, CutLoadWorkspace* workspace = nullptr);
std::optional<Cut> readBinaryCut(std::span<const std::uint8_t> bytes, Word id, SceneResources& resources,
                                 Diagnostic report = nullptr, CutLoadWorkspace* workspace = nullptr);
bool readPathState(types::EgoReader& stream, std::uint32_t flags, Word& time, MotionPath& path,
                   Diagnostic report = nullptr);
void preparePositionKeys(std::span<PositionKey> keys);
void prepareRotationKeys(std::span<RotationKey> keys, Diagnostic report = nullptr);
void setCutPosition(Cut& cut, Vec3 position);
Word lastKeyTime(const MotionPath& path);
Word easeTime(Word fraction, Word easeFrom, Word easeTo);
Vec3 interpolatePosition(const PositionKey& first, const PositionKey& next, Word time);
Quaternion interpolateRotation(std::span<const RotationKey> keys, std::size_t index, Word time,
                               Diagnostic report = nullptr);

struct MotionSample {
    std::optional<Vec3> position;
    std::optional<Vec3> velocity;
    std::optional<Vec3> target;
    std::optional<Basis> orientation;
    std::optional<Euler> euler;
    std::optional<Quaternion> quaternion;
    std::optional<Angle> roll;
    std::optional<Vec3> lightColor;
    std::optional<Word> focus;
};

// Samples the six data tracks. Scene graph ownership, target-facing and device updates are applied by the job.
MotionSample sampleTracks(const MotionPath& path, Word time, Diagnostic report = nullptr);

} // namespace x3fl::engine3d

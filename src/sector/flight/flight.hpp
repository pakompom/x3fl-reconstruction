#pragma once

#include "sector/combat/combat.hpp"

#include <functional>

namespace x3fl::sector {
engine3d::AxisAngle rotationDifference(const engine3d::Basis&);
engine3d::Basis axisRotation(engine3d::Vec3 axis, int angle);

struct AxisMotion {
    int velocity;
    int step;
};

AxisMotion integrateRotationAxis(int remaining, int velocity, int maximum, int acceleration, int frameTime);

// Engine-emitter scene paths store their nozzle flags in the cockpit field.
namespace EngineNozzleFlag {
inline constexpr std::uint32_t MainEngine = 1u << 0;
inline constexpr std::uint32_t BrakingJet = 1u << 1;
inline constexpr std::uint32_t PositivePitchJet = 1u << 2;
inline constexpr std::uint32_t NegativePitchJet = 1u << 3;
inline constexpr std::uint32_t PositiveYawJet = 1u << 4;
inline constexpr std::uint32_t NegativeYawJet = 1u << 5;
inline constexpr std::uint32_t PositiveRollJet = 1u << 6;
inline constexpr std::uint32_t NegativeRollJet = 1u << 7;
inline constexpr std::uint32_t ManeuverJetMask = 0x0ffe;
inline constexpr std::uint32_t ShowEngineBody = 1u << 12;
inline constexpr std::uint32_t NoExhaustParticles = 1u << 13;
inline constexpr std::uint32_t NoEngineGlow = 1u << 14;
inline constexpr std::uint32_t AlternateEngine = 1u << 15;
} // namespace EngineNozzleFlag

struct ThrottleInput {
    // ORIGINAL_BEHAVIOR: Story can disengage the live throttle between input polls.
    std::uint32_t& inputFlags;
    bool touched{};
    bool accelerationRequested{};
    bool boostRequested{};
    int lastStopTime{};
    int lastDirection{};
};

void updateThrottleTarget(const SectorCombat&, SectorObject&, ThrottleInput&, int direction, int gameTime,
                          int realTime, int frameDelta);
void increaseThrottle(const SectorCombat&, SectorObject&, ThrottleInput&, int gameTime, int frameDelta);

struct FlightControls {
    int bankReference{};
    int distanceRemainder{};
    int totalDistance{};
    std::function<void(SectorObject& source)> updateTractorLink;
    engine3d::Diagnostic report{};
};

int typeMaxSpeed(const types::ObjectDatabase&, MainType, int subtype);
int typeAcceleration(const types::ObjectDatabase&, MainType, int subtype);
int tunedTopSpeed(const types::ObjectDatabase&, const SectorObject&);
int acceleration(const types::ObjectDatabase&, const SectorObject&);
int maxSpeed(const SectorCombat&, SectorObject&, int gameTime);
int maxStrafeSpeed(const types::ObjectDatabase&, const SectorObject&);
int dockingSpeed(const SectorCombat&, SectorObject&, int gameTime);
engine3d::Vec3 rotationSteps(const types::ObjectDatabase&, const SectorObject&);
const engine3d::Basis& flightOrientation(const SectorObject&);
void setFlightMode(const types::ObjectDatabase&, SectorObject&, int mode, bool immediate, bool force = false);
void setRotationSpeeds(SectorObject&, engine3d::Vec3 rates);

void steerTowardPositionXZ(SectorObject&, engine3d::Vec3 target, engine3d::Diagnostic report = nullptr);
void steerTowardPositionYZ(SectorObject&, engine3d::Vec3 target, engine3d::Diagnostic report = nullptr);
void steerTowardPositionXY(SectorObject&, engine3d::Vec3 target, engine3d::Diagnostic report = nullptr);
void steerTowardPosition(const types::ObjectDatabase&, SectorObject&, engine3d::Vec3 target,
                         engine3d::Diagnostic report = nullptr);
void approachCommandedSpeed(const SectorCombat&, SectorObject&, int gameTime, int frameDelta);
// Per-object kinematics within Sector_IntegrateObjectMotion. Scene, turret, weapon and sound
// updates run in the enclosing sector pass; this entry point updates the movement state.
void integrateKinematics(const types::ObjectDatabase&, SectorObject&, int gameTime, FlightControls&,
                         int clientFlags);

} // namespace x3fl::sector

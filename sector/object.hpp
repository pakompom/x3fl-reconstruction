#pragma once

#include "../engine3d/fixed_math.hpp"
#include "../types/object_types.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace x3fl::engine3d {
struct SceneInstance;
struct JobScene;
}

namespace x3fl::sector {
using types::MainType;

enum ShipCourse : int {
    Stopped = 0,
    ApproachContainer = 4,
    EnterContainer = 5,
    TurnToObject = 6,
    WarpAway = 8,
    Spin = 10,
    Attack = 16,
    AttackBig = 17,
    AvoidCollision = 18,
    Escort = 20,
    Follow = 21,
    FollowByCut = 22,
    Capture = 24,
    MoveToPosition = 25,
    PlayerLand = 27,
    Idle = 29,
    ClearHangar = 30,
    RotateToAngles = 31,
    GlideToPosition = 32,
    WarpIn = 33,
    DefensiveMove = 34,
    MoveToPositionContinue = 35,
    CollectDebris = 36
};

struct FlightState {
    int speed{};
    int desiredSpeed{};
    int previousSpeed{};
    int lastUpdateTime{};

    int engineTuning{};
    int rudderTuning{};
    int speedLimit{-1};
    int maxSpeedOverride{-1};
    int maxStrafeOverride{-1};

    int rotationAcceleration{65536};
    int course{};
    int courseStage{};
    int profileMode{-1};

    engine3d::Vec3 glide{};
    engine3d::Vec3 velocity{};
    engine3d::Vec3 rotationRemaining{};
    engine3d::Vec3 rotationSpeed{};
    engine3d::Vec3 previousRotationSpeed{};

    engine3d::Vec3 flightAngles{};
    engine3d::Vec3 flightAngularVelocity{};
    engine3d::Vec3 desiredFlightAngles{};

    engine3d::Euler angles{};
    engine3d::Basis orientation = [] {
        engine3d::Basis b{};
        engine3d::setIdentity(b);
        return b;
    }();
    engine3d::Basis flightOrientation = orientation;
};

struct SectorObject;

struct DockPort {
    enum Flag : int {
        ShipEntering = 1 << 0,
        ShipDeparting = 1 << 1,
        ShowDockingTunnel = 1 << 2,
        PlayerApproaching = 1 << 3,
        PlayerEntering = 1 << 4,
        PlayerDeparting = 1 << 5,
        Open = 1 << 6,
        FrameRequests = ShipEntering | ShipDeparting | ShowDockingTunnel | PlayerApproaching |
            PlayerEntering | PlayerDeparting
    };

    int definition{};
    int updateTime{};
    std::array<engine3d::SceneInstance*, 6> animated{};
    std::array<engine3d::SceneInstance*, 4> path{};
    int animatedCount{};
    int pathCount{};
    int stage{};

    int flags{};
    int guideUntil{};
};

struct LaserState {
    std::int16_t slot{};
    int nextShotTime{};
    SectorObject* projectile{};
};

struct BulletState {
    enum Flag : std::uint32_t { BeamContact = 1u << 0, ChargingAtMuzzle = 1u << 1, ChargeReleased = 1u << 2 };

    SectorObject* laser{};

    std::uint32_t flags{};
    SectorObject* lastHit{};
    int created{};
    int chargeDeadline{};
    int chargedDamage{};
    int longitudinalScale{};
    engine3d::Vec3 localAnchor{};
    engine3d::Vec3 localAim{};
    engine3d::Vec3 localScatter{};

    engine3d::Vec3 previousPosition{};
    engine3d::Basis localOrientation{};
};

struct TurretState {
    int alpha{};
    int beta{};
    int desiredAlpha{};
    int desiredBeta{};
    engine3d::Vec3 localPosition{};
    engine3d::Vec3 aimPosition{};
    engine3d::Basis localOrientation = [] {
        engine3d::Basis b{};
        engine3d::setIdentity(b);
        return b;
    }();
    int recenterTime{};
    int replyGroup{};
    int replyCookie{};
    int earliestCompletion{};
    int timeout{};
    int aimMode{};
    SectorObject* target{};
};

// Runtime fields used by the recovered sector routines. Each child list omits its native end sentinel.
struct SectorObject {
    enum Flag : std::uint32_t {
        PlayerObject = 1u << 1,
        WaitingForLaunch = 1u << 7,
        PlayerControl = 1u << 18,
        Autopilot = 1u << 19,
        DockingFacilities = 1u << 20,
        ShipInApproach = 1u << 22,
        AttachedTransform = 1u << 23,
        EquippedLaser = 1u << 24,
        LaunchedMissile = 1u << 24,
        GateDeparture = 1u << 25,
        PendingRemoval = 1u << 27,
        BulletObject = 1u << 30
    };

    enum Flag2 : std::uint32_t {
        CollisionCandidateThisFrame = 1u << 0,
        CollisionContactThisFrame = 1u << 1,
        HitByCountedShot = 1u << 6,
        IgnoreImpactImpulse = 1u << 7,
        CountedShot = 1u << 8,
        RestrictedSectorCollisions = 1u << 10,
        HitCounted = 1u << 11,
        SkipCollisionResponse = 1u << 18,
        HitByWeaponThisFrame = 1u << 19,
        HasDetailCut = 1u << 20,
        HighDetail = 1u << 21,
        ProtectHull = 1u << 23,
        CivilianShip = 1u << 24,
        AttachedUntilLaunch = 1u << 25,
        AlternateEngineBank = 1u << 26,
        IgnoreGroupRelations = 1u << 30,
        NewDebrisRock = 1u << 31
    };

    enum SpaceFlag : std::uint32_t {
        SimulationPaused = 1u << 0,
        EffectsInPlayerSectorOnly = 1u << 1,
        RestrictCollisionParticipants = 1u << 2
    };

    // O_IsPlayerControlled. Linux 0x080f8510 | Windows inlined in 0x00467f10
    bool isPlayerControlled() const {
        return (flags & (PlayerControl | Autopilot)) == PlayerControl;
    }

    // O_HasDockingFacilities. Linux 0x0810cb60 | Windows inlined in 0x00466de0
    bool hasDockingFacilities() const {
        return (flags & DockingFacilities) != 0;
    }

    bool isFlyingMissile() const {
        return type == MainType::Missile && (flags & LaunchedMissile);
    }

    FlightState flight;
    LaserState laser;
    BulletState bullet;
    std::array<TurretState, 10> turrets;
    MainType type{};
    MainType explosionSourceType{};
    std::int16_t explosionSourceSubtype{};
    std::int16_t subtype{};
    std::int16_t group{-1};

    std::uint32_t flags{};

    std::uint32_t flags2{};
    std::string name;

    std::int32_t id{};
    std::int32_t eventObjectId{};
    std::int32_t radius{};
    int replyGroup{};
    int replyCookie{};
    std::optional<int> storyResult;
    std::int32_t density{};
    std::int32_t maxAvoidShield{};
    std::int32_t dockPortIndex{-1};
    std::int32_t courseUpdateTime{};
    std::int32_t courseTimeout{};
    std::int32_t courseInterval{};
    bool courseHasTimeout{};

    SectorObject* creationParent{};
    SectorObject* attachmentOwner{};
    SectorObject* courseTarget{};
    SectorObject* cameraTarget{};
    SectorObject* cameraSource{};
    SectorObject* factoryHub{};
    std::array<SectorObject*, 7> gatePassages{};

    std::vector<DockPort> dockPorts;
    engine3d::Vec3 courseParameters{};
    engine3d::Vec3 finalDockApproach{};
    int courseEarliest{};
    int avoidanceManeuver{};
    int dockPathIndex{-1};

    int dockUpdateTime{};
    int gateLightStep{};
    int gateLightNext{};
    int factoryConnectionState{};
    int launchReleaseTime{};
    int courseStageTime{};

    engine3d::Basis launchRelativeRotation{};
    engine3d::Vec3 launchRelativePosition{};

    engine3d::Vec3 planetLightColor{};
    int hue{};
    int saturation{65536};
    int planetFog{};
    int cameraDistance{};
    int cameraConnectMode{};

    int videoChannel{};
    int videoAssignment{};
    int specialMapColorMode{};
    int hudFlashRemaining{};

    std::array<int, 7> gateExpiry{};
    engine3d::SceneInstance* externalCamera{};

    std::array<SectorObject*, 5> closeObjects{};
    std::array<int, 5> closeDistances{};

    int closeObjectCount{};

    engine3d::Vec3 coursePosition{};
    engine3d::Vec3 avoidancePosition{};
    engine3d::Vec3 dockPosition{};
    engine3d::Vec3 dockingApproach{};

    engine3d::Vec3 previousPosition{};
    engine3d::Vec3 worldPosition{};
    engine3d::Euler previousAngles{};
    engine3d::Basis worldRotation{};

    std::int32_t mass{};
    std::int32_t hull{};
    std::int32_t wareCount{};
    std::int32_t cameraWareCount{};

    std::int32_t shieldCharge{};
    std::int32_t shieldRechargeAfter{};

    std::int32_t laserEnergyTimes1000{};
    std::int32_t slowdownFactor{};
    std::int32_t slowdownUntil{};

    std::int32_t ongoingDamagePerSecond{};
    std::int32_t ongoingDamageRemaining{};

    std::uint32_t friendlyGroups{};
    std::uint32_t hostileGroups{};
    bool adoptOtherHostility{};

    SectorObject* missileLauncher{};
    SectorObject* missileTarget{};
    bool missileHasAimPoint{};
    bool missileSteerHold{};
    std::int16_t missileField04{};
    int missileField2c{};
    int missileSteerResume{};
    engine3d::Vec3 missileAimPoint{};

    SectorObject* bulletSource{};
    std::int32_t missileLaunchTime{};
    std::int32_t bulletExpires{};
    std::int16_t missileLaunchIndex{};
    SectorObject* parent{}; // Native container; creationParent is the separately stored parent.
    bool hasTractorBeam{};
    engine3d::SceneInstance* tractorBeam{};
    engine3d::Vec3 tractorLocalPosition{};
    int tractorLinkDistance{};
    SectorObject* tractorSource{};
    SectorObject* tractorTarget{};

    std::array<std::vector<SectorObject*>, 32> children;

    bool hasInstance{};
    bool inRenderScene{};
    std::uint32_t instanceFlags{};
    std::uint32_t spaceFlags{};
    int bodyId{};
    int cutId{};
    int instanceSize{};
    int alphaOverride{};
    int bodySound{};
    int skin{};
    int soundDistance{};
    std::uint32_t instanceFlags2{};
    std::uint32_t soundFlags{};

    engine3d::SceneInstance* instance{};
    engine3d::SceneInstance* originalInstance{};
    engine3d::SceneInstance* attachedInstance{};
    engine3d::SceneInstance* light{};
    engine3d::SceneInstance* ambientLight{};

    engine3d::JobScene* primaryScene{};
    engine3d::JobScene* galaxyScene{};
    engine3d::JobScene* dustScene{};

    int sectorSize{10000000};
    int backgroundType{};
    int starsIndex{};
    int nebulaIndex{};
    int videoIndex{-1};
    std::array<int, 3> spaceFields130{};
    int backgroundAlpha{};
    int backgroundBeta{};
    int backgroundGamma{};
    int backgroundRotationRate{};
    int backgroundRotationTime{};

    std::array<int, 16> nebulaParameters{};
    bool videoPaused{};

    engine3d::Vec3 instancePosition{};
    engine3d::Vec3 instanceScale{65536, 65536, 65536};
    engine3d::Vec3 collisionCenter{};
};

} // namespace x3fl::sector

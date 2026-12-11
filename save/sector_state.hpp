#pragma once

#include "../types/object_types.hpp"
#include "stream.hpp"

#include <array>
#include <cstdint>
#include <variant>

namespace x3fl::save {

using ObjectType = types::MainType;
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

struct ObjectFields {
    std::int32_t speed{};
    std::int32_t desiredSpeed{};
    Vec3 rotation{};
    Vec3 rotationSpeed{};
    Vec3 rotationRemaining{};
    std::int16_t group{-1};
    std::uint32_t flags{};
    std::uint32_t flags2{};
    ObjectRef container;
    ObjectRef parent;
    Vec3 glide{};
    InstanceRef instance;
    std::int32_t callbackGroup{};
    std::int32_t callbackCookie{};
    std::int32_t eventObjectId{};
    std::int32_t cutId{};
    std::int32_t mass{};
    std::int32_t radius{};
    std::int32_t lastUpdateTime{};
    Vec3 previousPosition{};
    Vec3 previousAngles{};
    Vec3 previousRotationSpeed{};
    std::int32_t previousSpeed{};
    std::int32_t hull{};
    ObjectRef attachmentOwner;
    InstanceRef attachmentInstance;
    ObjectRef tractorTarget;
    ObjectRef tractorSource;
    std::int32_t tractorLinkDistance{};
    Vec3 tractorLocalPosition{};
    InstanceRef tractorBeam;
};

struct SpaceData {
    SceneRef primary;
    SceneRef galaxy;
    SceneRef dust;
    std::int32_t background{};
    std::int32_t stars{};
    std::int32_t nebulas{};
    std::int32_t flags{};
    std::int32_t size{};
    std::array<std::int32_t, 3> spaceFields130{};
    Vec3 backgroundAngles{};
    std::int32_t backgroundRotationRate{};
    std::int32_t backgroundRotationTime{};
    bool videoPaused{};
    std::int32_t videoIndex{};
};

struct SunData {
    InstanceRef light;
    InstanceRef secondaryLight;
};

struct PlanetData {
    Vec3 color{};
    std::int32_t fog{};
    InstanceRef light;
};

struct BulletData {
    std::int32_t expiryTime{};
    ObjectRef firingObject;
    std::int32_t creationTime{};
    InstanceRef light;
    Vec3 localAnchor{};
    Matrix3 localOrientation{};
    Vec3 localAim{};
    Vec3 localScatter{};
    ObjectRef laser;
    std::uint32_t flags{};
    std::int32_t longitudinalScale{};
    ObjectRef lastHit;
    Vec3 previousPosition{};
    std::int32_t chargeDeadline{};
    std::int32_t chargedDamage{};
};

struct LaserData {
    std::int32_t amount{};
    std::int16_t slot{};
    std::int32_t nextShotTime{};
    ObjectRef projectile;
};

struct ShieldData {
    std::int32_t amount{};
    std::int32_t charge{};
    std::int32_t rechargeResumeTime{};
};

struct MissileData {
    std::int32_t amount{};
    std::int16_t field04{};
    std::int32_t launchTime{};
    ObjectRef launcher;
    ObjectRef target;
    bool hasAimPoint{};
    Vec3 aimPoint{};
    std::int16_t launchIndex{};
    std::int32_t field2c{};
    std::int32_t steeringResumeTime{};
    bool steeringHeld{};
};

struct WareData {
    std::int32_t amount{};
};

struct DebrisData {
    std::int32_t density{};
};

struct WreckData {
    std::int32_t density{};
};

struct CameraData {
    ObjectRef source;
    ObjectRef destination;
    std::int32_t desiredDistance{};
    std::int32_t wareCount{};
    std::int32_t connectMode{};
    CameraRef camera;
};

struct SpecialData {
    std::int32_t mapColorMode{};
    std::int32_t videoChannel{};
    std::int32_t videoAssignment{};
};

struct NebulaData {
    std::array<std::int32_t, 16> parameters{};
};

struct ContainerMotion {
    std::int32_t lastUpdateTime{};
    Vec3 dockPosition{};
    Vec3 dockingApproach{};
    std::int32_t lightStep{};
    std::int32_t nextLightTime{};
    std::int32_t dockState{};
};

struct GateData {
    ContainerMotion motion;
    std::array<std::int32_t, 7> expiry{};
    std::array<ObjectRef, 7> passages{};
};

struct DockPort {
    std::array<InstanceRef, 6> animated{};
    std::int32_t animatedCount{};
    std::array<InstanceRef, 4> paths{};
    std::int32_t pathCount{};
    std::int32_t stage{};
    std::int32_t updateTime{};
    std::uint32_t animationFlags{};
    std::int32_t guideUntil{};
};

struct StationData {
    ContainerMotion motion;
    std::int32_t savedPortCount{};
    std::vector<DockPort> ports;
    std::uint32_t friendlyGroups{};
    std::uint32_t hostileGroups{};
    bool checkOtherRelation{};
};

struct FactoryData {
    StationData station;
    ObjectRef connectionParent;
};

struct TurretData {
    std::int32_t angleX{};
    std::int32_t angleY{};
    std::int32_t desiredX{};
    std::int32_t desiredY{};
    Vec3 localPosition{};
    Matrix3 localOrientation{};
    std::int32_t recenterTime{};
    std::int32_t callbackGroup{};
    std::int32_t callbackCookie{};
    std::int32_t earliestCompletion{};
    std::int32_t timeout{};
    ObjectRef aimObject;
};

struct ShipData {
    StationData station;
    std::int32_t collisionCount{};
    std::array<ObjectRef, 5> collisions{};
    std::int32_t courseInterval{};
    std::int32_t courseUpdateTime{};
    std::int32_t courseStageTime{};
    std::int32_t courseStage{};
    std::int32_t hue{};
    std::int32_t saturation{};
    ObjectRef courseDestination;
    Vec3 avoidancePosition{};
    Vec3 coursePosition{};
    std::int32_t dockPortIndex{};
    std::int32_t dockPathIndex{};
    std::int16_t courseType{};
    Vec3 courseParameters{};
    InstanceRef playerLight;
    std::int32_t maxAvoidShield{};
    std::int32_t rotationScale{};
    std::int32_t engineTuningFactor{};
    std::int32_t speedLimit{};
    std::int32_t maxSpeedOverride{};
    std::int32_t maxStrafeSpeedOverride{};
    std::int32_t avoidanceManeuver{};
    std::int32_t courseEarliest{};
    bool courseHasTimeout{};
    std::int32_t courseTimeoutTime{};
    std::int32_t rotationAcceleration{};
    std::int32_t laserEnergyTimes1000{};
    std::int32_t flightMode{};
    Matrix3 launchRelativeRotation{};
    Vec3 launchRelativePosition{};
    std::int32_t launchReleaseTime{};
    std::int32_t speedReductionFactor{};
    std::int32_t speedReductionEndTime{};
    std::int32_t damagePerSecond{};
    std::int32_t damageRemaining{};
    std::vector<TurretData> turrets;
};

using ObjectPayload = std::variant<std::monostate, SpaceData, SunData, PlanetData, BulletData, LaserData,
                                   ShieldData, MissileData, WareData, DebrisData, WreckData, CameraData,
                                   SpecialData, NebulaData, GateData, StationData, FactoryData, ShipData>;

struct SectorObject {
    std::int32_t id{};
    ObjectType type{};
    std::int16_t subtype{};
    ObjectFields fields;
    std::string name;
    ObjectPayload payload;
};

struct CutsceneTake {
    std::int32_t id{};
    TakeRef renderTake;
    ObjectRef space;
    std::int32_t takeField10{};
    std::vector<ObjectRef> pathObjects;
};

struct SectorState {
    bool mode{};
    bool simulationEnabled{};
    std::int32_t sectorField1c{};
    std::int32_t sectorField20{};
    std::int32_t sectorField34{};
    std::uint32_t clientDataFlags{};
    std::int32_t laserShots{};
    std::int32_t missilesFired{};
    std::int32_t laserHits{};
    std::int32_t missileHits{};
    std::int32_t distanceRemainder{};
    std::int32_t totalDistance{};
    std::int32_t inStoryCall{};
    ObjectRef player;
    std::vector<SectorObject> objects; // in X_TableNext order
    std::vector<CutsceneTake> takes;
};

struct SceneState;

class SectorSaveHost {
public:
    virtual ~SectorSaveHost() = default;
    virtual void reloadTypes() = 0;

    virtual void captureSectorState(SectorState&) {}

    virtual std::int32_t savedInstanceId(InstanceRef ref) const {
        return ref.flags2 & InstanceSaveFlag::OmitFromSave ? 0 : ref.id;
    }

    virtual int dockPortCount(ObjectType, std::int16_t subtype) const = 0;
    virtual int turretCount(const SectorObject&) const = 0;
    virtual int cutPathCount(TakeRef) const = 0;
    virtual void linkObjectsAndCleanUp(SectorState&) = 0;
};

bool writeSectors(Writer&, SectorState&, SectorSaveHost&);
bool readSectors(Reader&, SectorState&, SceneState&, SectorSaveHost&);

} // namespace x3fl::save

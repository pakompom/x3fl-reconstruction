#pragma once

#include "engine3d/scene/scene_jobs.hpp"
#include "sector/flight/flight.hpp"

#include <optional>
#include <span>

namespace x3fl::engine3d {
class SceneGraph;
}

namespace x3fl::sector {

struct TurretGun {
    const engine3d::SceneInstance* gun{};
    const engine3d::SceneInstance* shipRoot{};
    int size{};
};

struct Muzzle {
    engine3d::Vec3 worldPosition;
    engine3d::Vec3 worldDirection;
    engine3d::Vec3 localAnchor;
    TurretGun instance;
};

const types::Turret* turretDefinition(const types::ObjectDatabase&, const SectorObject&, int turret);
int firstLaserPosition(const types::ObjectDatabase&, const SectorObject&, int turret);
int turretLaserCount(const types::ObjectDatabase&, const SectorObject&, int turret);
bool assignedToTurret(const types::ObjectDatabase&, const SectorObject& ship, int turret,
                      const SectorObject& laser);
int cockpitTurret(const types::ObjectDatabase&, const SectorObject& ship, int cockpit);
bool turretRotationLimits(const types::ObjectDatabase&, const SectorObject& ship, int turret, int& stepX,
                          int& stepY);

class WeaponHost {
public:
    virtual ~WeaponHost() = default;
    virtual bool sectorMode() const = 0;
    // The scene graph owns these nodes. Body IDs are the same ones used for Components.
    virtual TurretGun findGun(const SectorObject& ship, int turret, int gun) = 0;
    virtual int bodyId(const types::Body&) = 0;
    virtual std::optional<int> loadGunBody(int bodyId) = 0;
    virtual engine3d::Vec3 turretDirection(const SectorObject& ship, int turret) = 0;
    virtual std::optional<int> scannerRange(const SectorObject& ship) = 0;
    virtual SectorObject* createAndRegister(MainType, std::int16_t subtype) = 0;
    virtual void destroyRegistered(SectorObject&) = 0;
    virtual void setMissileAppearance(SectorObject&, const types::Body&, const types::Cut&, int sound) = 0;
    virtual engine3d::SceneGraph& sceneGraph() = 0;
    virtual void buildBulletCollision(engine3d::SceneInstance&, engine3d::Vec3 dimensions, int offset,
                                      bool eight) = 0;
    virtual int cachedTotalSize(const SectorObject&) = 0;
    virtual void buildEightTriangleCollision(SectorObject&, engine3d::Vec3 dimensions, int offset) = 0;
    virtual void startInSpace(SectorObject&, SectorObject& space) = 0;
    virtual void playSound(SectorObject&, int sound) = 0;
    virtual void queueStory(int eventObjectId, std::string_view method, std::span<const int> args) = 0;
    virtual void updateMissileAlert(SectorObject&) = 0;
    virtual void killObject(SectorObject&, int cause, int attacker, int flags) = 0;
    // X_ScaleRandomInteger divides by RAND_MAX, so the upper endpoint can occur.
    virtual int scaledRandom(int inclusiveMaximum) = 0;
    virtual void syncWorldTransform(SectorObject&) = 0;
    virtual void createBulletLight(SectorObject&) = 0;
};

struct CockpitFiringView {
    const SectorObject* reference{};
    int cockpit{};
    SectorObject* tracked{};
    engine3d::Basis viewRotation{};
    std::function<bool()> cursorWithinTolerance;
    std::function<SectorObject*()> objectUnderCursor;
    std::function<engine3d::Vec3(int depth)> unproject;
    int viewMode{};
    engine3d::Euler viewAngles{};
    std::function<void(int yaw, int pitch)> setTurretView;
};

struct LaserServices {
    std::function<std::optional<CockpitFiringView>()> activeCockpit;
    std::function<int(const SectorObject&, int turret)> storyFiringMask;
    std::function<bool(const SectorObject&, int wareType, int subtype)> hasAmmunitionReload;
    std::function<void(const SectorObject&, int effect, int slot, engine3d::Vec3, const engine3d::Basis&)>
        launchEffect;
    std::function<engine3d::Cut*(const types::Cut&)> loadCut;
    std::function<void(const TurretGun&, const engine3d::Cut*, int path)> startGunJob;
    std::function<bool(SectorObject&)> testObjectTreeForCollisions;
    std::function<void(SectorObject&)> removeTractorBeam;
    bool cursorSteering{};
    int maxFireAngleCos{};
    int maxFireAngleTan{};
};

class SectorWeapons {
public:
    SectorCombat& combat;
    WeaponHost& host;
    int countedLaunches{};
    int bulletLightCounter{};
    int adaptiveDetailPercent{};
    int countedLaserShots{};
    int laserLightCounter{};
    LaserServices lasers;
    int fireLasers(SectorObject&, SectorObject* target, int turret, unsigned flags, int slotMask,
                   int gameTime, int frameDelta);
    void disconnectTractor(SectorObject&);
    int targetInTurretRange(const SectorObject& ship, const SectorObject& target, int turret, unsigned flags,
                            const engine3d::Vec3* aimDirection = nullptr);
    bool turretFiringDirection(const SectorObject&, int turret, const SectorObject& target,
                               engine3d::Vec3 origin, int firingMask, engine3d::Vec3* direction,
                               engine3d::Vec3* impact);
    bool localGunPosition(const SectorObject& ship, int turret, int gun, int component,
                          engine3d::Vec3& position);
    bool worldGunPosition(const SectorObject& ship, int turret, int gun, int component,
                          engine3d::Vec3& position);
    bool calculateAim(const SectorObject& ship, const SectorObject& target, engine3d::Vec3 muzzle,
                      int projectileSpeed, engine3d::Vec3* direction, engine3d::Vec3* impact,
                      bool aimAtCenter);
    SectorObject* shootMissile(SectorObject& ship, SectorObject* target, int turret, std::int16_t subtype,
                               unsigned flags, int launchIndex, int gameTime);
    bool remoteDetonate(const SectorObject& launcher);
    void positionBeam(SectorObject& bullet, int gameTime);
    void updateArcGeometry(SectorObject& bullet);
    void spawnBulletFragments(SectorObject& bullet, int gameTime);

private:
    const types::Component* laserSocket(int body, int component);
    std::optional<Muzzle> gunMuzzle(const SectorObject&, int turret, int index, const types::Gun&,
                                    int component = 0);
};

} // namespace x3fl::sector

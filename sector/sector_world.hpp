#pragma once

#include "../system/hash_table.hpp"
#include "cutscene_takes.hpp"
#include "native_commands.hpp"

#include <memory>

namespace x3fl {
class GameData;
}

namespace x3fl::types {
struct TypeId;
}

namespace x3fl::engine3d {
class SceneGraph;
struct DockPortDefinitions;
}

namespace x3fl::movie {
class MovieSystem;
}

namespace x3fl::sector {
void applySpecialBodyFlags(GameData&, engine3d::SceneInstance&);
void buildDockPortDefinitions(GameData&, engine3d::Cut&, engine3d::DockPortDefinitions&);

struct WorldServices {
    std::function<int()> systemTimer;
    std::function<std::optional<std::string_view>(const story::Value&)> resolveString;
    std::function<void(bool force)> freeBodyResources;
    std::function<void()> resetFrameTimers;
    std::function<bool(int objectClass, int baseClass)> hasClass;
    std::function<void(int eventObject, std::string_view, std::span<const int>)> queueStory;
    std::function<void(int eventObject, std::string_view, std::span<const story::Value>)> callStoryValues;
    std::function<std::optional<int>(const SectorObject&, std::string_view, std::span<const int>)> callStory;
    std::function<void(int group, int cookie, int value)> sendInteger;
    std::function<void(std::string_view, std::span<const int>)> callGlobal;
    std::function<std::string(int page, int text)> text;
    std::function<void(std::string_view)> report;
    std::function<std::string()> currentStoryAddress;
    std::function<void(SectorObject&, int)> damageFeedback;
    std::function<void(int, int, int)> forceEffect;
    std::function<SectorObject*()> activeViewObject;
    std::function<const engine3d::SceneInstance*()> sectorCamera;
    std::function<void(bool)> missileThreat;
    std::function<void(SectorObject&)> movingEffects;
    std::function<void(engine3d::JobScene&)> releaseSceneEffects;
    std::function<void(engine3d::JobScene&, int body, engine3d::Vec3, int size)> relativeExplosion;
    std::function<void(int kind, int key, int definition, SectorObject&)> objectEffect;
    std::function<bool(const SectorObject&)> internalView;
    std::function<void(SectorObject&, const SectorObject&)> impactVisual;
    std::function<void(SectorObject&, const SectorObject&)> impactAudio;
    std::function<void(SectorObject&, SectorObject*, int)> deathEffect;
    std::function<void(SectorObject&)> explosionSound;
    std::function<void(SectorObject&)> missileAlert;
    std::function<void(SectorObject&, int)> objectSound;
    std::function<void(SectorObject&)> removedFromInstruments;
    std::function<void(SectorObject&)> removedFromEffects;
    std::function<void(SectorObject&)> removedFromTakes;
};

class SectorWorld final : public CombatEffects, public WeaponHost {
public:
    SectorWorld(GameData&, std::uint32_t& inputFlags);
    ~SectorWorld() override;
    SectorWorld(const SectorWorld&) = delete;
    SectorWorld& operator=(const SectorWorld&) = delete;

    GameData& data;
    movie::MovieSystem* movies{};
    WorldServices services;
    SectorCombat combat;
    SectorWeapons weapons;
    ThrottleInput throttle;
    FlightControls flight;
    SectorNativeCommands natives;
    CutsceneTakes takes{*this};
    bool mode{};
    bool simulationEnabled{};
    int sectorField1c{};
    int sectorField20{};
    int sectorField34{};
    int inStoryCall{};
    int laserHits{};
    int missileHits{};
    int clientDataFlags{};
    int timeScale{65536};

    std::optional<int> storyResult;
    void onStoryInteger(int objectId, int value);
    SectorObject* SA_TryFindObjectByID(int id) const;
    SectorObject* SA_FindObjectByID(int id) const;

    SectorObject* find(int id) const {
        return SA_TryFindObjectByID(id);
    }

    void reportLookupFailure(std::string_view message) const;
    engine3d::SceneInstance* findCockpitInstance(const SectorObject&, int index);
    SectorObject* findSpace(int id) const;
    types::TypeId debrisTypeAtDensity(types::TypeId type, int density);
    engine3d::SceneInstance* buildObjectCutScene(int cutId, engine3d::SceneInstance* root,
                                                 SectorObject* owner);
    std::vector<SectorObject*> objects() const;

    std::span<SectorObject* const> unlinked() const {
        return roots_;
    }

    SectorObject* create(MainType type, std::int16_t subtype);
    SectorObject* createWithId(MainType type, std::int16_t subtype, int savedId);
    SectorObject* allocateForLoad(MainType, std::int16_t subtype, int savedId);
    void setClock(int gameTime, int frameDelta);
    void configure();
    void configureSimulation(bool enabled, bool playEffects);

    bool sectorMode() const override {
        return mode;
    }

    void linkLoadedObject(SectorObject&, SectorObject* container);
    void reset();
    void purge();
    void update(int gameTime, int frameDelta);

    std::optional<story::NativeResult> dispatch(std::uint16_t command, std::span<const story::Value>,
                                                int task);
    void setPosition(SectorObject&, engine3d::Vec3);
    void setRotation(SectorObject&, engine3d::Euler);
    void setDirection(SectorObject&, engine3d::Vec3);
    void setPlayer(SectorObject&, bool enabled);
    bool isCollectible(const SectorObject&) const;
    bool findClearPosition(SectorObject&, const SectorObject* anchor);
    int distanceToSectorCamera(const SectorObject&, bool inFront) const;
    bool withinAnimationRange(const SectorObject&, bool inFront) const;
    bool shouldUseHighDetail(const SectorObject&) const;
    bool updateDetailLevel(SectorObject&, bool force, bool highDetail);
    bool findSafePosition(SectorObject&, engine3d::Vec3 desired);
    void connectTractor(SectorObject&, SectorObject&, engine3d::Vec3 local);
    int approach(SectorObject& ship, SectorObject& owner, int distance) const;
    const types::Dummy* dockDefinition(const SectorObject&, int port) const;
    engine3d::SceneInstance* dockNode(const SectorObject& owner, int port, int shipClass,
                                      int path = -1) const;
    engine3d::SceneInstance* dockNodeForShipType(const SectorObject& owner, int port, int shipSubtype,
                                                 int path = -1) const;
    bool dockTransform(const SectorObject& owner, int port, const SectorObject* ship, int path,
                       engine3d::Vec3& pos, bool departing = false, engine3d::Vec3* direction = nullptr,
                       int* distance = nullptr, int clearance = 0) const;
    bool moveIntoContainer(SectorObject&, SectorObject& owner);
    void setGroup(SectorObject&, int group);
    int startInHangar(SectorObject& ship, SectorObject& owner, int port);
    void launchFromHangar(SectorObject& ship, SectorObject& owner);
    bool setShipAtDockPort(SectorObject&, int port, SectorObject* ship, unsigned flags);
    void startDockAnimation(SectorObject&, int port, int shipClass, int mode);
    void setMountedLaserVisibility(SectorObject&, int slot, bool visible);
    void dropReferences(SectorObject& removed, bool keepProjectileOwners);
    void markForRemoval(SectorObject&);
    void radialDamage(SectorObject& space, SectorObject& source, int damage, int radius,
                      SectorObject* excluded, bool creditExcluded);
    void startInSpace(SectorObject&, SectorObject&) override;
    void killObject(SectorObject&, int cause, int attacker, int flags) override;
    void destroyRegistered(SectorObject&) override;
    void stopTask(SectorObject&, int result);
    void stopTurretTask(SectorObject&, int turret, int result);

    engine3d::SceneGraph& sceneGraph() override;
    TurretGun findGun(const SectorObject&, int turret, int gun) override;
    engine3d::Vec3 turretDirection(const SectorObject&, int turret) override;
    int bodyId(const types::Body&) override;
    std::optional<int> loadGunBody(int) override;
    SectorObject* createAndRegister(MainType, std::int16_t) override;
    std::optional<int> scannerRange(const SectorObject&) override;
    void setMissileAppearance(SectorObject&, const types::Body&, const types::Cut&, int sound) override;
    int cachedTotalSize(const SectorObject&) override;
    void buildEightTriangleCollision(SectorObject&, engine3d::Vec3, int offset) override;
    void syncWorldTransform(SectorObject&) override;
    void createBulletLight(SectorObject&) override;
    void playSound(SectorObject&, int sound) override;
    void queueStory(int, std::string_view, std::span<const int>) override;
    void updateMissileAlert(SectorObject&) override;
    int scaledRandom(int maximum) override;
    int randomInteger(int exclusiveMaximum) override;
    void cockpitDamageFeedback(SectorObject&, int) override;
    bool mainMonitorUsesInternalView(const SectorObject&) override;
    void collisionImpact(SectorObject&, const SectorObject&) override;
    void impactSound(SectorObject&, const SectorObject&) override;

private:
    system::HashTable<std::unique_ptr<SectorObject>> registry_;
    std::vector<SectorObject*> roots_;
    int now_{};
    int frameTime_{};
    int dockTunnelBody_{};
    int tractorBreak_{666000};
    int tractorSpring_{388500};
    int tractorSpeed_{40000};
    int tractorStiffness_{4369};
    int swarmCount_{8};
    int swarmRotationTime_{15000};
    int swarmWiggle_{8192};
    void initialize(SectorObject&, MainType, std::int16_t);
    void initializeAppearance(SectorObject&, int instanceFlags, int instanceFlags2, int sound);
    void createCutInstances(SectorObject&);
    void setBodySound(SectorObject&, int);
    void configureCockpits(SectorObject&, const types::Ship&);
    void buildBulletCollision(engine3d::SceneInstance&, engine3d::Vec3 dimensions, int offset,
                              bool eight) override;
    void clearReferences(SectorObject&, SectorObject& removed, bool keepProjectileOwners);
    void unlink(SectorObject&);
    void leaveSpace(SectorObject&);
    std::optional<story::NativeResult> dispatchActors(std::uint16_t, std::span<const story::Value>);
    void restoreObjectBodies(SectorObject&);
    static void computeLocalImpactPosition(SectorObject& shot, SectorObject& target);
    story::Value createFactoryConnections(SectorObject&, const story::Array* factories);
    story::NativeResult dispatchSceneCreation(std::uint16_t, std::span<const story::Value>, int task);
    bool decoupleShip(SectorObject*, int scriptOwner, int cutId, int context);
    int startInGameScene(SectorObject* owner, int scriptOwner, int cutId, int context, bool detachedPaths);
    void updateCourses(SectorObject&);
    static void setLocalPosition(SectorObject&, engine3d::Vec3);
    static void resetWarp(SectorObject&);
    std::optional<story::NativeResult> dispatchCourse(std::uint16_t, std::span<const story::Value>, int task);
    void updateShipCourse(SectorObject&, SectorObject& space, int dt);
    void updateAttackCourse(SectorObject&);
    void updateEscortCourse(SectorObject&);
    void updateDefensiveCourse(SectorObject&);
    void updateCollectCourse(SectorObject&);
    void updateAvoidCourse(SectorObject&);
    void updateDockCourse(SectorObject&, int dt);
    void updateHangarClearance(SectorObject&, SectorObject&);
    void updateContainerApproach(SectorObject&, SectorObject&);
    bool courseDue(SectorObject&);
    enum class CourseResult : int { Completed = 1, Failed = 3, TimedOut = 13 };
    void finishCourse(SectorObject&, CourseResult result, int next = ShipCourse::Stopped);
    std::optional<story::NativeResult> dispatchVideo(std::uint16_t, std::span<const story::Value>);
    void setTextureMovieIndex(SectorObject&, int index);
    void updateSectorVideo(SectorObject&);
    void updateObjects(SectorObject&);
    void updateDockPortGeometry(SectorObject&);
    void animateGate(SectorObject&);
    void integrateSpace(SectorObject&);
    void syncLocalTransform(SectorObject&);
    void updateTurretAimAndModels(SectorObject&);
    void updateShipEngines(SectorObject&, int topSpeed, int dt, int previousSpeed,
                           engine3d::Vec3 previousRates);
    void integrateBullet(SectorObject&, int dt);
    void updateCameraCourse(SectorObject&);
    void updateTractorLink(SectorObject&);
    void applyTractorForce(SectorObject&, int dt);
    bool checkPlacement(SectorObject&);
    void updateMissileCourse(SectorObject&, SectorObject& space, bool& threat);
    void decoupleMissile(SectorObject&, int cut);
    void updateAttachments(SectorObject&);
    void checkCollisions(SectorObject&);
    bool shouldAvoid(SectorObject& ship, SectorObject& obstacle);
    bool avoidancePath(SectorObject& ship, SectorObject& obstacle, int distance,
                       engine3d::SceneInstance** hit = nullptr);
    void updateAvoidance(SectorObject& ship, SectorObject& obstacle, int distance);
    void collide(SectorObject& first, SectorObject& second);
    bool ignoreCollision(const SectorObject& first, const SectorObject& second) const;
    SectorObject* testBulletTree(SectorObject&);
};
} // namespace x3fl::sector

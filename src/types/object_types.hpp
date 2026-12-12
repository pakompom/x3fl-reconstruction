#pragma once
#include "ego_reader.hpp"
#include "global_id.hpp"

#include <array>
#include <functional>
#include <iosfwd>
#include <optional>
#include <unordered_set>
#include <variant>
#include <vector>

namespace x3fl::engine3d {
struct Cut;
}

namespace x3fl::vfs {
class AssetStore;
}

namespace x3fl::types {

enum class MainType : std::uint16_t {
    Bullet,
    Space,
    Background,
    Sun,
    Planet,
    Dock,
    Factory,
    Ship,
    Laser,
    Shield,
    Missile,
    Energy,
    Natural,
    Bio,
    Food,
    Minerals,
    Tech,
    Asteroid,
    WarpGate,
    Camera,
    Special,
    Nebula,
    InStation,
    Dummy,
    Command,
    Cockpit,
    DataType,
    ExplosionBody,
    Debris,
    DockWreck,
    FactoryWreck,
    ShipWreck
};

using Word = std::int32_t;
using Triple = std::array<Word, 3>;

struct Body {
    std::string name;
    std::optional<Word> id;
};

struct Cut {
    std::string name;
    std::optional<Word> id;
};

struct TypeHeader {
    Body body;
    Body componentBody;

    Triple rotationStep{};
    Word groupSubType{};
    Word textId{};

    Word volume{};
    Word relativeValue{};
    Word primaryPriceVariation{};
    Word secondaryPriceVariation{};

    Word transportClass{};
    Word playerRelativeValue{};
    Word minNotoriety{};
    Word videoId{};
    Word skin{};
    std::string subtypeName;
};

struct Bullet {
    // TBullets fly flags. O_FireLasers: Linux 0x080fff80 | Windows 0x0044e310
    enum Flag : Word {
        Pac = 1 << 0,
        Beam = 1 << 1,
        Zigzag = 1 << 2,
        Area = 1 << 3,
        DisableShields = 1 << 4,
        IgnoreShields = 1 << 5,
        UseAmmo = 1 << 6,
        Repair = 1 << 7,
        Flak = 1 << 8,
        ReduceSpeed = 1 << 9,
        DrainWeapons = 1 << 10,
        DamageOverTime = 1 << 11,
        Fragmentation = 1 << 12,
        Charged = 1 << 13,
        Continuous = Beam | Zigzag
    };

    Word sectorShieldDamage{};
    Word energyConsumption{};
    Word impactSound{};
    Word lifetime{};

    Word speed{};
    Word flags{};
    Triple color{};
    Triple hitBox{};

    Word trailEffect{};
    Word impactEffect{};
    Word launchEffect{};
    Word sectorHullDamage{};

    Word particleEffect{};
    Word ambientSound{};
    Word soundVolumeMin{};
    Word soundVolumeMax{};

    Word chargeTime{};
    Word slowdownPercent{};
    Word slowdownDuration{};
    Word weaponEnergyDrain{};

    Word damageOverTimeEnergy{};
    Word damageOverTimeDuration{};
    Word fragmentBulletSubType{};
    Word fragmentCount{};
    Word chargedEnergyMultiplier{};
    Word chargedSizeMultiplier{};

    Word outOfSectorShieldDamage{};
    Word outOfSectorHullDamage{};
};

struct Laser {
    Word reloadTime{};
    Word sound{};
    Word bulletSubType{};
    Word energyMax{};
    Word recharge{};
    Word iconId{};
};

struct Shield {
    Word maxPowerUsed{};
    Word energyMax{};
    Word hitEffect{};
    Word efficiency{};
};

struct Missile {
    // TMissiles guidance flags. Sector_UpdateObjectCourses: Linux 0x08112400 | Windows 0x0045c810
    enum Flag : Word {
        NoLockRequired = 1 << 0,
        Unguided = 1 << 1,
        Swarm = 1 << 2,
        HeatSeeker = 1 << 3,
        MultiWarhead = 1 << 4,
        ProximityFuse = 1 << 5,
        ManualDetonation = 1 << 6,
        Firestorm = 1 << 7,
        ManualGuidance = 1 << 8
    };

    bool seeksEnemy() const {
        return (guidance & (NoLockRequired | Unguided)) == NoLockRequired;
    }

    Word speed{};
    Word acceleration{};
    Word launchSound{};
    Word ambientSound{};
    Word collisionType{};
    Word maxDamage{};

    Word blastRadius{};
    Word lifetime{};

    Word trailEffect{};
    Word glowEffect{};
    Word explosionSound{};
    Word soundVolumeMin{};
    Word soundVolumeMax{};
    Word impactEffect{};
    Word explosionEffect{};

    Word particleEffect{};

    Word guidance{};
    Word launchDelay{};
    Word iconId{};

    Cut scene;
    Word bodyExplosion{}; // Native 0x80, skipped by the TMissiles reader.
};

struct CockpitPlacement {
    Word index{};
    Word turretIndex{};

    Body body;
    Word path{};
    Word cockpitType{};
    Word textId{};
};

struct Gun {
    Word index{};
    Word count{};
    Body primaryBody;
    Word primaryPath{};
    Body secondaryBody;
    Word secondaryPath{};
};

struct Turret {
    Word firstLaserPosition{};
    Word laserCount{};
    Word index{};
    Word textId{};

    Word laserClassMask{};
    std::vector<Gun> guns;
};

struct Ship {
    Word maxSpeed{};
    Word acceleration{};
    Word engineSound{};
    Word engineEffect{};
    Word engineColor{};
    Word engineGlow{};

    Word shieldPowerGeneration{};
    Word soundVolumeMin{};
    Word soundVolumeMax{};

    Cut scene;
    Cut cockpitScene;

    Word laserClassMask{};
    Word maxLasers{};
    Word laserPowerMax{};
    Word laserPowerReload{};

    Word maxShieldType{};
    Word maxShields{};
    Word maxMissileType{};
    Word missileClassMask{};
    Word maxMissiles{};

    Word speedTunings{};
    Word rudderTunings{};
    Word cargoCapacity{};
    Word maxCargoCapacity{};
    Word wareList{};
    // ORIGINAL_BEHAVIOR: Both TShips loaders set this to -1 without consuming a column.
    // Loading Flight.txt alone therefore leaves the ship's flight angles at zero.
    Word flightProfile{-1};

    std::array<std::pair<Word, Word>, 6> cockpitTypesAndText{};

    Word dockBaySize{};
    Word maxTransportClass{};
    Word defaultRace{};
    Word maxHull{};
    Word explosionEffect{};
    Word bodyExplosion{};

    Word particleEffect{};
    Word variation{};
    Word angularAcceleration{};
    Word objectClass{};

    std::vector<CockpitPlacement> cockpits;

    std::vector<Turret> turrets;
};

struct Station {
    Word flybySound{};
    Word dockingDistance{};
    Word rendezvousDistance{};
    Word soundVolume{};

    Cut scene;
    Word interior{};
    Word race{};
    Word explosionEffect{};
    Word bodyExplosion{};

    Word shieldPowerGeneration{};
    Word iconId{};
};

struct Factory : Station {
    Word scaleFactor{};
};

struct Dock : Station {};

struct Asteroid {
    Cut scene;
    Word explosionEffect{};
    Word bodyExplosion{};
    Cut debrisMap;
};

struct Debris {
    Cut scene;
    Word density{};
    Body reducedBody;
    Cut debrisMap;
};

struct Wreck {
    Cut scene;
    Word density{};
    Body reducedBody;
};

struct Gate {
    Cut scene;
};

struct Special {
    Cut scene;
};

struct Cockpit {
    Cut scene;

    Word laserClassMask{};
};

struct Sun {
    Cut scene;
    Word lensflareType{};
};

struct Planet {
    Triple color{};

    Cut scene;
    std::array<std::pair<Body, Word>, 8> atmosphere{};
};

struct Background {
    std::string family;
    std::vector<Body> stars;
    std::vector<Body> nebulae;
    std::vector<Body> outerNebulae;

    std::array<Body, 8> dust;
    std::array<Word, 8> dustRates{};
    Word dustCount{};

    Triple ambient{};
    Word hue{};
    Word fogNear{};
    Word fogFar{};
    Word stardustDensity{};
    Triple stardustColor{};
};

void resolveBackgroundBodies(Background& background, int stars, int nebulae, int outside,
                             const std::function<Body(std::string)>& resolve);

using TypeData = std::variant<std::monostate, Bullet, Laser, Shield, Missile, Ship, Factory, Dock, Asteroid,
                              Debris, Wreck, Gate, Special, Cockpit, Sun, Planet, Background>;

struct ObjectType {
    TypeHeader common;
    TypeData data;
};

struct FlightMode {
    Triple angles;
    Word flags;
};

using FlightProfile = std::array<FlightMode, 5>;

struct Video {
    std::array<Word, 4> channels{};
    Word channelCount{};
    Word movie{};
    Triple start{};
    Triple end{}; // minutes, seconds, milliseconds
};

struct Dummy {
    Body body;
    Word flags{};
    Word stateCount{};
    std::array<Cut, 4> states;
    std::vector<std::pair<Body, Word>> gunParts;
    std::array<std::pair<Word, Word>, 5> animationRanges{};
};

struct Component {
    Word flags{};
    Triple position{};
    Triple direction{};
};

struct BodyComponents {
    Body body;
    std::vector<Component> components;
};

using ComponentGroups = std::array<std::vector<BodyComponents>, 3>;

struct TypeMatches {
    Word flags{};
    using Resource = std::variant<Body, Cut>;
    std::vector<std::array<Resource, 3>> rows;
};

// The game registers model names as soon as the table references them. A reader without
// a live scene keeps the spelling, so it can also inspect the original asset independently.
struct SceneHost {
    virtual ~SceneHost() = default;
    virtual Word bodyId(std::string_view) = 0;
    virtual Word cutId(std::string_view) = 0;
    virtual const engine3d::Cut* loadAnimation(const Cut&) = 0;
    virtual void buildDockPorts(MainType, Word subtype, const Cut& scene) = 0;

    virtual void scanComponentBodies(ComponentGroups&, std::unordered_set<Word>&, Word, Word) {}

    virtual void deriveShipCockpitsAndGuns(Ship&, const Body& mainBody) = 0;
};

using ReadTable = std::function<std::optional<std::vector<std::uint8_t>>(std::string_view stem)>;
using Report = std::function<void(std::string_view)>;

class ObjectDatabase {
public:
    std::array<std::vector<ObjectType>, 32> tables;
    std::vector<std::pair<Word, Word>> globals;
    std::vector<FlightProfile> flight;
    std::vector<Video> videos;
    std::vector<std::vector<Word>> videoLists;
    std::vector<std::vector<Word>> wareLists;

    std::array<std::vector<Dummy>, 5> dummies;
    std::array<std::vector<Body>, 13> specialBodies;
    ComponentGroups components;
    TypeMatches mineMatches;

    void load(const vfs::AssetStore&, SceneHost* = nullptr, const Report& = {}, int language = 44);
    void load(const ReadTable&, SceneHost* = nullptr, const Report& = {},
              const std::function<void()>& writeGeneratedComponents = {});
    void writeComponents(std::ostream& destination) const;
    void readGlobals(EgoReader&, const Report& report = {});
    void readTable(MainType, EgoReader&, SceneHost* = nullptr, const Report& = {},
                   std::unordered_set<Word>* componentSearch = nullptr);
    Word typeCode(std::string_view name, const Report& = {}) const;
    Word subtype(MainType, std::string_view name, const Report& = {}) const;
    static Word groupTypeCode(std::string_view name, const Report& = {});
    Word global(Word id, Word fallback) const;
    Word wareCount(Word list, MainType, std::int16_t subtype) const;
    static bool SA_ValidateMainType(int main, const Report& report = {});
    bool SA_ValidateMainAndSubType(int main, Word subtype, const Report& report = {}) const;

    const ObjectType* find(MainType type, Word subtype) const {
        const auto main = static_cast<unsigned>(type);
        return main < tables.size() && unsigned(subtype) < tables[main].size() ? &tables[main][subtype]
                                                                               : nullptr;
    }

private:
    template <class Source>
    void loadTables(Source&&, SceneHost*, const Report&, const std::function<void()>&);
};

std::string_view tableStem(MainType);
Names groupNames(MainType);
Names iconNames();
Names globalNames();
Names objectClasses();

} // namespace x3fl::types

#include "combat.hpp"

#include "engine3d/scene/scene_jobs.hpp"
#include "game/profile.hpp"
#include "sector/object_subtypes.hpp"
#include "types/dock_flags.hpp"

#include <algorithm>
#include <stdexcept>

namespace x3::sector {
using types::Bullet;
using types::Missile;

namespace {

using engine3d::add;
using engine3d::fixedDiv;
using engine3d::fixedMul;
using engine3d::mulDiv;
using engine3d::sub;
using engine3d::Word;
using engine3d::wrap;
constexpr int kFullCharge = 65536000;

bool specialHull(int subtype) {
    return subtype == SS_SPECIAL_AS_ORE || subtype == SS_SPECIAL_AS_SIL || subtype == SS_SPECIAL_AS_NIV;
}

bool isFactionActor(MainType kind) {
    return kind >= MainType::Dock && kind <= MainType::Ship;
}

std::uint32_t groupBit(int group) {
    return 1u << (static_cast<unsigned>(group) & 31u);
}

const auto& children(const SectorObject& object, MainType type) {
    return object.children[static_cast<unsigned>(type)];
}

} // namespace

// Windows TC 0x00431000, AP 0x0042f8a0, FL 0x0044ffcc. FL narrows each component
// before the double-precision products for gun selection, collisions and camera distance.
double sectorDistanceSquared(engine3d::Vec3 d) {
    const bool narrow = gameEdition() == GameEdition::FL;
    const double x = narrow ? double(float(d.x)) : d.x;
    const double y = narrow ? double(float(d.y)) : d.y;
    const double z = narrow ? double(float(d.z)) : d.z;
    return x * x + y * y + z * z;
}

// O_ShipSkipsDockingApproach. Linux 0x080f82f0 | Windows 0x00449730
bool skipsDockingApproach(const SectorObject& object, const types::ObjectDatabase& database) {
    if (object.type != MainType::Ship) {
        return false;
    }
    const auto* definition = database.find(MainType::Ship, object.subtype);
    if (!definition) {
        return false;
    }
    // ORIGINAL_BUG: These are ship subtype numbers, but the game compares them to the ship class.
    switch (definition->common.groupSubType) {
    case SS_SH_SAT:
    case SS_SH_MINE_1:
    case SS_SH_ORBITALLASER:
    case SS_SH_SPACEFLY:
    case SS_SH_SAT2:
    case SS_SH_TR_MINE:
    case SS_SH_MINE_2:
    case SS_SH_MINE_3:
    case SS_SH_TR_ORBITALLASER:
        return true;
    default:
        return false;
    }
}

// Linux 0x080f8370 | Windows 0x004497e0
bool canContainObjects(const SectorObject& object) {
    return object.type == MainType::Ship || object.hasDockingFacilities() || object.type == MainType::Space ||
           object.type == MainType::WarpGate;
}

// Linux 0x0810f3e0 | Windows 0x0045a270
void setGroupRelation(SectorObject& object, int group, int value) {
    if (!isFactionActor(object.type) || group < 0) {
        return;
    }
    // ORIGINAL_BEHAVIOR: Setting the actor's own group neutral or hostile still marks it friendly.
    auto mask = groupBit(group);
    if (value > 0 || group == object.group) {
        object.friendlyGroups |= mask;
        object.hostileGroups &= ~mask;
    } else {
        object.friendlyGroups &= ~mask;
        if (value < 0) {
            object.hostileGroups |= mask;
        } else {
            object.hostileGroups &= ~mask;
        }
    }
}

// Linux 0x0810f4e0 | Windows 0x0045a300
int groupRelation(const SectorObject& object, const SectorObject* other) {
    if (!other) {
        return 0;
    }
    if (other->isFlyingMissile() && other->missileLauncher != &object && other->group != object.group) {
        return -1;
    }
    if ((object.flags2 & SectorObject::IgnoreGroupRelations) || !isFactionActor(object.type) ||
        other->group < 0) {
        return 0;
    }
    auto bit = groupBit(other->group);
    if (object.friendlyGroups & bit) {
        return 1;
    }
    return object.hostileGroups & bit ? -1 : 0;
}

// Linux 0x0810f5c0 | Windows 0x0045a3f0
int relation(const SectorObject& object, const SectorObject* other) {
    if (!other) {
        return 0;
    }
    if (isFactionActor(object.type) && object.adoptOtherHostility && groupRelation(*other, &object) < 0) {
        return -1;
    }
    return groupRelation(object, other);
}

// Linux 0x0810f560 | Windows 0x0045a390
bool isEnemy(const SectorObject& object, const SectorObject* other) {
    return relation(object, other) < 0;
}

// Linux 0x0810e0e0 | Windows 0x00458fa0
int wareAmount(const SectorObject& object) {
    if (object.type >= MainType::Laser && object.type <= MainType::Tech) {
        return object.wareCount;
    }
    return object.type == MainType::Camera ? object.cameraWareCount : 1;
}

// Linux 0x0810e110 | Windows 0x00458fe0
void setWareAmount(SectorObject& object, int count) {
    if (object.type >= MainType::Laser && object.type <= MainType::Tech) {
        object.wareCount = count;
    } else if (object.type == MainType::Camera) {
        object.cameraWareCount = count;
    }
}

// Linux 0x0810ef80 | Windows 0x00459d80
bool shouldPlaySectorEffects(const SectorObject& object, const SectorObject* player) {
    return object.parent && object.parent->type == MainType::Space &&
           (!(object.parent->spaceFlags & SectorObject::EffectsInPlayerSectorOnly) || !player ||
            object.parent == player->parent);
}

// Linux 0x0810d110 | Windows 0x00458410
int SectorCombat::maxHull(const SectorObject& object) const {
    if (object.flags & SectorObject::BulletObject) {
        return 0;
    }
    if (object.type == MainType::Missile && !(object.flags & SectorObject::LaunchedMissile)) {
        return hullSettings.container;
    }
    return typeMaxHull(object.type, object.subtype);
}

// Linux 0x0810d160 | Windows 0x00458450
int SectorCombat::setHull(SectorObject& object, int value) const {
    int limit = maxHull(object);
    return object.hull = value < 0 ? 0 : std::min(limit, value);
}

// Linux 0x0810d1a0 | Windows 0x004584b0
void SectorCombat::applyHullDamage(SectorObject& object, int damage) const {
    if (!(object.type >= MainType::Dock && object.type <= MainType::Tech) &&
        !(object.type == MainType::Special && specialHull(object.subtype))) {
        return;
    }
    object.hull = sub(object.hull, damage);
    if (object.hull < 0) {
        object.hull = 0;
    } else if (damage < 0) {
        object.hull = std::min(object.hull, maxHull(object));
    }
    if (object.flags2 & SectorObject::ProtectHull) {
        // ORIGINAL_BEHAVIOR: A hit on a protected object can raise its hull to 93 percent.
        object.hull = std::max(object.hull, engine3d::wrappingProduct(93, maxHull(object)) / 100);
    }
}

// Linux 0x0810d590 | Windows 0x00458830
int SectorCombat::setShield(SectorObject& object, int value) const {
    if (!canContainObjects(object)) {
        return 0;
    }
    int limit = maxShield(object);
    if (!limit) {
        return 0;
    }
    // ORIGINAL_BEHAVIOR: The setter accepts negative energy and gives every shield the same fraction.
    value = std::min(limit, value);
    int charge = mulDiv(value, kFullCharge, limit);
    for (auto* item : children(object, MainType::Shield)) {
        item->shieldCharge = charge;
    }
    return value;
}

// Linux 0x080ff670 | Windows counterpart unlocated
void SectorCombat::dischargeShields(SectorObject& object) const {
    if (canContainObjects(object)) {
        // ORIGINAL_BUG: Discharging sets all shield charges to 3,276,000, even on an empty shield.
        for (auto* item : children(object, MainType::Shield)) {
            item->shieldCharge = 3276000;
        }
    }
}

// Linux 0x0810d790 | Windows 0x00458970
int SectorCombat::setLaser(SectorObject& object, int value) const {
    if (!canContainObjects(object)) {
        return 0;
    }
    int energy = std::min(maxLaser(object), value);
    // ORIGINAL_BEHAVIOR: The lower end is unclamped; negative laser energy survives the assignment.
    object.laserEnergyTimes1000 = engine3d::wrappingProduct(energy, 1000);
    return energy;
}

// Linux 0x0810d6c0 | Windows inlined in O_FindNearestEnemyByStrength 0x004597c0
int SectorCombat::strength(const SectorObject& object) const {
    return add(laser(object), shield(object));
}

// Linux 0x08108310 | Windows counterpart unlocated
bool SectorCombat::passesShipStrengthCheck(const SectorObject& object, const SectorObject& other) const {
    if (object.type != MainType::Ship) {
        return false;
    }
    if (other.type != MainType::Ship || !isEnemy(object, &other)) {
        return true;
    }
    return add(shield(object), object.hull) / 10 < add(other.hull, shield(other));
}

// Linux 0x080ff730 | Windows 0x0044dd20
std::pair<int, int> SectorCombat::equippedLaserRangeLimits(const SectorObject& object) const {
    int low = INT32_MAX;
    int high = 0;
    for (auto* item : children(object, MainType::Laser)) {
        int range = item->type == MainType::Laser ? projectileRange(*item) : 0;
        low = std::min(low, range);
        high = std::max(high, range);
    }
    return {low == INT32_MAX ? 0 : low, high};
}

namespace {
template <class Accept>
SectorObject* scanEnemies(const SectorObject& observer, const SectorObject& origin, int radius,
                          Accept accept) {
    if (!observer.parent || observer.parent->type != MainType::Space || !origin.hasInstance) {
        return nullptr;
    }
    SectorObject* found = nullptr;
    // Native end-sentinel lists are visited in ascending main-type order.
    for (const auto& group : observer.parent->children) {
        for (SectorObject* item : group) {
            if (!accept(*item) || item == &observer || item == &origin || !isEnemy(observer, item) ||
                (item->flags & SectorObject::BulletObject) || !item->hasInstance) {
                continue;
            }
            int range = engine3d::distance(origin.instancePosition, item->instancePosition);
            // ORIGINAL_BEHAVIOR: The search excludes the radius itself. Ties at integer
            // distance keep the first enemy in type and list order.
            if (range < radius) {
                radius = range;
                found = item;
            }
        }
    }
    return found;
}
} // namespace

// Linux 0x0810ed30 | Windows 0x00459af0
SectorObject* SectorCombat::nearestEnemy(const SectorObject& object, int radius) const {
    return scanEnemies(object, object, radius, [](const auto&) { return true; });
}

// Linux 0x0810ee30 | Windows 0x00459c10
SectorObject* SectorCombat::nearestEnemyFrom(const SectorObject& object, const SectorObject& origin,
                                             int radius) const {
    return scanEnemies(object, origin, radius, [](const auto&) { return true; });
}

// Linux 0x0810eaa0 | Windows 0x004597c0
SectorObject* SectorCombat::nearestEnemyByStrength(const SectorObject& object, int lower, int upper,
                                                   int radius) const {
    return scanEnemies(object, object, radius, [&](const SectorObject& target) {
        int value = strength(target);
        return lower < value && value < upper;
    });
}

namespace {
const types::ObjectType& record(const types::ObjectDatabase& database, MainType type, int subtype) {
    if (auto typeRecord = database.find(type, subtype)) {
        return *typeRecord;
    }
    throw std::out_of_range("sector object references an absent type definition");
}

template <class T> const T& definition(const types::ObjectDatabase& database, MainType kind, int subtype) {
    return std::get<T>(record(database, kind, subtype).data);
}
} // namespace

SectorCombat::SectorCombat(const types::ObjectDatabase& database, CombatEffects& host)
    : database(database), effects(host) {
    loadGlobalParameters();
}

// Linux 0x080e86d0 | Windows 0x0043cc10 (the hull-setting reads in SA_ApplyGlobalParameters)
void SectorCombat::loadGlobalParameters() {
    hullSettings = HullSettings{};
    auto load = [&](int id, int& value) { value = database.global(id, value); };
    auto& h = hullSettings;
    load(types::SG_MAXHULL_CONTAINER, h.container);
    // TC 0x00434a40, 0x0044f4f0. Only containers and boarding pods have configurable hulls.
    if (gameEdition() == GameEdition::TC) {
        h.boardingPod = database.global(types::SG_MAXHULL_BOARDINGPOD, 300);
        h.dock = 1500000;
        h.factory = {4000000, 1000000, 450000, 400000, 200000, 150000, 400000, 500000};
        h.defaultFactory = 200000;
        h.special = h.container;
        h.missile = 45;
        h.torpedo = 25000;
        return;
    }
    load(types::SG_MAXHULL_BOARDINGPOD, h.boardingPod);
    load(types::SG_MAXHULL_DOCK, h.dock);
    for (std::size_t i = 0; i < h.factory.size(); ++i) {
        load(types::SG_MAXHULL_FAC_SHIP + static_cast<int>(i), h.factory[i]);
    }
    load(types::SG_MAXHULL_FAC_DEFAULT, h.defaultFactory);
    load(types::SG_MAXHULL_DEBRIS, h.debris);
    load(types::SG_MAXHULL_WRECK, h.wreck);
    load(types::SG_MAXHULL_MISSILE, h.missile);
    // ORIGINAL_BEHAVIOR: Both AF and DMBF inherit the configurable generic missile hull when omitted.
    h.missileAF = database.global(types::SG_MAXHULL_MISSILE_AF, h.missile);
    load(types::SG_MAXHULL_MISSILE_KHAAK, h.missileKhaak);
    h.missileDMBF = database.global(types::SG_MAXHULL_MISSILE_DMBF, h.missile);
    load(types::SG_MAXHULL_MISSILE_BOMBER, h.missileBomber);
    load(types::SG_MAXHULL_MISSILE_LIGHT, h.missileLight);
    load(types::SG_MAXHULL_MISSILE_MEDIUM, h.missileMedium);
    load(types::SG_MAXHULL_MISSILE_HEAVY, h.missileHeavy);
    load(types::SG_MAXHULL_MISSILE_SWARMPCT, h.swarmPercent);
    load(types::SG_MAXHULL_TORPEDO, h.torpedo);
    load(types::SG_MAXHULL_ASTEROID, h.asteroid);
    load(types::SG_MAXHULL_WARPGATE, h.warpGate);
    load(types::SG_MAXHULL_CELESTIAL, h.celestial);
    load(types::SG_MAXHULL_SPECIAL, h.special);
}

// Linux 0x080f8270 | Windows 0x00449690
bool isBigShip(const SectorObject& object, const types::ObjectDatabase& database) {
    if (object.type != MainType::Ship) {
        return false;
    }
    auto shipClass =
        static_cast<types::ShipClass>(record(database, object.type, object.subtype).common.groupSubType);
    return types::shipClassBit(shipClass) & (types::DockPortFlag::BigShip | types::DockPortFlag::M0);
}

// Linux 0x080f82b0 | Windows 0x004496e0
bool isCapitalShip(const SectorObject& object, const types::ObjectDatabase& database) {
    if (object.type != MainType::Ship) {
        return false;
    }
    auto shipClass =
        static_cast<types::ShipClass>(record(database, object.type, object.subtype).common.groupSubType);
    return types::shipClassBit(shipClass) & (types::DockPortFlag::HugeShip | types::DockPortFlag::M0);
}

// Linux 0x0810cf20 | Windows 0x004581c0
int SectorCombat::typeMaxHull(MainType kind, int subtype) const {
    const auto& h = hullSettings;
    switch (kind) {
    case MainType::Bullet:
        return 1;
    case MainType::Sun:
    case MainType::Planet:
        return h.celestial;
    case MainType::Dock:
        return h.dock;

    case MainType::Factory: {
        auto& data = record(database, kind, subtype);
        auto group = static_cast<unsigned>(data.common.groupSubType);
        int base = group < h.factory.size() ? h.factory[group] : h.defaultFactory;
        return std::max(1, fixedMul(base, std::get<types::Factory>(data.data).scaleFactor));
    }

    case MainType::Ship:
        return std::max(1, definition<types::Ship>(database, kind, subtype).maxHull);

    case MainType::Missile: {
        // TC uses fixed subtypes. AP 0x0044e910 and FL use the missile class and swarm flag.
        if (gameEdition() == GameEdition::TC) {
            if (subtype == SS_MISSILE_TORP || subtype == SS_MISSILE_RGW) {
                return h.torpedo;
            }
            return subtype == SS_MISSILE_BOARDINGPOD ? h.boardingPod : h.missile;
        }
        auto& data = record(database, kind, subtype);
        int value;
        using enum types::MissileClass;
        switch (static_cast<types::MissileClass>(data.common.groupSubType)) {
        case Light:
        case TerranLight:
            value = h.missileLight;
            break;
        case Medium:
        case TerranMedium:
            value = h.missileMedium;
            break;
        case Heavy:
        case TerranHeavy:
            value = h.missileHeavy;
            break;
        case Khaak:
            value = h.missileKhaak;
            break;
        case Bomber:
        case TerranBomber:
            value = h.missileBomber;
            break;
        case CapitalTorpedo:
        case TerranCapitalTorpedo:
            value = h.torpedo;
            break;
        case CapitalAntiFighter:
        case TerranCapitalAntiFighter:
            value = h.missileAF;
            break;
        case BoardingPod:
            value = h.boardingPod;
            break;
        case DMBF:
        case Countermeasure:
            value = h.missileDMBF;
            break;
        default:
            value = h.missile;
            break;
        }
        if (std::get<types::Missile>(data.data).guidance & Missile::Swarm) {
            value = mulDiv(value, h.swarmPercent, 100);
        }
        return std::max(1, value);
    }

    case MainType::Laser:
    case MainType::Shield:
    case MainType::Energy:
    case MainType::Natural:
    case MainType::Bio:
    case MainType::Food:
    case MainType::Minerals:
    case MainType::Tech:
        return h.container;
    case MainType::Asteroid:
        return h.asteroid;
    case MainType::WarpGate:
        return h.warpGate;
    case MainType::Special:
        return h.special;
    case MainType::Debris:
        return engine3d::wrappingProduct(h.debris,
                                         definition<types::Debris>(database, kind, subtype).density);
    case MainType::DockWreck:
    case MainType::FactoryWreck:
    case MainType::ShipWreck:
        return h.wreck;
    default:
        return 0;
    }
}

namespace {
int shieldValue(const types::ObjectDatabase& database, const SectorObject& object, bool capacity) {
    switch (object.type) {
    case MainType::Bullet:
        return definition<types::Bullet>(database, object.type, object.subtype).sectorShieldDamage;
    case MainType::Missile:
        return definition<types::Missile>(database, object.type, object.subtype).maxDamage;
    case MainType::Shield: {
        int maximum = definition<types::Shield>(database, object.type, object.subtype).energyMax;
        return capacity ? maximum : mulDiv(object.shieldCharge, maximum, kFullCharge);
    }
    case MainType::Planet:
    case MainType::Sun:
        return 10000000;
    case MainType::Asteroid:
    case MainType::Debris:
    case MainType::DockWreck:
    case MainType::FactoryWreck:
    case MainType::ShipWreck:
        return 0;
    case MainType::Special:
        return specialHull(object.subtype) ? 0 : 100;
    default:
        break;
    }
    if (canContainObjects(object)) {
        int sum = 0;
        for (auto* child : children(object, MainType::Shield)) {
            int maximum = definition<types::Shield>(database, MainType::Shield, child->subtype).energyMax;
            sum = add(sum, capacity ? maximum : mulDiv(child->shieldCharge, maximum, kFullCharge));
        }
        return sum;
    }
    if (capacity && (object.type == MainType::Laser ||
                     (object.type >= MainType::Energy && object.type <= MainType::Tech))) {
        int multiplier = 100;
        if (object.type == MainType::Energy) {
            multiplier = 500;
        } else if (object.type == MainType::Tech && object.subtype == 0) {
            multiplier = 5000;
        }
        return engine3d::wrappingProduct(multiplier, object.wareCount);
    }
    return 0;
}
} // namespace

// Linux 0x0810d280 | Windows 0x004585a0
int SectorCombat::shield(const SectorObject& object) const {
    return shieldValue(database, object, false);
}

// Linux 0x0810d410 | Windows 0x004586f0
int SectorCombat::maxShield(const SectorObject& object) const {
    return shieldValue(database, object, true);
}

// Linux 0x0810d620 | Windows 0x004588b0
int SectorCombat::laser(const SectorObject& object) const {
    if (object.type == MainType::Bullet || object.type == MainType::Missile) {
        return shield(object);
    }
    return object.type == MainType::Ship ? object.laserEnergyTimes1000 / 1000 : 0;
}

// Linux 0x0810d6f0 | Windows 0x00458910
int SectorCombat::maxLaser(const SectorObject& object) const {
    if (object.type == MainType::Bullet || object.type == MainType::Missile) {
        return shield(object);
    }
    return object.type == MainType::Ship
               ? definition<types::Ship>(database, object.type, object.subtype).laserPowerMax
               : 0;
}

// O_GetEquippedLaserBulletRange / O_GetBulletRange. Linux 0x08133f70 / 0x08133fb0 (shared with 0x080ff6d0 / 0x080ff6f0)
// Windows 0x0043d6d0 (laser type) / 0x0044dcd0 (bullet)
int SectorCombat::projectileRange(const SectorObject& object) const {
    int bullet = object.subtype;
    if (object.type == MainType::Laser) {
        bullet = definition<types::Laser>(database, object.type, object.subtype).bulletSubType;
    } else if (object.type != MainType::Bullet) {
        return 0;
    }
    auto& b = definition<types::Bullet>(database, MainType::Bullet, bullet);
    return mulDiv(b.speed, b.lifetime, 1000);
}

// Linux 0x08106fc0 / 0x08133ff0 | Windows inlined in S_CollisionObjects 0x00467f10
void SectorCombat::slowShip(SectorObject& ship, const SectorObject& bullet, int gameTime) const {
    if (ship.type != MainType::Ship) {
        return;
    }
    const auto& b = definition<types::Bullet>(database, MainType::Bullet, bullet.subtype);
    ship.slowdownUntil = add(gameTime, b.slowdownDuration);
    ship.slowdownFactor = fixedDiv(b.slowdownPercent, 100);
}

// Linux 0x08106fe0 / 0x08134060 | Windows inlined in S_CollisionObjects 0x00467f10
void SectorCombat::drainLaserEnergy(SectorObject& ship, const SectorObject& bullet) const {
    if (ship.type != MainType::Ship) {
        return;
    }
    const auto& b = definition<types::Bullet>(database, MainType::Bullet, bullet.subtype);
    ship.laserEnergyTimes1000 =
        std::max(0, sub(ship.laserEnergyTimes1000, engine3d::wrappingProduct(1000, b.weaponEnergyDrain)));
}

// Linux 0x08107000 / 0x08134c90 | Windows 0x004533c0
void SectorCombat::startOngoingDamage(SectorObject& object, const SectorObject& bullet) const {
    if (object.type != MainType::Ship) {
        return;
    }
    const auto& b = definition<types::Bullet>(database, MainType::Bullet, bullet.subtype);
    // ORIGINAL_BEHAVIOR: A weaker hit retains the larger pending amount but replaces its damage rate.
    object.ongoingDamageRemaining = std::max(object.ongoingDamageRemaining, b.damageOverTimeEnergy);
    object.ongoingDamagePerSecond = mulDiv(b.damageOverTimeEnergy, 1000, b.damageOverTimeDuration);
}

// Linux 0x08106bf0 | Windows 0x00453070
void SectorCombat::applyDamage(SectorObject& object, const SectorObject& attacker, int shieldDamage,
                               int hullDamage) const {
    int remaining = shieldDamage;
    int feedbackDamage = 0;
    bool shieldSurvived = false;
    if (canContainObjects(object)) {
        for (auto* item : children(object, MainType::Shield)) {
            if (!item->shieldCharge) {
                continue;
            }
            int maxEnergy = definition<types::Shield>(database, MainType::Shield, item->subtype).energyMax;
            if (remaining < maxEnergy) {
                int chargeLoss = mulDiv(remaining, kFullCharge, maxEnergy);
                if (item->shieldCharge > chargeLoss) {
                    feedbackDamage = add(feedbackDamage, remaining);
                    item->shieldCharge = sub(item->shieldCharge, chargeLoss);
                    remaining = 0;
                    shieldSurvived = true;
                    break;
                }
            }
            int absorbed = mulDiv(item->shieldCharge, maxEnergy, kFullCharge);
            item->shieldCharge = 0;
            remaining = sub(remaining, absorbed);
            feedbackDamage = add(feedbackDamage, absorbed);
        }
    }

    int bulletFlags = attacker.type == MainType::Bullet
                          ? definition<types::Bullet>(database, MainType::Bullet, attacker.subtype).flags
                          : 0;
    bool bypass = (bulletFlags & Bullet::IgnoreShields) != 0;
    if (hullDamage != 0 && (bypass || !shieldSurvived)) {
        auto randomized = [&](int damage) { return mulDiv(damage, 96 + effects.randomInteger(5), 100); };
        int nextHit = hullDamage;
        if (bulletFlags & (Bullet::IgnoreShields | Bullet::Repair)) {
            nextHit = randomized(hullDamage);
            if (bulletFlags & Bullet::Repair) {
                nextHit = sub(0, nextHit);
            }
            applyHullDamage(object, nextHit);
            // ORIGINAL_BUG: A positive shield-bypassing hit applies hull damage twice with
            // independent random draws. Only the second application contributes to feedback.
        } else if (hullDamage < 0) {
            nextHit = remaining;
        } else if (feedbackDamage > 0 && shieldDamage > 0) {
            nextHit = mulDiv(remaining, hullDamage, shieldDamage);
        }
        if (nextHit > 0) {
            nextHit = randomized(nextHit);
            applyHullDamage(object, nextHit);
            feedbackDamage = add(feedbackDamage, nextHit);
        }
    }

    if (object.flags & SectorObject::PlayerObject) {
        const int amount = std::min(feedbackDamage, 50000);
        const int intensity = mulDiv(100, amount, std::max(1, object.mass));
        effects.cockpitDamageFeedback(object, std::clamp(intensity, 5, 100));
    }
    if (!object.instance || (object.instance->flags & engine3d::InstanceFlag::Invisible) ||
        (object.flags & SectorObject::BulletObject)) {
        return;
    }
    if (attacker.type != MainType::Bullet || !(object.flags & SectorObject::PlayerObject) ||
        isBigShip(object, database) || !effects.mainMonitorUsesInternalView(object)) {
        effects.collisionImpact(object, attacker);
    }
    if (shouldPlaySectorEffects(object, player)) {
        effects.impactSound(object, attacker);
    }
}

// Linux 0x0810e240 | Windows 0x00459120
void SectorCombat::updateEnergyAndDamage(SectorObject& object, int gameTime, int frameDeltaMs) const {
    int supply = 100000000;
    if (object.type == MainType::Ship) {
        const auto& ship = definition<types::Ship>(database, object.type, object.subtype);
        supply = engine3d::wrappingProduct(1000, mulDiv(ship.shieldPowerGeneration, frameDeltaMs, 1000));
        auto maximum = engine3d::wrappingProduct(1000, ship.laserPowerMax);
        auto recharge = mulDiv(fixedMul(ship.laserPowerReload, maximum), frameDeltaMs, 1000);
        object.laserEnergyTimes1000 = std::min(maximum, add(object.laserEnergyTimes1000, recharge));
    } else if (object.type == MainType::Factory) {
        int power = definition<types::Factory>(database, object.type, object.subtype).shieldPowerGeneration;
        supply = engine3d::wrappingProduct(1000, mulDiv(power, frameDeltaMs, 1000));
    } else if (object.type == MainType::Dock) {
        int power = definition<types::Dock>(database, object.type, object.subtype).shieldPowerGeneration;
        supply = engine3d::wrappingProduct(1000, mulDiv(power, frameDeltaMs, 1000));
    }
    for (auto* unit : children(object, MainType::Shield)) {
        auto& shield = definition<types::Shield>(database, MainType::Shield, unit->subtype);
        if (unit->shieldRechargeAfter) {
            if (sub(gameTime, unit->shieldRechargeAfter) < 0) {
                continue;
            }
            unit->shieldRechargeAfter = 0;
        }
        auto charge = unit->shieldCharge / 1000;
        if (charge >= 65536) {
            continue;
        }
        int needed = mulDiv(65536 - charge, shield.energyMax, shield.efficiency);
        int draw = std::min(supply,
                            mulDiv(engine3d::wrappingProduct(1000, frameDeltaMs), shield.maxPowerUsed, 1000));
        if (draw && mulDiv(needed, 1000, draw) == 0) {
            unit->shieldCharge = kFullCharge;
            supply = sub(supply, engine3d::wrappingProduct(1000, needed));
        } else {
            auto chargeGain = mulDiv(fixedMul(draw, shield.efficiency), kFullCharge,
                                     engine3d::wrappingProduct(1000, shield.energyMax));
            unit->shieldCharge = std::min(kFullCharge, add(unit->shieldCharge, chargeGain));
            supply = sub(supply, draw);
        }
    }
    if (object.type == MainType::Ship && object.ongoingDamageRemaining != 0) {
        // ORIGINAL_BUG: A frame consumes the full time slice even when less damage remains.
        // Landing exactly on zero leaves the old rate in the ship until another shot sets it.
        int hit = mulDiv(object.ongoingDamagePerSecond, frameDeltaMs, 1000);
        applyDamage(object, object, hit, 0);
        object.ongoingDamageRemaining = sub(object.ongoingDamageRemaining, hit);
        if (object.ongoingDamageRemaining < 0) {
            object.ongoingDamageRemaining = object.ongoingDamagePerSecond = 0;
        }
    }
}

} // namespace x3::sector

#pragma once

#include "sector/object.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace x3::sector {

struct HullSettings {
    int container{100};
    int boardingPod{15000};
    int dock{15000000};
    std::array<int, 8> factory{{40000000, 10000000, 4500000, 4000000, 2000000, 1500000, 4000000, 5000000}};
    int defaultFactory{2000000};
    int debris{100};
    int wreck{500000};
    int missile{5};
    int missileAF{5};
    int missileKhaak{200};
    int missileDMBF{5};
    int missileBomber{2700};
    int missileLight{50};
    int missileMedium{90};
    int missileHeavy{2000};
    int torpedo{4000};
    int swarmPercent{8};
    int asteroid{500000};
    int warpGate{500000};
    int celestial{10000000};
    int special{100};
};

struct CombatEffects {
    virtual int randomInteger(int exclusiveLimit) = 0;
    virtual void cockpitDamageFeedback(SectorObject&, int level) = 0;
    virtual bool mainMonitorUsesInternalView(const SectorObject&) = 0;
    virtual void collisionImpact(SectorObject&, const SectorObject& attacker) = 0;
    virtual void impactSound(SectorObject&, const SectorObject& attacker) = 0;
    virtual ~CombatEffects() = default;
};

bool skipsDockingApproach(const SectorObject&, const types::ObjectDatabase&);
bool canContainObjects(const SectorObject&);
bool isBigShip(const SectorObject&, const types::ObjectDatabase&);
bool isCapitalShip(const SectorObject&, const types::ObjectDatabase&);
void setGroupRelation(SectorObject&, int group, int relation);
int groupRelation(const SectorObject&, const SectorObject* other);
int relation(const SectorObject&, const SectorObject* other);
bool isEnemy(const SectorObject&, const SectorObject* other);
int wareAmount(const SectorObject&);
void setWareAmount(SectorObject&, int count);
bool shouldPlaySectorEffects(const SectorObject&, const SectorObject* player);
double combatDistanceSquared(engine3d::Vec3 delta);

// The renderer, cockpit controller and platform RNG are supplied by the calling engine.
class SectorCombat {
public:
    SectorCombat(const types::ObjectDatabase&, CombatEffects&);
    const types::ObjectDatabase& database;
    CombatEffects& effects;
    const SectorObject* player{};
    HullSettings hullSettings;

    void loadGlobalParameters();
    int typeMaxHull(MainType type, int subtype) const;
    int maxHull(const SectorObject&) const;
    int setHull(SectorObject&, int value) const;
    void applyHullDamage(SectorObject&, int damage) const;
    int shield(const SectorObject&) const;
    int maxShield(const SectorObject&) const;
    int setShield(SectorObject&, int value) const;
    void dischargeShields(SectorObject&) const;
    int laser(const SectorObject&) const;
    int maxLaser(const SectorObject&) const;
    int setLaser(SectorObject&, int value) const;
    int strength(const SectorObject&) const;
    bool passesShipStrengthCheck(const SectorObject&, const SectorObject& other) const;
    int projectileRange(const SectorObject&) const;
    std::pair<int, int> equippedLaserRangeLimits(const SectorObject&) const;
    void slowShip(SectorObject&, const SectorObject& bullet, int gameTime) const;
    void drainLaserEnergy(SectorObject&, const SectorObject& bullet) const;
    void startOngoingDamage(SectorObject&, const SectorObject& bullet) const;
    void applyDamage(SectorObject&, const SectorObject& attacker, int shieldDamage, int hullDamage) const;
    void updateEnergyAndDamage(SectorObject&, int gameTime, int frameDelta) const;
    SectorObject* nearestEnemy(const SectorObject&, int radius) const;
    SectorObject* nearestEnemyFrom(const SectorObject&, const SectorObject& origin, int radius) const;
    SectorObject* nearestEnemyByStrength(const SectorObject&, int lower, int upper, int radius) const;
};

} // namespace x3::sector

#pragma once

namespace x3fl::sector {

// Zero-based subtype indices in the shipped types tables, keyed by their asset IDs.
enum ShipSubtype : int {
    SS_SH_ASTRON = 267,
    SS_SH_SAT = 270,
    SS_SH_MINE_1 = 271,
    SS_SH_ORBITALLASER = 273,
    SS_SH_SPACEFLY = 275,
    SS_SH_SAT2 = 278,
    SS_SH_BEACON = 280,
    SS_SH_TR_MINE = 319,
    SS_SH_MINE_2 = 320,
    SS_SH_MINE_3 = 321,
    SS_SH_JUMP_BEACON = 359,
    SS_SH_TR_ORBITALLASER = 369,
    SS_SH_RELAY_BEACON = 404, // FL
};

constexpr bool isMineShipSubtype(int subtype) {
    return subtype == SS_SH_MINE_1 || (subtype >= SS_SH_TR_MINE && subtype <= SS_SH_MINE_3);
}

enum LaserSubtype : int {
    SS_LASER_TUG = 29,
};

enum BulletSubtype : int {
    SS_BULLET_MINING = 28,
    SS_BULLET_TUG = 29,
};

enum MissileSubtype : int {
    SS_MISSILE_TORP = 16,
    SS_MISSILE_RGW = 18,
    SS_MISSILE_BOARDINGPOD = 35,
};

enum GateSubtype : int {
    SS_WG_XENON = 4,
    SS_WG_T_NORTH = 5,
    SS_WG_T_EAST = 8,
    SS_WG_HUB_INACTIVE_NORTH = 15,
    SS_WG_HUB_INACTIVE_DOWN = 20,
    SS_WG_HYPERSPEED = 25, // FL
};

enum AsteroidSubtype : int {
    SS_ASTEROID_10 = 9, // asteroid_J_ClassCollect
};

enum SpecialSubtype : int {
    SS_SPECIAL_AS_ORE = 3,
    SS_SPECIAL_AS_SIL = 4,
    SS_SPECIAL_AS_NIV = 28,
    SS_SPECIAL_DESTST01 = 38,
    SS_SPECIAL_DESTST05 = 42,
    SS_SPECIAL_CONNECT1 = 45,
    SS_SPECIAL_CONNECT3 = 47,
    SS_SPECIAL_SIGN_OLD = 69,
    SS_SPECIAL_SIGN1 = 76,
    SS_SPECIAL_SIGN4 = 79,
    SS_SPECIAL_HUB_TOP = 89,
    SS_SPECIAL_HUB_BOTTOM = 90,
    SS_SPECIAL_HUB_EXT = 92,
    SS_SPECIAL_TORUS = 103,
    SS_SPECIAL_GONERSIGN = 104,
    SS_SPECIAL_HW_CONSTRUCTION_V1 = 124,
    SS_SPECIAL_HW_CONSTRUCTION_V2 = 125,
};

enum NaturalWareSubtype : int {
    SS_WARE_DEBRIS = 0,
};

} // namespace x3fl::sector

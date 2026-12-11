#pragma once

#include <cstdint>

namespace x3fl::types {

// Story class IDs from the shipped Object Classes text page (2006).
enum class ScriptObjectClass : std::int32_t {
    OrbitalLaser = 2011,
    Drone = 2061,
    Astronaut = 2064,
    SquashMine = 2066,
    Spacefly = 2070,
    AllSatellites = 2079,
};

// g_ShipClassNames. Linux 0x081baf00 | Windows 0x00577dc8
enum class ShipClass : std::int32_t {
    TL = 0,
    TS = 1,
    M0 = 2,
    M1 = 3,
    M2 = 4,
    M3 = 5,
    M4 = 6,
    M5 = 7,
    TL_P = 8,
    TS_P = 9,
    GO = 10,
    M6 = 11,
    TP = 12,
    M7 = 13,
    TM = 14,
    M8 = 15,
};

constexpr std::uint32_t shipClassBit(ShipClass value) {
    const auto index = static_cast<std::uint32_t>(value);
    return index < 16 ? 1u << index : 0;
}

// g_MissileClassNames. Linux 0x081bb180 | Windows 0x00577d38
enum class MissileClass : std::int32_t {
    Light = 0,
    Medium = 1,
    Heavy = 2,
    TerranLight = 3,
    TerranMedium = 4,
    TerranHeavy = 5,
    Khaak = 6,
    Bomber = 7,
    CapitalTorpedo = 8,
    CapitalAntiFighter = 9,
    TerranBomber = 10,
    TerranCapitalTorpedo = 11,
    TerranCapitalAntiFighter = 12,
    BoardingPod = 13,
    DMBF = 14,
    Countermeasure = 15,
};

} // namespace x3fl::types

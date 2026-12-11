#pragma once

#include "object_classes.hpp"

namespace x3fl::types {

// g_AnimatedDummyFlagsNames. Linux 0x081bac20 | Windows 0x00579bc0
namespace DockPortFlag {
inline constexpr std::uint32_t TL = shipClassBit(ShipClass::TL);
inline constexpr std::uint32_t TS = shipClassBit(ShipClass::TS);
inline constexpr std::uint32_t M0 = shipClassBit(ShipClass::M0);
inline constexpr std::uint32_t M1 = shipClassBit(ShipClass::M1);
inline constexpr std::uint32_t M2 = shipClassBit(ShipClass::M2);
inline constexpr std::uint32_t M3 = shipClassBit(ShipClass::M3);
inline constexpr std::uint32_t M4 = shipClassBit(ShipClass::M4);
inline constexpr std::uint32_t M5 = shipClassBit(ShipClass::M5);
inline constexpr std::uint32_t TL_P = shipClassBit(ShipClass::TL_P);
inline constexpr std::uint32_t TS_P = shipClassBit(ShipClass::TS_P);
inline constexpr std::uint32_t GO = shipClassBit(ShipClass::GO);
inline constexpr std::uint32_t M6 = shipClassBit(ShipClass::M6);
inline constexpr std::uint32_t TP = shipClassBit(ShipClass::TP);
inline constexpr std::uint32_t M7 = shipClassBit(ShipClass::M7);
inline constexpr std::uint32_t TM = shipClassBit(ShipClass::TM);
inline constexpr std::uint32_t M8 = shipClassBit(ShipClass::M8);
inline constexpr std::uint32_t Fighter = M3 | M4 | M5;
inline constexpr std::uint32_t Transport = TS | TS_P | GO | TP;
inline constexpr std::uint32_t LittleShip = Fighter | Transport;
inline constexpr std::uint32_t HugeShip = TL | M1 | M2 | TL_P | M7;
inline constexpr std::uint32_t BigShip = HugeShip | M6 | TM | M8;
inline constexpr std::uint32_t Standard = LittleShip | M6 | TM | M8;
inline constexpr std::uint32_t UndockReverse = 1u << 16;
inline constexpr std::uint32_t UndockForward = 1u << 17;
inline constexpr std::uint32_t LaunchOnly = 1u << 18;
inline constexpr std::uint32_t LandOnly = 1u << 19;
inline constexpr std::uint32_t Hangar = 1u << 20;
inline constexpr std::uint32_t QuickLaunch = 1u << 21;
inline constexpr std::uint32_t UndockDown = 1u << 22;
inline constexpr std::uint32_t Below30 = 1u << 23;
inline constexpr std::uint32_t Below60 = 1u << 24;
inline constexpr std::uint32_t UndockBack = 1u << 25;
inline constexpr std::uint32_t ForwardPush = 1u << 26;
} // namespace DockPortFlag

} // namespace x3fl::types

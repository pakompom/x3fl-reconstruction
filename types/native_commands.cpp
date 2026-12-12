#include "native_commands.hpp"

#include "dock_flags.hpp"
#include "ego_writer.hpp"
#include "game/profile.hpp"
#include "story/runtime.hpp"
#include "type_queries.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <initializer_list>
#include <utility>

namespace x3fl::types {
namespace {

// SA_SaveBackgroundTypes. Linux 0x080f0830 | Windows 0x00443060
void saveBackgroundTypes(GameData& game, const Report& report) {
    const auto name = gamePath("types/TBackgrounds.txt");
    std::ofstream file(game.assets.resolvePath(name), std::ios::binary);
    if (!file) {
        if (report) {
            report("SA_SaveBackgroundTypes(): Can't save file " + name);
        }
        return;
    }
    EgoWriter out(file, false, true);
    auto model = [&](const Body& b) { return game.models.bodyFilename(b.id.value_or(0), false); };
    const auto& rows = game.objects.tables[unsigned(MainType::Background)];
    // ORIGINAL_BEHAVIOR: The background editor always writes version 25, including its abbreviated price tail.
    out.integer(25);
    out.integer(rows.size());
    out.text("\r\n");
    for (const auto& row : rows) {
        const auto& h = row.common;
        const auto& b = std::get<Background>(row.data);
        out.string(model(h.body));
        out.string(model(h.componentBody));
        for (auto step : h.rotationStep) {
            out.fixed(step);
        }
        out.integer(h.groupSubType);
        out.integer(h.textId);
        out.string(b.family);
        out.integer(b.stars.size());
        out.integer(b.nebulae.size());
        out.integer(b.outerNebulae.size());
        for (auto rate : b.dustRates) {
            out.integer(rate);
        }
        out.integer(b.dustCount);
        for (auto channel : b.ambient) {
            out.integer(channel);
        }
        out.integer(b.hue);
        out.integer(b.fogNear);
        out.integer(b.fogFar);
        out.integer(b.stardustDensity);
        for (auto channel : b.stardustColor) {
            out.integer(channel);
        }
        out.integer(h.volume);
        out.integer(h.relativeValue);
        out.integer(h.primaryPriceVariation);
        out.integer(h.secondaryPriceVariation);
        out.integer(h.transportClass);
        out.integer(h.playerRelativeValue);
        out.integer(h.minNotoriety);
        out.string(h.subtypeName);
        out.text("\r\n");
    }
}

int packed(std::optional<TypeId> type) {
    return type ? (int(type->main) << 16) | static_cast<std::int16_t>(type->sub) : 0;
}

// Linux 0x080f44b0, 0x080f4520 | Windows 0x00445f20, 0x00445f80
bool bodyInGroup(const auto& groups, int kind, const auto& matches) {
    auto contains = [&](const auto& group) { return std::ranges::any_of(group, matches); };
    return kind == -1 ? std::ranges::any_of(groups, contains)
                      : unsigned(kind) < groups.size() && contains(groups[kind]);
}

// Scalar property commands name a C++ member. Keep the command numbers explicit because
// other commands in the same ranges inspect nested records or compute a result.
template <class Row, story::SectorCommand First, story::SectorCommand Last> struct PropertyFields {
    using Member = Word Row::*;
    std::array<Member, Last - First + 1> fields{};

    consteval PropertyFields(std::initializer_list<std::pair<story::SectorCommand, Member>> names) {
        for (const auto& [command, member] : names) {
            fields[command - First] = member;
        }
    }

    constexpr Member operator[](story::SectorCommand command) const {
        const unsigned i = unsigned(command) - unsigned(First);
        return i < fields.size() ? fields[i] : nullptr;
    }
};

template <class T> const T* element(const std::vector<T>& values, int index) {
    return unsigned(index) < values.size() ? &values[index] : nullptr;
}

int rgb(Triple c) {
    return (std::uint32_t(c[0]) << 16) | (std::uint32_t(c[1]) << 8) | std::uint32_t(c[2]);
}

using story::nativeReturn;
}

// Object-table portion of SA_SysCall. Linux 0x08124060 | Windows 0x0046a640
std::optional<story::NativeResult> detail::dispatchTypeProperty(GameData& data, const story::Program& program,
                                                                std::uint16_t number,
                                                                std::span<const story::Value> args,
                                                                const Report& report,
                                                                const Report& validationReport) {

    using enum story::SectorCommand;
    auto cmd = static_cast<story::SectorCommand>(number);
    auto n = [&](unsigned i) { return story::nativeIntegerOrStringOffset(args, i); };
    auto string = [&](unsigned i) -> std::optional<std::string_view> {
        return i < args.size() ? story::stringValue(program, args[i]) : std::nullopt;
    };
    auto& database = data.objects;
    const int a = n(0);
    const int b = n(1);
    const int c = n(2);
    auto valid = [&](int main, int sub) {
        return database.SA_ValidateMainAndSubType(main, sub, validationReport);
    };
    if ((cmd >= SA_GetShipTypeMaxExtraSpeed && cmd <= SA_GetShipTypeMaxTKClass) ||
        (cmd >= SA_GetShipTypeNumCockpits && cmd <= SA_GetShipTypeVariation)) {
        const auto* s = record<Ship>(database, MainType::Ship, a, validationReport);
        if (!s) {
            return nativeReturn();
        }
        static constexpr PropertyFields<Ship, SA_GetShipTypeMaxExtraSpeed, SA_GetShipTypeVariation> fields{
            {SA_GetShipTypeMaxExtraSpeed, &Ship::speedTunings},
            {SA_GetShipTypeMaxExtraRotSpeed, &Ship::rudderTunings},
            {SA_GetShipTypeMaxShieldType, &Ship::maxShieldType},
            {SA_GetShipTypeMaxNumShields, &Ship::maxShields},
            {SA_GetShipTypeMaxMissileType, &Ship::maxMissileType},
            {SA_GetShipTypeMaxNumMissiles, &Ship::maxMissiles},
            {SA_GetShipTypeTradeContainerSize, &Ship::cargoCapacity},
            {SA_GetShipTypeMaxTradeContainerSize, &Ship::maxCargoCapacity},
            {SA_GetShipTypeMaxTKClass, &Ship::maxTransportClass},
            {SA_GetMaxShipTypeLasers, &Ship::maxLasers},
            {SA_GetShipTypeLaserPowerMax, &Ship::laserPowerMax},
            {SA_GetShipTypeLaserPowerReload, &Ship::laserPowerReload},
            {SA_GetShipTypeMissileMask, &Ship::missileClassMask},
            {SA_GetShipTypeClass, &Ship::objectClass},
            {SA_GetShipTypeVariation, &Ship::variation},
        };
        if (auto member = fields[cmd]) {
            return nativeReturn(s->*member);
        }
        const auto* t = element(s->turrets, b);
        const auto* cockpit = element(s->cockpits, b);
        switch (cmd) {
        case SA_GetShipTypeCockpitBody:
            return nativeReturn(s->cockpitScene.id.value_or(0));

        case SA_GetShipTypeNumCockpits:
            return nativeReturn(int(s->cockpits.size()));

        case SA_GetShipTypeNumTurrets:
            return nativeReturn(int(s->turrets.size()));

        case SA_GetShipTypeNumLasersInTurret:
            return nativeReturn(t ? t->laserCount : 0);

        case SA_GetShipTypeNumGunsInTurret:
            return nativeReturn(t ? int(t->guns.size()) : 0);

        case SA_GetShipTypeTurretIDFromCockpitID:
            return nativeReturn(cockpit ? cockpit->turretIndex : -1);

        case SA_GetShipTypeTurretIDFromLaserPos:
            for (std::size_t i = 0; i < s->turrets.size(); ++i) {
                auto& turret = s->turrets[i];
                if (b >= turret.firstLaserPosition &&
                    b < engine3d::add(turret.firstLaserPosition, turret.laserCount)) {
                    return nativeReturn(int(i));
                }
            }
            return nativeReturn(-1);

        case SA_GetShipTypeLaserPosFromTurretID:
            return nativeReturn(t ? t->firstLaserPosition : 0);

        case SA_GetShipTypeTurretLaserMask:
            return nativeReturn(t ? t->laserClassMask : 0);

        case SA_CanShipTypeTurretInstallLaserType:
            return nativeReturn(int(valid(int(MainType::Laser), c) && canInstallLaser(database, a, b, c)));

        case SA_CanShipTypeInstallMissileType:
            return nativeReturn(int(valid(int(MainType::Missile), b) && canInstallMissile(database, a, b)));

        case SA_GetShipTypeCockpitTextID:
            return nativeReturn(cockpit ? cockpit->textId : 0);

        case SA_GetShipTypeTurretTextID:
            return nativeReturn(t ? t->textId : 0);

        default:
            break;
        }
    }
    const TypeId type{MainType(a), b};
    const bool takesTypePair = cmd == SA_GetTypeWreckType ||
                               (cmd >= SA_GetTypeGSubType && cmd <= SA_GetTypeVideoID) ||
                               (cmd >= SA_GetTypeShieldPowerGeneration && cmd <= SA_GetTypeDockPortFlags) ||
                               (cmd >= SA_GetTypeSkin && cmd <= SA_GetTypeMinNotoriety) ||
                               (cmd >= SA_GetTypeDefaultRace && cmd <= SA_GetTypeDebrisMapCutID);
    const auto* common = takesTypePair && valid(a, b) ? &database.tables[a][b] : nullptr;
    static constexpr PropertyFields<TypeHeader, SA_GetTypeGSubType, SA_GetTypeMinNotoriety> fields{
        {SA_GetTypeGSubType, &TypeHeader::groupSubType},
        {SA_GetTypeTextID, &TypeHeader::textId},
        {SA_GetTypeVideoID, &TypeHeader::videoId},
        {SA_GetTypeSkin, &TypeHeader::skin},
        {SA_GetTypeVolume, &TypeHeader::volume},
        {SA_GetTypeRelValue, &TypeHeader::relativeValue},
        {SA_GetTypePriMaxP, &TypeHeader::primaryPriceVariation},
        {SA_GetTypeSecMaxP, &TypeHeader::secondaryPriceVariation},
        {SA_GetTypeTK, &TypeHeader::transportClass},
        {SA_GetTypePlayerRelValue, &TypeHeader::playerRelativeValue},
        {SA_GetTypeMinNotoriety, &TypeHeader::minNotoriety},
    };
    if (auto member = fields[cmd]) {
        // ORIGINAL_BEHAVIOR: A missing trade volume or price yields one.
        if (!common) {
            return nativeReturn((cmd >= SA_GetTypeVolume && cmd <= SA_GetTypeSecMaxP) ||
                                cmd == SA_GetTypePlayerRelValue);
        }
        return nativeReturn(common->common.*member);
    }
    switch (cmd) {
    case SA_SaveBackgroundTypes:
        saveBackgroundTypes(data, report);
        return nativeReturn();

    case SA_GetGlobalParameter:
        return nativeReturn(database.global(a, b));

    case SA_GetGlobalParameterNames: {
        auto names = story::makeTable();
        for (auto entry : globalNames()) {
            names->add(program, std::string(entry.name), entry.value);
        }
        return nativeReturn(names);
    }

    case SA_ReloadGlobalParameters: {
        auto bytes = data.assets.readPreferred(gamePath("types/Globals"), "pck txt", data.language());
        if (!bytes) {
            return nativeReturn(0);
        }
        EgoReader file(terminateUnpackedText(*bytes));
        database.readGlobals(file, report);
        return nativeReturn(1);
    }

    case SA_GetTypeCodeByName:
        return nativeReturn(string(0) ? database.typeCode(*string(0), report) : 0);

    case SA_GetSubTypeByName:
        return nativeReturn(!database.SA_ValidateMainType(a, validationReport) ? 0
                            : string(1) ? database.subtype(MainType(a), *string(1), report)
                                        : -1);

    case SA_GetGTypeCodeByName:
        return nativeReturn(string(0) ? database.groupTypeCode(*string(0), report) : 0);

    case SA_GetTypeWreckType:
        return nativeReturn(common ? packed(wreckFor(database, type)) : 0);

    case SA_ObjectTypeFromBody:
        return nativeReturn(packed(typeFromBody(database, a)));

    case SA_ObjectTypeFromCut:
        return nativeReturn(packed(typeFromScene(database, a)));

    case SA_IsSpecialBody:
        return nativeReturn(
            int(bodyInGroup(database.specialBodies, b, [a](const auto& v) { return v.id == a; })));

    case SA_IsDummyBody:
        return nativeReturn(
            int(bodyInGroup(database.dummies, b, [a](const auto& v) { return v.body.id == a; })));

    case SA_GetTypeSubTypeName:
        return common && !common->common.subtypeName.empty() ? nativeReturn(common->common.subtypeName)
                                                             : nativeReturn();

    case SA_GetTypeStepX:
    case SA_GetTypeStepY:
    case SA_GetTypeStepZ:
        return nativeReturn(common ? common->common.rotationStep[cmd - SA_GetTypeStepX] : 0);

    case SA_GetTypeBody:
        return nativeReturn(common ? common->common.body.id.value_or(0) : 0);

    case SA_GetTypeCompBody:
        return nativeReturn(common ? common->common.componentBody.id.value_or(0) : 0);

    case SA_GetTypeCut:
        return nativeReturn(common ? sceneId(database, type) : 0);

    case SA_GetTypeDefaultRace:
        return nativeReturn(common ? defaultRace(database, type) : 0);

    case SA_GetTypeDensity:
        return nativeReturn(common ? density(database, type) : 0);

    case SA_GetTypeDebrisMapCutID:
        return nativeReturn(common ? debrisMap(database, type) : 0);

    case SA_MatchType:
    case SA_MatchTypeAndRace:
        // The wildcard (-1) and SMTYPE_MINE (0) search the same single table in FL.
        if ((a != 0 && a != -1) || !valid(b, c) || !valid(n(3), n(4))) {
            return nativeReturn();
        }
        return nativeReturn(
            packed(matchMine(database, {MainType(b), c}, {MainType(n(3)), n(4)},
                             cmd == SA_MatchTypeAndRace ? std::optional(n(5)) : std::nullopt)));

    case SA_GetTypeShieldPowerGeneration: {
        if (!common) {
            return nativeReturn();
        }
        return nativeReturn(std::visit(
            [](const auto& row) -> Word {
                if constexpr (requires { row.shieldPowerGeneration; }) {
                    return row.shieldPowerGeneration;
                }
                return 0;
            },
            common->data));
    }

    case SA_GetTypeDockBaySize: {
        auto p = common ? std::get_if<Ship>(&common->data) : nullptr;
        return nativeReturn(p ? p->dockBaySize : 0);
    }

    case SA_GetTypeNumDockPorts:
    case SA_GetTypeIsDockingPossibleOf:
    case SA_GetTypeCanUseDockPort:
    case SA_GetTypeDockPortAnimFlags:
    case SA_GetTypeDockPortFlags: {
        auto ports = common ? data.scenes.dockPorts(type.main, b) : nullptr;
        if (!ports) {
            return nativeReturn();
        }
        if (cmd == SA_GetTypeNumDockPorts) {
            return nativeReturn(int(ports->animatedDummies.size()));
        }
        if (cmd == SA_GetTypeDockPortFlags) {
            return nativeReturn(ports->combinedFlags);
        }
        unsigned mask = 1u << (unsigned(c) & 31);
        if (cmd == SA_GetTypeIsDockingPossibleOf) {
            return nativeReturn(int((ports->combinedFlags & mask) != 0));
        }
        auto port = element(ports->animatedDummies, cmd == SA_GetTypeDockPortAnimFlags ? c : n(3));
        if (!port || *port >= database.dummies[0].size()) {
            return nativeReturn();
        }
        auto flags = database.dummies[0][*port].flags;
        if (cmd == SA_GetTypeDockPortAnimFlags) {
            return nativeReturn(flags);
        }
        if (!(flags & mask) ||
            ((flags & DockPortFlag::LaunchOnly) && (!n(4) || (flags & DockPortFlag::LandOnly))) ||
            ((flags & DockPortFlag::LandOnly) && n(4))) {
            return nativeReturn();
        }
        return nativeReturn(flags);
    }

    default:
        break;
    }
    if ((cmd >= SA_GetLaserTypeEnergyMax && cmd <= SA_GetBulletTypeEnergyConsumption) ||
        cmd == SA_GetBulletTypeFlyFX) {
        bool laser = cmd <= SA_GetBulletTypeOfLaserType;
        const auto* l = laser ? record<Laser>(database, MainType::Laser, a, validationReport) : nullptr;
        if (laser && !l) {
            return nativeReturn(cmd == SA_GetLaserTypeReloadTime ? 1000 : 0);
        }
        if (cmd == SA_GetLaserTypeEnergyMax) {
            return nativeReturn(l->energyMax);
        }
        if (cmd == SA_GetLaserTypeReloadTime) {
            return nativeReturn(l->reloadTime);
        }
        if (cmd == SA_GetBulletTypeOfLaserType) {
            return nativeReturn(l->bulletSubType);
        }
        auto btype = laser                             ? database.find(MainType::Bullet, l->bulletSubType)
                     : valid(int(MainType::Bullet), a) ? &database.tables[unsigned(MainType::Bullet)][a]
                                                       : nullptr;
        auto p = btype ? std::get_if<Bullet>(&btype->data) : nullptr;
        if (!p) {
            return nativeReturn();
        }
        static constexpr PropertyFields<Bullet, SA_GetLaserTypeSectorShieldDamage,
                                        SA_GetBulletTypeEnergyConsumption>
            fields{
                {SA_GetLaserTypeSectorShieldDamage, &Bullet::sectorShieldDamage},
                {SA_GetBulletTypeSectorShieldDamage, &Bullet::sectorShieldDamage},
                {SA_GetLaserTypeShieldDamage, &Bullet::outOfSectorShieldDamage},
                {SA_GetBulletTypeShieldDamage, &Bullet::outOfSectorShieldDamage},
                {SA_GetLaserTypeSectorHullDamage, &Bullet::sectorHullDamage},
                {SA_GetBulletTypeSectorHullDamage, &Bullet::sectorHullDamage},
                {SA_GetLaserTypeHullDamage, &Bullet::outOfSectorHullDamage},
                {SA_GetBulletTypeHullDamage, &Bullet::outOfSectorHullDamage},
                {SA_GetLaserTypeSpeed, &Bullet::speed},
                {SA_GetBulletTypeEnergyConsumption, &Bullet::energyConsumption},
        };
        if (auto member = fields[cmd]) {
            return nativeReturn(p->*member);
        }
        switch (cmd) {
        case SA_GetLaserTypeRange:
            return nativeReturn(engine3d::mulDiv(p->speed, p->lifetime, 1000));

        case SA_GetLaserTypeAmmunition:
        case SA_GetBulletTypeAmmunition:
            return nativeReturn(p->flags & Bullet::UseAmmo ? btype->common.volume | 0x100000 : 0);

        case SA_GetLaserTypeFlyFX:
        case SA_GetBulletTypeFlyFX:
            return nativeReturn(p->flags);

        default:
            break;
        }
    }
    if (cmd >= SA_GetShieldTypeEnergyMax && cmd <= SA_GetShieldTypeMaxPowerUsed) {
        auto p = record<Shield>(database, MainType::Shield, a, validationReport);
        if (!p) {
            return nativeReturn();
        }
        return nativeReturn(cmd == SA_GetShieldTypeEnergyMax    ? p->energyMax
                            : cmd == SA_GetShieldTypeEfficiency ? p->efficiency
                                                                : p->maxPowerUsed);
    }
    if (cmd >= SA_GetMissileTypeRange && cmd <= SA_GetMissileTypeLaunchDelay) {
        auto p = record<Missile>(database, MainType::Missile, a, validationReport);
        if (!p) {
            return nativeReturn(cmd == SA_GetMissileTypeRange || cmd == SA_GetMissileTypeSpeed ? 1000 : 0);
        }
        if (cmd == SA_GetMissileTypeRange) {
            return nativeReturn(engine3d::mulDiv(p->speed, p->lifetime, 1000));
        }
        static constexpr PropertyFields<Missile, SA_GetMissileTypeSpeed, SA_GetMissileTypeLaunchDelay> fields{
            {SA_GetMissileTypeSpeed, &Missile::speed},
            {SA_GetMissileTypeMaxDamage, &Missile::maxDamage},
            {SA_GetMissileTypeGuidance, &Missile::guidance},
            {SA_GetMissileTypeLaunchDelay, &Missile::launchDelay},
        };
        return nativeReturn(p->*fields[cmd]);
    }
    if (cmd == SA_GetFactoryTypeScaleFactor) {
        auto p = record<Factory>(database, MainType::Factory, a, validationReport);
        return nativeReturn(p ? p->scaleFactor : 1);
    }
    if (cmd == SA_GetPlanetTypeColor) {
        auto p = record<Planet>(database, MainType::Planet, a, validationReport);
        return nativeReturn(p ? rgb({p->color[0] & 255, p->color[1] & 255, p->color[2] & 255}) : 0x808080);
    }
    if (cmd == SA_SetBgTypeData) {
        auto& rows = database.tables[unsigned(MainType::Background)];
        // ORIGINAL_DEVIATION: Retail allocates one new record and then indexes outside it
        // for a negative or nonconsecutive subtype. Reject those indices.
        if (a < 0 || unsigned(a) > rows.size()) {
            return nativeReturn(0);
        }
        if (unsigned(a) == rows.size()) {
            auto& row = rows.emplace_back();
            row.common.subtypeName = "SS_BG_" + std::to_string(a + 1);
            row.data = Background{};
        }
        auto& background = std::get<Background>(rows[a].data);
        if (auto family = string(1)) {
            background.family = *family;
        }
        if (args.size() > 5) {
            for (int i = 0; i < 8; ++i) {
                auto value = story::readIndex(program, args[5], i);
                background.dustRates[i] = story::nativeIntegerOrStringOffset(value);
            }
        }
        auto color = [](unsigned value) -> Triple {
            return {int((value >> 16) & 255), int((value >> 8) & 255), int(value & 255)};
        };
        background.dustCount = n(6);
        background.ambient = color(n(7));
        background.hue = n(8);
        background.fogNear = n(9);
        background.fogFar = n(10);
        background.stardustDensity = n(11);
        background.stardustColor = color(n(12));
        resolveBackgroundBodies(background, std::clamp(n(2), 0, 16), std::clamp(n(3), 0, 16),
                                std::clamp(n(4), 0, 8), [&](std::string name) {
                                    auto id = data.models.bodyId(name);
                                    return Body{std::move(name), id};
                                });
        return nativeReturn(0);
    }
    if (cmd == SA_BgTypeFromBody) {
        return nativeReturn(int(backgroundPart(database, a)));
    }
    if (cmd >= SA_GetBgTypeBodyFamilyName && cmd <= SA_GetBgTypeStarBodyID) {
        auto p = record<Background>(database, MainType::Background, a, validationReport);
        if (!p) {
            return nativeReturn(cmd == SA_GetBgTypeAmbientColor ? 0x808080 : 0);
        }
        static constexpr PropertyFields<Background, SA_GetBgTypeNumDustInstances, SA_GetBgTypeStardustDensity>
            fields{
                {SA_GetBgTypeNumDustInstances, &Background::dustCount},
                {SA_GetBgTypeHueModifier, &Background::hue},
                {SA_GetBgTypeFogNear, &Background::fogNear},
                {SA_GetBgTypeFogFar, &Background::fogFar},
                {SA_GetBgTypeStardustDensity, &Background::stardustDensity},
        };
        if (auto member = fields[cmd]) {
            return nativeReturn(p->*member);
        }
        switch (cmd) {
        case SA_GetBgTypeBodyFamilyName:
            return nativeReturn(p->family);

        case SA_GetBgTypeNumBgStarBodies:
            return nativeReturn(int(p->stars.size()));

        case SA_GetBgTypeNumBgNebulaBodies:
            return nativeReturn(int(p->nebulae.size()));

        case SA_GetBgTypeNumNebulaOuterBodies:
            return nativeReturn(int(p->outerNebulae.size()));

        case SA_GetBgTypeDustBodyRate:
            return nativeReturn(unsigned(b) < 8 ? p->dustRates[b] : 0);

        case SA_GetBgTypeAmbientColor:
            return nativeReturn(rgb(p->ambient));

        case SA_GetBgTypeStardustColor:
            return nativeReturn(rgb(p->stardustColor));

        case SA_GetBgTypeNebulaBodyID:
        case SA_GetBgTypeStarBodyID: {
            auto model = element(cmd == SA_GetBgTypeNebulaBodyID ? p->nebulae : p->stars, b);
            return nativeReturn(model ? model->id.value_or(0) : 0);
        }

        default:
            break;
        }
    }
    return {};
}
} // namespace x3fl::types

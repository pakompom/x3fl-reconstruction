#include "object_types.hpp"

#include "game/profile.hpp"
#include "system/ascii.hpp"
#include "type_queries.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <limits>
#include <stdexcept>

namespace x3::types {
// Shared path construction in SA_ReadTypesFile and SA_SetBgTypeData. Linux 0x080e9780, 0x08124060
// Windows 0x0043e710, 0x0046a640.
void resolveBackgroundBodies(Background& b, int stars, int nebulae, int outside,
                             const std::function<Body(std::string)>& resolve) {
    b.stars.clear();
    b.nebulae.clear();
    b.outerNebulae.clear();
    const auto stem = "environments\\nebulae\\" + b.family + "\\nebula_" + b.family;
    auto model = [&](std::string_view suffix, int n) {
        return resolve(stem + std::string(suffix) + (n < 10 ? "0" : "") + std::to_string(n));
    };
    for (int n = 1; n <= stars; ++n) {
        b.stars.push_back(model("_stars_", n));
    }
    for (int n = 1; n <= nebulae; ++n) {
        b.nebulae.push_back(model("_background_", n));
    }
    for (int n = 1; n <= outside; ++n) {
        b.outerNebulae.push_back(model("_outside_part", n));
    }
    for (int n = 1; n <= 8; ++n) {
        b.dust[n - 1] = model("_dust_part", n);
    }
}

namespace {
constexpr std::array<std::string_view, 32> kStems{"TBullets",
                                                  "",
                                                  "TBackgrounds",
                                                  "TSuns",
                                                  "TPlanets",
                                                  "TDocks",
                                                  "TFactories",
                                                  "TShips",
                                                  "TLaser",
                                                  "TShields",
                                                  "TMissiles",
                                                  "TWareE",
                                                  "TWareN",
                                                  "TWareB",
                                                  "TWareF",
                                                  "TWareM",
                                                  "TWareT",
                                                  "TAsteroids",
                                                  "TGates",
                                                  "",
                                                  "TSpecial",
                                                  "",
                                                  "",
                                                  "",
                                                  "",
                                                  "TCockpits",
                                                  "",
                                                  "",
                                                  "TDebris",
                                                  "TDocksWrecks",
                                                  "TFactoriesWrecks",
                                                  "TShipsWrecks"};

std::size_t index(MainType t) {
    return static_cast<std::size_t>(t);
}

bool startsNumeric(std::string_view s) {
    return !s.empty() && s.front() >= '0' && s.front() <= '9';
}

Word decimalPrefix(std::string_view s) {
    Word value{};
    auto result = std::from_chars(s.data(), s.data() + s.size(), value, 10);
    return result.ec == std::errc::result_out_of_range ? std::numeric_limits<Word>::max() : value;
}

Triple integers(EgoReader& in) {
    return {in.integer(), in.integer(), in.integer()};
}

Triple fixedTriple(EgoReader& in) {
    return {in.fixed(), in.fixed(), in.fixed()};
}

struct TableRow {
    EgoReader& in;
    SceneHost* host;
    const Report& report;
    Word version;
    Word subtype;
    MainType type;

    // FL always reads the newer columns for the layouts guarded by this check.
    bool legacyBefore(Word threshold) const {
        return version < threshold && gameEdition() != GameEdition::FL;
    }

    Word number() {
        return in.integer();
    }

    void numbers(auto&... fields) {
        ((fields = number()), ...);
    }

    Word fixed() {
        return in.fixed();
    }

    Body body(std::string name) {
        auto id = host ? std::optional{host->bodyId(name)} : std::nullopt;
        return {std::move(name), id};
    }

    Body body() {
        return body(in.string());
    }

    Cut cut() {
        auto name = in.string();
        auto id = host ? std::optional{host->cutId(name)} : std::nullopt;
        return {std::move(name), id};
    }

    Word named(Names names) {
        std::string unknown;
        const auto value = in.namedInteger(names, &unknown);
        if (!unknown.empty() && report) {
            report(std::string(tableStem(type)) + " unknown name '" + unknown + "'");
        }
        return value;
    }
};

// Linux 0x080e9780 | Windows 0x0043e710 (SA_LoadTypeDefinitions, TBullets arm)
Bullet readBullet(TableRow& row) {
    Bullet bullet;
    row.numbers(bullet.sectorShieldDamage, bullet.energyConsumption, bullet.impactSound, bullet.lifetime,
                bullet.speed, bullet.flags);
    bullet.color = integers(row.in);
    bullet.hitBox = fixedTriple(row.in);
    row.numbers(bullet.trailEffect, bullet.impactEffect, bullet.launchEffect, bullet.sectorHullDamage,
                bullet.particleEffect, bullet.ambientSound, bullet.soundVolumeMin, bullet.soundVolumeMax);
    if (row.version <= 50) {
        bullet.chargeTime = (bullet.flags & Bullet::Charged) ? 1000 : 0;
        if (bullet.flags & Bullet::ReduceSpeed) {
            bullet.slowdownPercent = 50;
            bullet.slowdownDuration = 1000;
        }
        if (bullet.flags & Bullet::DrainWeapons) {
            bullet.weaponEnergyDrain = bullet.sectorShieldDamage;
        }
        if (bullet.flags & Bullet::DamageOverTime) {
            bullet.damageOverTimeEnergy = bullet.sectorShieldDamage;
            bullet.damageOverTimeDuration = 1000;
        }
        // ORIGINAL_BEHAVIOR: Old fragmenting bullets produce eight copies of their own subtype.
        bullet.fragmentBulletSubType = (bullet.flags & Bullet::Fragmentation) ? row.subtype : -1;
        bullet.fragmentCount = (bullet.flags & Bullet::Fragmentation) ? 8 : 0;
    } else {
        row.numbers(bullet.chargeTime, bullet.slowdownPercent, bullet.slowdownDuration,
                    bullet.weaponEnergyDrain, bullet.damageOverTimeEnergy, bullet.damageOverTimeDuration,
                    bullet.fragmentBulletSubType, bullet.fragmentCount);
    }
    bullet.chargedEnergyMultiplier = row.version > 52 ? row.number() : 4;
    bullet.chargedSizeMultiplier = row.version > 52 ? row.number() : 4;
    bullet.outOfSectorShieldDamage = row.version > 54 ? row.number() : bullet.sectorShieldDamage;
    bullet.outOfSectorHullDamage = row.version > 54 ? row.number() : bullet.sectorHullDamage;
    // ORIGINAL_BUG: An invalid out-of-sector damage value is reported and retained.
    if (row.report && bullet.outOfSectorShieldDamage <= 0 && bullet.sectorShieldDamage > 0) {
        row.report("Invalid OOS shield damage");
    }
    if (row.report && bullet.outOfSectorHullDamage <= 0 && bullet.sectorHullDamage > 0) {
        row.report("Invalid OOS hull damage");
    }
    return bullet;
}

// Linux 0x080e9780 | Windows 0x0043e710 (TBackgrounds arm)
Background readBackground(TableRow& row) {
    Background background;
    background.family = row.in.string();
    auto count = [&](int n, int limit) {
        // ORIGINAL_BEHAVIOR: Zero, negative, and excessive counts all expand to the maximum.
        if (n >= 1 && n <= limit) {
            return n;
        }
        if (row.report) {
            row.report("Invalid background body count");
        }
        return limit;
    };
    const int stars = count(row.number(), 16);
    const int nebulae = count(row.number(), 16);
    const int outside = row.version > 24 ? count(row.number(), 8) : 1;
    for (auto& rate : background.dustRates) {
        rate = row.number();
    }
    background.dustCount = row.number();
    background.ambient = integers(row.in);
    row.numbers(background.hue, background.fogNear, background.fogFar);
    if (background.fogFar < background.fogNear) {
        if (row.report) {
            row.report("Invalid fog distances");
        }
        background.fogNear = 0;
        background.fogFar = 0;
    }
    background.stardustDensity = row.version > 23 ? row.number() : 50;
    background.stardustColor = row.version > 23 ? integers(row.in) : background.ambient;
    resolveBackgroundBodies(background, stars, nebulae, outside,
                            [&](std::string name) { return row.body(std::move(name)); });
    return background;
}

// Linux 0x080e9780 | Windows 0x0043e710 (shared TDocks / TFactories branches)
template <class T> T readStation(TableRow& row) {
    T s;
    s.flybySound = row.number();
    s.dockingDistance = row.fixed();
    s.rendezvousDistance = row.fixed();
    s.soundVolume = row.number();
    s.scene = row.cut();
    row.numbers(s.interior, s.race, s.explosionEffect, s.bodyExplosion, s.shieldPowerGeneration);
    if constexpr (std::is_same_v<T, Factory>) {
        s.scaleFactor = row.fixed();
    }
    // TC 0x00437f94, 0x004380ce | AP 0x00437254, 0x0043738e
    constexpr Word defaultIcon = std::is_same_v<T, Factory> ? 198 : 196;
    s.iconId = row.legacyBefore(41) ? defaultIcon : row.named(iconNames());
    if (row.host) {
        row.host->buildDockPorts(row.type, row.subtype, s.scene);
    }
    return s;
}

// Linux 0x080e9780 | Windows 0x0043e710 (TShips arm, including turret setup)
Ship readShip(TableRow& row, const ObjectDatabase& database) {
    Ship ship;
    row.numbers(ship.maxSpeed, ship.acceleration, ship.engineSound, ship.engineEffect, ship.engineColor,
                ship.engineGlow, ship.shieldPowerGeneration, ship.soundVolumeMin, ship.soundVolumeMax);
    ship.scene = row.cut();
    ship.cockpitScene = row.cut();
    ship.laserClassMask = row.number();
    ship.maxLasers = row.number();
    ship.laserPowerMax = row.version > 36 ? row.number() : 10000;
    ship.laserPowerReload = row.version > 36 ? row.fixed() : 3276;
    ship.maxShieldType = row.number();
    ship.maxShields = row.number();
    if (row.version <= 30) {
        ship.maxMissileType = row.number();
        const unsigned shift = (static_cast<unsigned>(ship.maxMissileType) + 1) & 31;
        ship.missileClassMask = std::bit_cast<Word>((1u << shift) - 1u);
    } else {
        ship.missileClassMask = row.number();
        // TC 0x004382e7 keeps the table mask. AP 0x004375b6 and FL 0x00441290
        // also enable countermeasures on ships with a missile launcher.
        if (gameEdition() != GameEdition::TC && ship.missileClassMask) {
            ship.missileClassMask |= 0x8000;
        }
        ship.maxMissileType = static_cast<Word>(database.tables[index(MainType::Missile)].size()) - 1;
    }
    row.numbers(ship.maxMissiles, ship.speedTunings, ship.rudderTunings, ship.cargoCapacity,
                ship.maxCargoCapacity);
    ship.wareList = row.version > 38 ? row.number() : 0;
    for (auto& slot : ship.cockpitTypesAndText) {
        slot = {row.number(), row.number()};
    }
    row.numbers(ship.dockBaySize, ship.maxTransportClass, ship.defaultRace, ship.maxHull,
                ship.explosionEffect, ship.bodyExplosion, ship.particleEffect);
    // TC 0x004383f2 | AP 0x004376c2
    ship.variation = row.legacyBefore(25) ? 0 : row.number();
    ship.angularAcceleration = row.legacyBefore(27) ? 100 : row.number();
    ship.objectClass = row.named(objectClasses());

    if (row.version % 2 != 1) {
        for (Word i = 0, count = row.number(); i < count && !row.in.failed(); ++i) {
            ship.cockpits.push_back({row.number(), row.number(), row.body(), row.number(), 0, 0});
        }
        for (Word i = 0, count = row.number(); i < count && !row.in.failed(); ++i) {
            Turret t;
            row.numbers(t.firstLaserPosition, t.laserCount, t.index);
            for (Word j = 0, guns = row.number(); j < guns && !row.in.failed(); ++j) {
                t.guns.push_back(
                    {row.number(), row.number(), row.body(), row.number(), row.body(), row.number()});
            }
            ship.turrets.push_back(std::move(t));
        }
    }
    if (row.host) {
        row.host->buildDockPorts(row.type, row.subtype, ship.scene);
    }
    return ship;
}

void finishShip(Ship& s, const TableRow& row, const ObjectDatabase& database, const Body& mainBody) {
    if (row.version % 2 == 1 && row.host) {
        row.host->deriveShipCockpitsAndGuns(s, mainBody);
    }
    for (std::size_t i = 0; i < s.cockpits.size(); ++i) {
        auto& c = s.cockpits[i];
        if (i > s.cockpitTypesAndText.size()) {
            break;
        }
        const auto [type, text] = i ? s.cockpitTypesAndText[i - 1] : std::pair<Word, Word>{-1, 0};
        c.cockpitType = type;
        c.textId = text;
        if (c.turretIndex < 0 || std::size_t(c.turretIndex) >= s.turrets.size()) {
            continue;
        }
        auto& t = s.turrets[c.turretIndex];
        t.textId = text;
        if (i == 0) {
            t.laserClassMask = s.laserClassMask;
        } else if (auto typeRecord = database.find(MainType::Cockpit, type)) {
            if (auto cockpit = std::get_if<Cockpit>(&typeRecord->data)) {
                t.laserClassMask = cockpit->laserClassMask;
            }
        }
    }
    // ORIGINAL_BEHAVIOR: A zero mask from TCockpits inherits the ship's laser classes too.
    for (auto& t : s.turrets) {
        if (!t.laserClassMask) {
            t.laserClassMask = s.laserClassMask;
        }
    }
}

// Linux 0x080e9780 | Windows 0x0043e710 (type-specific record fields)
TypeData readPayload(TableRow& r, const ObjectDatabase& database) {
    switch (r.type) {
    case MainType::Bullet:
        return readBullet(r);
    case MainType::Background:
        return readBackground(r);
    case MainType::Sun:
        return Sun{r.cut(), r.number()};

    case MainType::Planet: {
        Planet planet{integers(r.in), r.cut()};
        if (r.version > 22) {
            for (auto& layer : planet.atmosphere) {
                layer = {r.body(), r.number()};
            }
        }
        return planet;
    }

    case MainType::Dock:
        return readStation<Dock>(r);
    case MainType::Factory:
        return readStation<Factory>(r);
    case MainType::Ship:
        return readShip(r, database);
    case MainType::Laser:
        return Laser{r.number(), r.number(), r.number(),
                     r.number(), r.fixed(),  r.legacyBefore(43) ? 1 : r.named(iconNames())};
    case MainType::Shield:
        return Shield{r.number(), r.number(), r.number(), r.fixed()};

    case MainType::Missile: {
        Missile missile;
        r.numbers(missile.speed, missile.acceleration, missile.launchSound, missile.ambientSound);
        r.numbers(missile.collisionType, missile.maxDamage, missile.blastRadius, missile.lifetime);
        missile.trailEffect = r.number();
        if (r.legacyBefore(49)) {
            // TC 0x00438842 and AP 0x00437b12 overwrite this column with the later impact effect.
            r.number();
        }
        r.numbers(missile.glowEffect, missile.explosionSound, missile.soundVolumeMin, missile.soundVolumeMax,
                  missile.impactEffect, missile.explosionEffect, missile.particleEffect);
        missile.guidance = r.legacyBefore(29) ? 0 : r.number();
        missile.launchDelay = r.legacyBefore(31) ? 500 : r.number();
        missile.iconId = r.legacyBefore(43) ? 45 : r.named(iconNames());
        missile.scene = r.cut();
        return missile;
    }

    case MainType::Asteroid: {
        Asteroid a;
        a.scene = r.cut();
        if (r.version > 28) {
            a.explosionEffect = r.number();
            a.bodyExplosion = r.number();
            a.debrisMap = r.cut();
        }
        return a;
    }

    case MainType::WarpGate:
        return Gate{r.cut()};

    case MainType::Special: {
        Special s{r.cut()};
        if (r.version >= 29 && r.version <= 34) {
            r.number();
        }
        return s;
    }

    case MainType::Cockpit:
        return Cockpit{r.cut(), r.number()};

    case MainType::Debris: {
        Debris d{r.cut(), r.number(), r.body(), {}};
        if (r.version > 44) {
            d.debrisMap = r.cut();
        }
        return d;
    }

    case MainType::DockWreck:
    case MainType::FactoryWreck:
    case MainType::ShipWreck:
        return Wreck{r.cut(), r.number(), r.body()};
    default:
        return {};
    }
}
} // namespace

std::string_view tableStem(MainType type) {
    return index(type) < kStems.size() ? kStems[index(type)] : "";
}

// Linux 0x080e9780 | Windows 0x0043e710 (shared header, payload and price/name trailer)
void ObjectDatabase::readTable(MainType type, EgoReader& in, SceneHost* host, const Report& report,
                               std::unordered_set<Word>* componentSearch) {
    if (tableStem(type).empty()) {
        throw std::invalid_argument("No asset table for this main type");
    }
    auto& records = tables[index(type)];
    records.clear();
    const auto version = in.integer();
    const auto count = in.integer();
    for (Word subtype = 0; subtype < count && !in.failed(); ++subtype) {
        TableRow r{in, host, report, version, subtype, type};
        auto& record = records.emplace_back();
        auto& h = record.common;
        h.body = r.body();
        h.componentBody = r.body();
        h.rotationStep = fixedTriple(in);
        h.groupSubType = in.namedInteger(groupNames(type));
        h.textId = r.number();
        record.data = readPayload(r, *this);
        if (componentSearch && host && h.body.id.value_or(-1) >= 0) {
            host->scanComponentBodies(components, *componentSearch, *h.body.id,
                                      sceneId(*this, {type, subtype}));
        }
        if (auto ship = std::get_if<Ship>(&record.data)) {
            finishShip(*ship, r, *this, h.body);
        }
        r.numbers(h.volume, h.relativeValue, h.primaryPriceVariation, h.secondaryPriceVariation,
                  h.transportClass, h.playerRelativeValue);
        h.minNotoriety = version > 24 ? r.number() : -1000000;
        h.videoId = version > 32 ? r.number() : 0;
        h.skin = version > 46 ? r.number() : 0;
        h.subtypeName = in.string();
        if (in.failed() && report) {
            report(std::string(tableStem(type)) + " invalid subtype " + std::to_string(subtype));
        }
    }
    // ORIGINAL_BEHAVIOR: A field error leaves the rest of the declared subtypes addressable as zero rows.
    // ORIGINAL_DEVIATION: Only pad a damaged table within the 16-bit subtype range. A bogus count
    // could otherwise exhaust memory. Complete larger tables still load normally.
    if (!records.empty() && count <= 65536 && records.size() < unsigned(count)) {
        ObjectType blank;
        if (host) {
            blank.common.body.id = 0;
            blank.common.componentBody.id = 0;
        }
        std::visit([&]<class Row>(const Row&) { blank.data.emplace<Row>(); }, records.back().data);
        if (auto ship = std::get_if<Ship>(&blank.data)) {
            ship->flightProfile = 0;
        }
        records.resize(count, blank);
    }
}

// Linux 0x081343d0 (invalid branch) | Windows in SA_SysCall at 0x0046a640
bool ObjectDatabase::SA_ValidateMainType(int main, const Report& report) {
    if (unsigned(main) < 32) {
        return true;
    }
#ifndef _WIN32
    if (report) {
        report("ERROR: Invalid maintype parameter " + std::to_string(main));
    }
#endif
    return false;
}

// Linux 0x08123fb0 | Windows 0x0046a610
bool ObjectDatabase::SA_ValidateMainAndSubType(int main, Word subtype, const Report& report) const {
    if (!SA_ValidateMainType(main, report)) {
        return false;
    }
    if (find(static_cast<MainType>(main), subtype)) {
        return true;
    }
#ifndef _WIN32
    if (report) {
        report("ERROR: Invalid subtype parameter " + std::to_string(main) + "/" + std::to_string(subtype));
    }
#endif
    return false;
}

// Linux 0x080f0ff0 | Windows 0x004436e0
Word ObjectDatabase::typeCode(std::string_view name, const Report& report) const {
    if (startsNumeric(name)) {
        const auto code = decimalPrefix(name);
        // ORIGINAL_BEHAVIOR: Only bits 16..23 select the main type. The full numeric value is returned.
        if (find(MainType((static_cast<unsigned>(code) >> 16) & 255), code & 65535)) {
            return code;
        }
    } else if (!name.empty()) {
        for (std::size_t main = 0; main < tables.size(); ++main) {
            for (std::size_t sub = 0; sub < tables[main].size(); ++sub) {
                if (tables[main][sub].common.subtypeName == name) {
                    return Word((main << 16) | sub);
                }
            }
        }
    }
    if (report) {
        report("Invalid subtype name '" + std::string(name) + "'");
    }
    return 0;
}

// Linux 0x080f10d0 | Windows 0x004437a0
Word ObjectDatabase::subtype(MainType type, std::string_view name, const Report& report) const {
    if (index(type) < tables.size()) {
        if (startsNumeric(name)) {
            const auto value = decimalPrefix(name);
            if (find(type, value)) {
                return value;
            }
        } else if (!name.empty()) {
            const auto& records = tables[index(type)];
            for (std::size_t i = 0; i < records.size(); ++i) {
                if (records[i].common.subtypeName == name) {
                    return static_cast<Word>(i);
                }
            }
        }
    }
    if (report) {
        report("Invalid subtype '" + std::string(name) + "'");
    }
    return -1;
}

// Linux 0x080f11e0 | Windows 0x00443840
Word ObjectDatabase::groupTypeCode(std::string_view name, const Report& report) {
    for (unsigned t = unsigned(MainType::Dock); t <= unsigned(MainType::Missile); ++t) {
        for (const auto& item : groupNames(MainType(t))) {
            if (system::equalIgnoreCase(name, item.name)) {
                return Word(t << 16) | item.value;
            }
        }
    }
    if (report) {
        report("No such group subtype '" + std::string(name) + "'");
    }
    return 0;
}

// Linux 0x080f0fa0 | Windows 0x004436b0
Word ObjectDatabase::global(Word id, Word fallback) const {
    for (const auto& [key, value] : globals) {
        if (id == key) {
            return value;
        }
    }
    return fallback;
}

// Linux 0x080f1330 (includes SA_CountMatchingWareInList) | Windows 0x00443990
Word ObjectDatabase::wareCount(Word list, MainType type, std::int16_t sub) const {
    // ORIGINAL_BEHAVIOR: List zero is inaccessible even if the file supplies entries there.
    if (list <= 0 || std::size_t(list) >= wareLists.size()) {
        return 0;
    }
    const Word code = (Word(type) << 16) | Word(sub);
    return static_cast<Word>(std::ranges::count(wareLists[list], code));
}

} // namespace x3::types

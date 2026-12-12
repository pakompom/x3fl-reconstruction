#include "definitions.hpp"

#include "../engine3d/scene_flags.hpp"
#include "../game/profile.hpp"
#include "../sector/object.hpp"
#include "../vfs/asset_store.hpp"

#include <algorithm>
#include <cstdio>

namespace x3fl::effects {
namespace {
using types::NameValue;
constexpr NameValue kDefinitionFlags[] = {{"EDF_NONE", 0},
                                          {"EDF_BREAKUP", DefinitionFlag::HasBreakup},
                                          {"EDF_PROPAGATE", DefinitionFlag::HasPropagation},
                                          {"EDF_REINIT", DefinitionFlag::Reinit},
                                          {"EDF_NOROTATE", DefinitionFlag::NoRotate},
                                          {"EDF_NODRIFT", DefinitionFlag::NoDrift},
                                          {"EDF_HIDEOBJECT", DefinitionFlag::HideObject}};
constexpr NameValue kElementFlags[] = {{"EEDF_NONE", 0},
                                       {"EEDF_SPEEDDEPENDENT", ElementFlag::SpeedDependent},
                                       {"EEDF_RELATIVESIZE", ElementFlag::RelativeSize},
                                       {"EEDF_LENSFLARE", ElementFlag::Lensflare},
                                       {"EEDF_GROWANDSHRINK", ElementFlag::GrowAndShrink},
                                       {"EEDF_TIMEOUT", ElementFlag::Timeout},
                                       {"EEDF_CUT", ElementFlag::Cut},
                                       {"EEDF_CAMERARELATIVE", ElementFlag::CameraRelative},
                                       {"EEDF_LIGHT", ElementFlag::Light},
                                       {"EEDF_GROW", ElementFlag::Grow},
                                       {"EEDF_RANDOMROT", ElementFlag::RandomRotation},
                                       {"EEDF_FADEOUT", ElementFlag::FadeOut},
                                       {"EEDF_FADEOUTBODY", ElementFlag::FadeOutBody},
                                       {"EEDF_BULLETROT", ElementFlag::BulletRotation},
                                       {"EEDF_BREAKUP", ElementFlag::Breakup},
                                       {"EEDF_PROPAGATE", ElementFlag::Propagate},
                                       {"EEDF_RANDOMSIZE", ElementFlag::RandomSize},
                                       {"EEDF_PARTICLEGENERATOR", ElementFlag::ParticleGenerator},
                                       {"EEDF_DISTANT", ElementFlag::Distant},
                                       {"EEDF_DEBRIS", ElementFlag::Debris},
                                       {"EEDF_HULLDAMAGE", ElementFlag::HullDamage},
                                       {"EEDF_WAVE", ElementFlag::Wave},
                                       {"EEDF_NOZTEST", ElementFlag::NoZTest},
                                       {"EEDF_CUTACTUALSIZE", ElementFlag::CutActualSize},
                                       {"EEDF_CUTKEEPBODY", ElementFlag::CutKeepBody},
                                       {"EEDF_NOREINIT", ElementFlag::NoReinit},
                                       {"EEDF_NOSKIP", ElementFlag::NoSkip},
                                       {"EEDF_WRECK", ElementFlag::Wreck},
                                       {"EEDF_DEBRISMAP", ElementFlag::DebrisMap},
                                       {"EEDF_PUSH", ElementFlag::Push}};
constexpr NameValue kInstanceFlags[] = {{"I3DF_2D", engine3d::InstanceFlag::UseCameraRotation},
                                        {"I3DF_HASLENSFLARE", engine3d::InstanceFlag::LensflareSource}};
}

bool Definitions::load(const vfs::AssetStore& assets, engine3d::ResourceCatalog& models, int language,
                       const types::Report& report) {
    auto bytes = assets.readPreferred(gamePath("types/effects"), "pck txt", language);
    if (!bytes) {
        return read(nullptr, models, report);
    }
    types::EgoReader in(types::terminateUnpackedText(*bytes));
    return read(&in, models, report);
}

// B3D_LoadEffects. Linux 0x08152150 | Windows 0x00412dd0
bool Definitions::read(types::EgoReader* in, engine3d::ResourceCatalog& models, const types::Report& report) {
    clear();
    if (!in) {
        return false;
    }
    in->integer(); // format version
    while (!in->failed()) {
        Word id = in->integer();
        if (in->failed()) {
            break;
        }
        if (!find(id)) {
            if (report) {
                report("B3D_LoadEffects: Effect index " + std::to_string(id) + " out of range!");
            }
            break;
        }
        auto& def = entries[id];
        Word count = in->integer();
        def.flags = in->flags(kDefinitionFlags);
        def.partDelay = in->integer();
        def.partSpeedMultiplier = in->fixed();
        def.elements.clear();
        for (Word i = 0; i < count && !in->failed(); ++i) {
            auto& el = def.elements.emplace_back();
            el.flags = in->flags(kElementFlags);
            el.instanceFlags = in->flags(kInstanceFlags);
            if (el.flags & ElementFlag::Breakup) {
                def.flags |= DefinitionFlag::HasBreakup;
            }
            if (el.flags & ElementFlag::Propagate) {
                def.flags |= DefinitionFlag::HasPropagation;
                auto& p = el.propagation;
                p.effect = in->integer();
                p.minCount = in->integer();
                p.maxCount = in->integer();
                p.minDelay = in->integer();
                p.maxDelay = in->integer();
                p.length = in->integer();
                p.delay = in->integer();
                p.steps = in->fixed();
            } else {
                auto name = in->string();
                if (el.flags & ElementFlag::Light) {
                    int number;
                    el.resource = std::sscanf(name.c_str(), "%d", &number) == 1 ? number : -1;
                } else {
                    el.resource = (el.flags & ElementFlag::Cut) ? models.cutId(name) : models.bodyId(name);
                }
                el.minSize = in->fixed();
                el.maxSize = in->fixed();
                el.duration = in->integer();
                el.sizeVariation = in->fixed();
                if (el.flags & ElementFlag::RelativeSize) {
                    el.offset = {in->fixed(), in->fixed(), in->fixed()};
                } else {
                    el.offset = {in->integer(), in->integer(), in->integer()};
                }
                el.flareOrParticle = in->integer();
                el.attenuation = in->integer();
                el.halfSpeed = in->fixed();
            }
            el.timeOffset = in->integer();
        }
        if (in->failed() && report) {
            report("B3D_LoadEffects: Error loading effects file in effect " + std::to_string(id) + "!");
        }
    }
    // ORIGINAL_BUG: An opened file counts as success even after a range or syntax error.
    return true;
}

// EO_FreeEffectDefinitions, definition table portion. Linux 0x081526f0 | Windows 0x004135c0
void Definitions::clear() {
    // ORIGINAL_BEHAVIOR: The definition flags and part parameters survive a reload that omits an ID.
    for (auto& def : entries) {
        def.elements.clear();
    }
}

const Definition* Definitions::find(Word id) const {
    return id >= 0 && id < static_cast<Word>(entries.size()) ? &entries[id] : nullptr;
}

// Linux 0x08154e70 | Windows inlined in EO_CreateBreakupEffects (0x00413b60)
int Definition::elementIndex(std::uint32_t mask) const {
    if (mask) {
        for (std::size_t i = 0; i < elements.size(); ++i) {
            if ((elements[i].flags & mask) == mask) {
                return static_cast<int>(i);
            }
        }
    }
    return -1;
}

// Linux 0x08154ec0 | Windows inlined in EO_CreateObjectDeathEffects (0x00413ed0)
const ElementDefinition* Definition::element(std::uint32_t mask) const {
    int index = elementIndex(mask);
    return index >= 0 ? &elements[index] : nullptr;
}

// Linux 0x08152b40 | Windows 0x004138e0
Word explosionEffectId(const types::ObjectDatabase& database, types::TypeId type, Word flags) {
    constexpr Word kDefaultExplosionEffect = 48;
    auto* entry = database.find(type.main, type.sub);
    if (!entry) {
        return kDefaultExplosionEffect;
    }
    Word id = std::visit(
        [&](const auto& value) -> Word {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, types::Bullet>) {
                return (value.flags & types::Bullet::Flak) ? value.impactEffect : kDefaultExplosionEffect;
            } else if constexpr (std::is_same_v<T, types::Missile>) {
                // ORIGINAL_BEHAVIOR: Any set flag enables the missile's explosion effect.
                // Only the separate body explosion lookup tests LaunchedMissile.
                return flags ? value.explosionEffect : 0;
            } else if constexpr (requires { value.explosionEffect; }) {
                return value.explosionEffect;
            } else {
                return 0;
            }
        },
        entry->data);
    // ORIGINAL_BEHAVIOR: A flak bullet's zero impact-effect ID selects effect zero.
    if (type.main == types::MainType::Bullet) {
        return id;
    }
    return id ? id : kDefaultExplosionEffect;
}

// Linux 0x08152c40 | Windows 0x004139e0
Word bodyExplosionDefinition(const types::ObjectDatabase& database, types::TypeId type, Word flags) {
    const auto* entry = database.find(type.main, type.sub);
    if (!entry) {
        return 0;
    }
    return std::visit(
        [&](const auto& value) -> Word {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, types::Missile>) {
                return (flags & sector::SectorObject::LaunchedMissile) ? value.bodyExplosion : 0;
            } else if constexpr (requires { value.bodyExplosion; }) {
                return value.bodyExplosion ? value.bodyExplosion : 36;
            } else {
                return 0;
            }
        },
        entry->data);
}

// Linux 0x08152d10 | Windows 0x00413ae0
bool Definitions::typeCreatesWreck(const types::ObjectDatabase& database, types::TypeId type) const {
    const auto* def = find(explosionEffectId(database, type, 0));
    return def && def->element(ElementFlag::Wreck);
}

// Linux 0x08152d90 | Windows 0x00413b20
bool Definitions::typeCreatesDebris(const types::ObjectDatabase& database, types::TypeId type) const {
    const auto* def = find(explosionEffectId(database, type, 0));
    return def && std::any_of(def->elements.begin(), def->elements.end(), [](const auto& el) {
               return el.flags & (ElementFlag::Debris | ElementFlag::DebrisMap);
           });
}
} // namespace x3fl::effects

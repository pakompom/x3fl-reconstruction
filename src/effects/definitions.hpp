#pragma once

#include "engine3d/assets/resource_catalog.hpp"
#include "types/type_queries.hpp"

namespace x3fl::effects {
using engine3d::Vec3;
using engine3d::Word;

namespace ElementFlag {
inline constexpr std::uint32_t SpeedDependent = 1u << 0;
inline constexpr std::uint32_t RelativeSize = 1u << 1;
inline constexpr std::uint32_t Lensflare = 1u << 2;
inline constexpr std::uint32_t GrowAndShrink = 1u << 3;
inline constexpr std::uint32_t Timeout = 1u << 4;
inline constexpr std::uint32_t Cut = 1u << 5;
inline constexpr std::uint32_t CameraRelative = 1u << 6;
inline constexpr std::uint32_t Light = 1u << 7;
inline constexpr std::uint32_t Grow = 1u << 8;
inline constexpr std::uint32_t RandomRotation = 1u << 9;
inline constexpr std::uint32_t FadeOut = 1u << 10;
inline constexpr std::uint32_t FadeOutBody = 1u << 11;
inline constexpr std::uint32_t BulletRotation = 1u << 12;
inline constexpr std::uint32_t Breakup = 1u << 13;
inline constexpr std::uint32_t Propagate = 1u << 14;
inline constexpr std::uint32_t RandomSize = 1u << 15;
inline constexpr std::uint32_t ParticleGenerator = 1u << 16;
inline constexpr std::uint32_t Distant = 1u << 17;
inline constexpr std::uint32_t Debris = 1u << 18;
inline constexpr std::uint32_t HullDamage = 1u << 19;
inline constexpr std::uint32_t Wave = 1u << 20;
inline constexpr std::uint32_t NoReinit = 1u << 21;
inline constexpr std::uint32_t CutActualSize = 1u << 22;
inline constexpr std::uint32_t CutKeepBody = 1u << 23;
inline constexpr std::uint32_t NoZTest = 1u << 24;
inline constexpr std::uint32_t NoSkip = 1u << 25;
inline constexpr std::uint32_t Wreck = 1u << 26;
inline constexpr std::uint32_t DebrisMap = 1u << 27;
inline constexpr std::uint32_t Push = 1u << 28;
} // namespace ElementFlag

namespace DefinitionFlag {
inline constexpr std::uint32_t HasBreakup = 1u << 0;
inline constexpr std::uint32_t HasPropagation = 1u << 1;
inline constexpr std::uint32_t Reinit = 1u << 2;
inline constexpr std::uint32_t NoRotate = 1u << 3;
inline constexpr std::uint32_t NoDrift = 1u << 4;
inline constexpr std::uint32_t HideObject = 1u << 5;
} // namespace DefinitionFlag

struct Propagation {
    Word effect{};
    Word minCount{};
    Word maxCount{};
    Word minDelay{};
    Word maxDelay{};
    Word length{};
    Word delay{};
    Word steps{};
};

struct ElementDefinition {
    std::uint32_t flags{};
    std::uint32_t instanceFlags{};
    Word resource{-1};
    Word minSize{};
    Word maxSize{};
    Word duration{};
    Word sizeVariation{};
    Vec3 offset{};
    Word flareOrParticle{};
    Word attenuation{};
    Word halfSpeed{};
    Word timeOffset{};
    Propagation propagation;
};

struct Definition {
    std::uint32_t flags{};
    Word partDelay{};
    Word partSpeedMultiplier{};
    std::vector<ElementDefinition> elements;
    int elementIndex(std::uint32_t mask) const;
    const ElementDefinition* element(std::uint32_t mask) const;
};

class Definitions {
public:
    std::array<Definition, 1000> entries;
    bool load(const vfs::AssetStore&, engine3d::ResourceCatalog&, int language = 44,
              const types::Report& report = {});
    bool read(types::EgoReader*, engine3d::ResourceCatalog&, const types::Report& report = {});
    void clear();
    const Definition* find(Word id) const;
    bool typeCreatesDebris(const types::ObjectDatabase&, types::TypeId) const;
    bool typeCreatesWreck(const types::ObjectDatabase&, types::TypeId) const;
};

Word explosionEffectId(const types::ObjectDatabase&, types::TypeId, Word flags);
Word bodyExplosionDefinition(const types::ObjectDatabase&, types::TypeId, Word flags);
} // namespace x3fl::effects

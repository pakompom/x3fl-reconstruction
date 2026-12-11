#pragma once

#include "definitions.hpp"
#include "particles.hpp"

namespace x3fl::sector {
class SectorWorld;
}

namespace x3fl::audio {
class SoundSystem;
}

namespace x3fl::effects {
using engine3d::Basis;
using engine3d::JobScene;
using engine3d::SceneInstance;
using sector::SectorObject;

enum class Kind : int { Engine = 0, Death = 1, Impact = 3, Launch = 4, Body = 5 };
enum class ElementState { Pending, Active, Finished };

struct Element {
    SceneInstance* node{};
    ElementState state{};
    Word sizeVariation{};
};

struct Effect {
    const Definition* definition{};
    std::vector<Element> elements;
    SectorObject* owner{};
    SectorObject* source{};
    Word storyObject{};
    Word debrisCut{};
    Word key{};
    Word startTime{};
    Kind kind{};
    Vec3 position;
    Basis rotation{};
    Basis sourceRotation{};

    Effect() {
        engine3d::setIdentity(rotation);
    }
};

struct RelativeExplosion {
    SceneInstance* node{};
    Word start{};
    Word expiry{};
    Word phase{};
    Word flags{};
    Word initialSize{};
    Word finalSize{};
};

class EffectSystem {
public:
    EffectSystem(sector::SectorWorld&, audio::SoundSystem&);
    Definitions definitions;
    std::function<void(int, std::string_view)> callStory;
    Particles particles;
    bool init();
    void shutdown();
    void bindWorldServices();
    void setFrame(Word gameTime, Word frameDelta, std::uint32_t renderFlags, std::uint32_t renderFlags2);
    void moveExplObjects();
    void clearAll();
    void clearActive();
    void deleteObjectEffects(JobScene&);
    void removeObject(SectorObject&);
    bool typeCreatesDebris(types::TypeId) const;
    bool typeCreatesWreck(types::TypeId) const;
    void explosionSound(SectorObject&);
    void impactSound(SectorObject&, const SectorObject&);
    void collisionImpact(SectorObject&, const SectorObject&);
    void objectDeath(SectorObject&, SectorObject* attacker, Word storyObject);
    void movingObject(SectorObject&);
    void bulletLaunch(SectorObject&, Word effect, Word slot, Vec3, const Basis&);

    void relativeExplosion(JobScene&, Word body, Vec3 position, Word size);
    Effect* objectEffect(Kind, Word key, Word definition, SectorObject&, Vec3 pos = {},
                         const Basis* rotation = nullptr);

    ParticleBuffer buildParticleBuffer(const JobScene& scene, const SceneInstance& camera) const {
        return particles.build(scene, camera);
    }

    const std::list<Effect>& active() const {
        return active_;
    }

private:
    sector::SectorWorld& world_;
    GameData& data_;
    audio::SoundSystem& sound_;
    std::list<Effect> active_;
    std::list<RelativeExplosion> relative_;
    Word now_{};
    Word delta_{};
    Word keyBase_{};
    std::uint32_t renderFlags_{};
    std::uint32_t renderFlags2_{};
    Effect* create(Kind, Word key, Word def, SectorObject&, SectorObject* source, Word story, Word debrisCut,
                   Vec3 pos, Word delay, const Basis* rotation = nullptr);
    void free(Effect&);
    void playLocal(Word, const SceneInstance*);
    bool update(Effect&);
    Word propagateElements(SectorObject&, Kind, Word def, const Vec3* impact);
    Word spawnOnVertices(SectorObject&, Kind, Word key, const ElementDefinition&, const Vec3* impact,
                         Word delay);
    bool breakupObject(SectorObject&);
    void updateRelative();
    void updateActive();
    void configureCut(Effect&, Element&, const ElementDefinition&, SceneInstance&);
    void pushObjects(Effect&);
    void finishWreck(Effect&);
};
} // namespace x3fl::effects

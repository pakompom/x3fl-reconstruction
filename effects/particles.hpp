#pragma once

#include "../engine3d/scene_jobs.hpp"
#include "../system/hash_table.hpp"

#include <list>

namespace x3fl {
class GameData;
}

namespace x3fl::sector {
struct SectorObject;
}

namespace x3fl::effects {

struct ParticleVertex {
    std::array<float, 3> position;
    std::array<float, 2> cornerOffset;
    std::array<float, 2> uv;
    std::uint32_t color;
};

struct ParticleBatch {
    std::size_t firstParticle{};
    std::size_t particleCount{};
    int materialId{};
    std::uint32_t flags{};
};

struct ParticleBuffer {
    std::vector<ParticleVertex> vertices;
    std::vector<ParticleBatch> batches;
};

struct Particle {
    engine3d::Vec3 position{};
    engine3d::Vec3 trail{};
    engine3d::Vec3 velocity{};
    engine3d::Basis orientation{};
    engine3d::JobScene* scene{};
    int texture{};
    int flags{};
    int lastUpdate{};
    int size{};
    int expiry{};
    int angle{};
    int opacity{};
    int rotationSpeed{};
    int randomRotation{};
    int fade{};
    std::array<int, 4> uv{};
    bool advanced{};
};

class Particles {
public:
    explicit Particles(GameData& data) : data_(data) {}

    void attach(sector::SectorObject&, int attachment, int type, engine3d::Vec3 position, int now);
    void remove(sector::SectorObject&, int temporaryType = -1);
    void emit(int now);
    void advance(int now);
    void clearEmitters();
    void releaseScene(engine3d::JobScene&);
    ParticleBuffer build(const engine3d::JobScene&, const engine3d::SceneInstance&) const;

    const std::list<Particle>& active() const {
        return active_;
    }

    static constexpr int kFirstTemporaryAttachment = 301;
    static constexpr std::size_t kPoolLimit = 20000; // B3DB_InitState, Linux 0x0805f930 | Windows 0x00482ad0

    struct Emitter {
        int lastUpdate{};
        engine3d::Vec3 lastPosition{};
    };

    struct System {
        int id{};
        int attachment{};
        int type{};
        int relativeSpeed{};
        int lastUpdate{};
        sector::SectorObject* owner{};
        engine3d::Vec3 local{};
        engine3d::Vec3 previousPosition{};
        engine3d::Vec3 previousVelocity{};
        engine3d::Basis localRotation{};
        engine3d::Quaternion previousOrientation{};
        engine3d::JobScene* scene{};
        std::vector<Emitter> emitters;
    };

    const std::list<System>& systems() const {
        return systems_;
    }

    System* find(int id) const;
    System& createReplaySystem(int recordedId, int now);
    void setType(System&, int type, int now);
    void emit(System&, int now, engine3d::Vec3 position, engine3d::Quaternion orientation,
              engine3d::Vec3 velocity, int speed, int angularSpeed);

private:
    GameData& data_;
    system::HashTable<System*> registry_;
    std::list<System> systems_;
    std::list<Particle> active_;
};
} // namespace x3fl::effects

#include "../client/input.hpp"
#include "../engine3d/scene_graph.hpp"
#include "weapons.hpp"

#include <algorithm>
#include <limits>

namespace x3fl::sector {
using types::Bullet;
using namespace engine3d;

namespace {
bool setBeamOrigin(SectorObject& bullet) {
    auto* source = bullet.bulletSource;
    if (!source || !source->hasInstance) {
        return false;
    }
    const auto& basis = source->flight.orientation;
    bullet.instancePosition = source->instancePosition + transformByColumns(bullet.bullet.localAnchor, basis);
    multiply(bullet.bullet.localOrientation, basis, bullet.flight.orientation);
    return true;
}
}

// Linux 0x08104830 | Windows 0x004514f0
void SectorWeapons::positionBeam(SectorObject& bullet, int now) {
    auto* record = combat.database.find(MainType::Bullet, bullet.subtype);
    if (!record) {
        return;
    }
    const auto& type = std::get<types::Bullet>(record->data);
    if (!(type.flags & Bullet::Beam) || !setBeamOrigin(bullet)) {
        return;
    }
    auto& data = bullet.bullet;
    int halfRange = combat.projectileRange(bullet) / 2;
    if (data.flags & BulletState::BeamContact) {
        data.flags &= ~BulletState::BeamContact;
        int offset = length(bullet.collisionCenter);
        if (bullet.collisionCenter.z <= 0) {
            offset = sub(0, offset);
        }
        halfRange = std::max(1, add(bullet.radius, offset) / 2);
    }
    int age = sub(now, data.created);
    int left = sub(bullet.bulletExpires, now);
    int fade = type.lifetime / 4;
    if (age < fade) {
        bullet.alphaOverride = client::CL_MapClampedInputRange(0, fade, 16, 255, age);
    } else if (left < fade) {
        bullet.alphaOverride = client::CL_MapClampedInputRange(0, fade, 1, 255, left);
    } else {
        bullet.alphaOverride = 255;
    }
    bullet.alphaOverride =
        fixedMul(bullet.alphaOverride, sub(kFixedOne, combat.effects.randomInteger(13107)));
    bullet.radius = halfRange;
    constexpr int kLargestScale = 0x40000000;
    bullet.instanceScale = {kFixedOne, kFixedOne,
                            bullet.instanceSize >= fixedDiv(halfRange, kLargestScale)
                                ? fixedDiv(halfRange, bullet.instanceSize)
                                : kLargestScale};
    bullet.instancePosition =
        bullet.instancePosition + scale(engine3d::forwardAxis(bullet.flight.orientation), halfRange);
    host.syncWorldTransform(bullet);
    bullet.flight.desiredSpeed = 0;
    bullet.flight.speed = 0;
}

// Linux 0x08104ce0 | Windows 0x004517f0
void SectorWeapons::updateArcGeometry(SectorObject& bullet) {
    auto* record = combat.database.find(MainType::Bullet, bullet.subtype);
    if (!record || !bullet.parent || !bullet.instance) {
        return;
    }
    const auto& type = std::get<types::Bullet>(record->data);
    if (!(type.flags & Bullet::Zigzag) || !host.loadGunBody(bullet.bodyId) || !setBeamOrigin(bullet)) {
        return;
    }
    auto& data = bullet.bullet;
    int range = combat.projectileRange(bullet);
    int zScale = data.longitudinalScale;
    auto random = [&](int maximum) { return combat.effects.randomInteger(maximum); };
    auto jitter = [&] { return sub(random(2048), 1024); };
    Euler angles = directionAngles(engine3d::forwardAxis(bullet.flight.orientation));
#ifdef _WIN32
    angles.beta = Angle(add(angles.beta, jitter()));
    angles.alpha = Angle(add(angles.alpha, jitter()));
    angles.gamma = random(kFixedOne);
#else
    angles.gamma = random(kFixedOne);
    angles.beta = Angle(add(angles.beta, jitter()));
    angles.alpha = Angle(add(angles.alpha, jitter()));
#endif
    fromEuler(bullet.flight.orientation, angles);
    bullet.instanceSize = fixedDiv(1000, zScale);
    bullet.instanceScale = {kFixedOne, kFixedOne, zScale};
    auto& scene = host.sceneGraph();
    auto& root = *bullet.instance;
    root.rotation = bullet.flight.orientation;
    root.position = bullet.instancePosition;
    scene.setSize(root, bullet.instanceSize);
    scene.setScale(root, bullet.instanceScale);
    Vec3 tip{};
    Euler segmentAngles{};
    std::size_t nextChild = 0;
    bool seeking = true;
    for (int n = 0; n < 20; ++n) {
        int halfLength = 10000;
        if (seeking) {
            Vec3 pivot = bullet.instancePosition + transformByColumns(tip, bullet.flight.orientation);
            int best = std::numeric_limits<int>::max();
            SectorObject* target = nullptr;
            // ORIGINAL_BEHAVIOR: Every link searches along the root's forward axis. The selected
            // object's range is its largest coordinate difference, including the firing ship.
            for (const auto& list : bullet.parent->children) {
                for (auto* candidate : list) {
                    if (!candidate || candidate == &bullet ||
                        (candidate->flags & SectorObject::BulletObject)) {
                        continue;
                    }
                    Vec3 offset = candidate->instancePosition - pivot;
                    int d = maxAbs(offset);
                    if (d < range && d < best &&
                        dot(engine3d::forwardAxis(bullet.flight.orientation),
                            normalizeTo(offset, kFixedOne)) > 52428) {
                        best = d;
                        target = candidate;
                    }
                }
            }
            if (target) {
                Vec3 offset = target->instancePosition - pivot;
                int d = length(offset);
                Vec3 local = transformByRows(offset, bullet.flight.orientation);
                segmentAngles =
                    directionAngles({fixedDiv(local.x, d), fixedDiv(local.y, d), fixedDiv(local.z, d)});
                halfLength = d / 2;
            } else {
                seeking = false;
            }
        }
        if (!seeking) {
            segmentAngles.alpha = Angle(add(segmentAngles.alpha, jitter()));
            segmentAngles.beta = Angle(add(segmentAngles.beta, jitter()));
        }
        segmentAngles.gamma = random(kFixedOne);
        // ORIGINAL_BEHAVIOR: The walker skips at most one child with a different body.
        if (nextChild < root.children.size() && root.children[nextChild]->bodyId != root.bodyId) {
            ++nextChild;
        }
        if (nextChild == root.children.size()) {
            auto* node = scene.createBody(root.bodyId);
            if (!node) {
                return;
            }
            scene.attach(*node, root);
            host.buildBulletCollision(*node, {type.hitBox[0], type.hitBox[1], zScale}, 0, true);
        }
        auto& segment = *root.children[nextChild++];
        fromEuler(segment.rotation, segmentAngles);
        scene.setSize(segment, fixedDiv(halfLength, zScale));
        scene.setScale(segment, {kFixedOne, kFixedOne, zScale});
        const auto delta = scale(engine3d::forwardAxis(segment.rotation), halfLength);
        segment.position = tip + delta;
        tip = segment.position + delta;
    }
    bullet.radius = host.cachedTotalSize(bullet);
    bullet.flight.desiredSpeed = 0;
    bullet.flight.speed = 0;
    bullet.flight.velocity = {};
}

} // namespace x3fl::sector

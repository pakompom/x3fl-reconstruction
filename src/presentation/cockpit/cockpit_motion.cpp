#include "cockpits_internal.hpp"
#include "engine3d/scene/scene_flags.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::presentation {
using engine3d::add;
using engine3d::fixedDiv;
using engine3d::fixedMul;
using engine3d::mulDiv;
using engine3d::sub;

namespace {
int cutId(GameData& data, const types::Cut& cut) {
    if (cut.id) {
        return *cut.id;
    }
    return cut.name.empty() ? 0 : data.models.cutId(cut.name);
}
}

// ID_SetCockpitDamageFeedback. Linux 0x0814a5c0 | Windows 0x0042f7f0
void Cockpits::Impl::damageFeedback(sector::SectorObject& object, int intensity) {
    auto& manager = owner.manager;
    for (auto key = manager.cockpits.nextKey(); key; key = manager.cockpits.nextKey(key)) {
        auto& cockpit = *manager.find(key);
        if (cockpit.cockpitReference.id != object.id || cockpit.viewMode != 1) {
            continue;
        }
        cockpit.damageFeedbackUntil = add(game.time.gameTimeMs, 1000);
        cockpit.damageFeedbackIntensity = std::clamp(intensity, 0, 100);
    }
}

// IC_CreateCutsceneInstrument. Linux 0x08141890 | Windows 0x00427c70
void Cockpits::Impl::updateCutscene(Cockpit& cockpit, sector::SectorObject* ship) {
    if (!ship || cockpit.viewMode != 1) {
        hud.freeCutsceneBodies(cockpit);
        return;
    }
    int id = cockpit.cutscene.bodyOverride;
    if (id == -1) {
        auto* row =
            ship->type == MainType::Ship ? game.data.objects.find(ship->type, ship->subtype) : nullptr;
        if (!row || (id = cutId(game.data, std::get<types::Ship>(row->data).cockpitScene)) <= 0) {
            hud.freeCutsceneBodies(cockpit);
            return;
        }
    }
    auto* cut = game.data.scenes.loadCut(id);
    if (!cut) {
        hud.freeCutsceneBodies(cockpit);
        return;
    }
    if (!cockpit.cutscene.cockpitBodyEnabled) {
        hud.freeCutsceneBodies(cockpit);
    } else {
        if (cockpit.cutscene.bodies.empty()) {
            cockpit.cutscene.bodies.resize(cut->paths.size());
            bool assignedShadow = false;
            for (std::size_t i = 0; i < cut->paths.size(); ++i) {
                int model = cut->paths[i].bodyOrCutId;
                if (model < 0) {
                    continue;
                }
                auto& b = cockpit.cutscene.bodies[i].emplace();
                bool isLight = model >= 1000 && model < 2000;
                bodies.init(b, isLight ? -1 : model, static_cast<int>(i));
                auto* node = game.data.graph.find(bodies.ensure(b).id);
                if (!node) {
                    continue;
                }
                if (isLight) {
                    // ORIGINAL_DEVIATION: Retail uses the encoded body ID as a light table index.
                    // An oversized ID reads adjacent B3D state. Use a zero-initialized light in that case.
                    engine3d::LightType light{};
                    if (std::size_t(model) < game.data.rendering.lights.size()) {
                        light = game.data.rendering.lights[model];
                    }
                    if (light.shadowRange > 0 && !assignedShadow) {
                        node->flags |= engine3d::InstanceFlag::CastShadows;
                        node->shadowRange = light.shadowRange;
                        assignedShadow = true;
                    }
                    if (light.bumpMaps > 0) {
                        node->flags |= engine3d::InstanceFlag::BumpMappedLight;
                    }
                    if (light.type == 3) {
                        node->flags |= engine3d::InstanceFlag::SpotLight;
                        node->lightAttenuation = {65536, 655360, 0};
                        node->lightRange = 1000000;
                        engine3d::setIdentity(node->rotation);
                    }
                    node->lightColor = {light.red, light.green, light.blue};
                    bodies.showDefault(b, cockpit.scene);
                    if (light.lensflare >= 0) {
                        node->flags |= engine3d::InstanceFlag::LensflareSource;
                        node->lensflareType = light.lensflare;
                    }
                } else {
                    bodies.showDefault(b, cockpit.scene);
                    game.data.graph.makeCollisionBox(*node, 0);
                }
                bodies.startPath(b, cut->id, b.parameter);
            }
        }
        for (std::size_t i = 0; i < std::min(cockpit.cutscene.bodies.size(), cut->paths.size()); ++i) {
            if (cut->paths[i].bodyOrCutId <= 0 || !cockpit.cutscene.bodies[i]) {
                continue;
            }
            auto* instance = game.data.graph.find(bodies.ensure(*cockpit.cutscene.bodies[i]).id);
            // I3D_SetRenderParameterStub ignores positive shading.
            if (instance && cockpit.cutscene.shading <= 0) {
                instance->overrideEffect = 0;
            }
        }
    }
    updateMotion(cockpit, *ship);
}

// IC_UpdateCockpitMotion. Linux 0x08141ce0 | Windows 0x00428160
void Cockpits::Impl::updateMotion(Cockpit& cockpit, sector::SectorObject& ship) {
    int dt = game.time.frameDeltaMs;
    auto speed = ship.flight.speed;
    int acceleration = mulDiv(sub(speed, cockpit.cutscene.lastSpeed), 1000, dt);
    auto r = ship.flight.rotationSpeed;
    Vec3 rates{r.x, r.y, r.z};
    bool idle = (ship.flags & sector::SectorObject::Autopilot) || (!r.x && !r.y && !r.z);
    auto thrusting = [&] {
        auto maximum = sector::maxSpeed(game.world.combat, ship, game.time.gameTimeMs);
        return maximum && maximum / 10 < std::abs(std::int64_t(ship.flight.desiredSpeed) - speed);
    };
    if (!(ship.flags & sector::SectorObject::Autopilot)) {
        int limit = std::max(0, mulDiv(104857, dt, 1000));
        Vec3 changes{};
        for (std::size_t i = 0; i < 3; ++i) {
            changes[i] = rates[i]
                             ? std::clamp(sub(rates[i], cockpit.cutscene.lastRotationSpeed[i]), -limit, limit)
                             : 0;
            cockpit.cutscene.rotation[i] = sub(cockpit.cutscene.rotation[i], fixedMul(changes[i], 458));
        }
        int x = fixedDiv(fixedMul(changes[0], std::min(speed, 100000)), 2000000);
        int y = fixedDiv(fixedMul(changes[1], std::min(speed, 100000)), 2000000);
        if (thrusting()) {
            cockpit.cutscene.offset[2] =
                add(cockpit.cutscene.offset[2],
                    fixedMul(fixedMul(sub(acceleration, cockpit.cutscene.acceleration), 6553), 13107));
        }
        cockpit.cutscene.rotation[0] = add(cockpit.cutscene.rotation[0], x);
        cockpit.cutscene.rotation[1] = add(cockpit.cutscene.rotation[1], y);
        // ORIGINAL_BEHAVIOR: Roll adds the same speed-dependent correction as the first rotation axis.
        cockpit.cutscene.rotation[2] = add(cockpit.cutscene.rotation[2], x);
    }
    for (int i = 0; i < 3; ++i) {
        cockpit.cutscene.offset[i] = std::clamp(cockpit.cutscene.offset[i], -50, 50);
        int maxAngle = i == 2 ? 983 : 1638;
        cockpit.cutscene.rotation[i] = std::clamp(cockpit.cutscene.rotation[i], -maxAngle, maxAngle);
    }
    cockpit.cutscene.lastRotationSpeed = rates;
    cockpit.cutscene.lastSpeed = speed;
    cockpit.cutscene.acceleration = acceleration;
    if (acceleration > 0 && thrusting()) {
        int amplitude = std::min(20, fixedMul(acceleration, 655));
        for (int i = 0; i < 2; ++i) {
            cockpit.cutscene.offset[i] =
                add(cockpit.cutscene.offset[i], 2 * game.data.random.X_LongRandom(amplitude + 1) - amplitude);
        }
    }
    if (dt > 499) {
        cockpit.cutscene.rotation = {};
        cockpit.cutscene.offset = {};
    } else if (idle) {
        for (int i = 0; i < 3; ++i) {
            cockpit.cutscene.rotation[i] = mulDiv(cockpit.cutscene.rotation[i], 500 - dt, 500);
            cockpit.cutscene.offset[i] = mulDiv(cockpit.cutscene.offset[i], 500 - dt, 500);
        }
    }
}

// IC_UpdateCockpit damage shake and cutscene camera transform. Linux 0x08139c40 | Windows 0x00421f50
engine3d::Basis Cockpits::Impl::cockpitShake(Cockpit& cockpit, const sector::SectorObject* ship) {
    auto now = game.time.gameTimeMs;
    int remaining = sub(cockpit.damageFeedbackUntil, now);
    int strength = cockpit.damageFeedbackIntensity;
    if (remaining <= 0) {
        cockpit.damageFeedbackUntil = now;
        strength = 0;
        remaining = 0;
    }
    if (int t = sub(cockpit.extraShakeUntil, now); t > 0) {
        remaining = add(remaining, t);
        strength = add(strength, 50);
    } else {
        cockpit.extraShakeUntil = now;
    }
    engine3d::Euler angles{};
    if (remaining && ship && cockpit.viewMode == 1 && ship->parent && ship->parent->type == MainType::Space) {
        strength = std::min(strength, 100);
        auto randomAngle = [&] {
            int angle = (game.data.random.X_RandomBounded(64) - 32) * 16 * strength / 100;
            return remaining < 1000 ? angle / 2 + mulDiv(angle, 2 * remaining - 1000, 2000) : angle;
        };
        angles.beta = randomAngle();
        angles.gamma = randomAngle();
    }
    engine3d::Basis shake;
    engine3d::Basis motion;
    engine3d::Basis result;
    engine3d::fromEuler(shake, angles);
    engine3d::fromEuler(
        motion, {cockpit.cutscene.rotation[0], cockpit.cutscene.rotation[1], cockpit.cutscene.rotation[2]});
    engine3d::multiply(shake, motion, result);
    return result;
}
} // namespace x3fl::presentation

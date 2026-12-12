#include "audio/sound_flags.hpp"
#include "cockpits_internal.hpp"
#include "engine3d/projection.hpp"
#include "engine3d/scene/scene_flags.hpp"
#include "sector/flight/flight.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::presentation {
namespace {
using engine3d::add;
using engine3d::Basis;
using engine3d::fixedDiv;
using engine3d::fixedMul;
using engine3d::kFixedOne;
using engine3d::mulDiv;
using engine3d::sub;

engine3d::Vec3 asVector(Vec3 a) {
    return {a[0], a[1], a[2]};
}

Vec3 storeVector(engine3d::Vec3 a) {
    return {a.x, a.y, a.z};
}

Matrix3 storeRotation(const Basis& b) {
    Matrix3 m{};
    for (int i = 0; i < 3; ++i) {
        std::copy_n(b.rows[i].begin(), 3, m[i].begin());
    }
    return m;
}

Basis asRotation(const Matrix3& m) {
    Basis b;
    for (int i = 0; i < 3; ++i) {
        std::copy_n(m[i].begin(), 3, b.rows[i].begin());
    }
    return b;
}

Vec3 angles(engine3d::Vec3 v) {
    auto a = engine3d::directionAngles(v);
    return {a.alpha, a.beta, 0};
}

Basis rotation(Vec3 a) {
    Basis b;
    fromEuler(b, {a[0], a[1], a[2]});
    return b;
}

engine3d::Vec3 translated(const sector::SectorObject* object) {
    return object && object->instance ? object->instance->position : engine3d::Vec3{};
}

engine3d::Vec3 interpolate(engine3d::Vec3 a, engine3d::Vec3 b, Word time, Word duration) {
    // ORIGINAL_BEHAVIOR: The game rounds the fixed-point product before dividing, even though
    // time and duration are ordinary milliseconds.
    auto blend = [&](Word x, Word y) { return sub(x, fixedDiv(fixedMul(sub(x, y), time), duration)); };
    return {blend(a.x, b.x), blend(a.y, b.y), blend(a.z, b.z)};
}

Word eased(Word from, Word to, Word numerator, Word denominator) {
    return add(add(from, to) / 2, mulDiv(sub(to, from), numerator, denominator));
}
}

// IC_UpdateViewTransform. Linux 0x0813b4b0 | Windows 0x00423160
void Cockpits::Impl::updateView(Cockpit& cockpit) {
    auto now = game.time.gameTimeMs;
    auto frame = game.time.frameDeltaMs;
    auto* ship = game.world.find(cockpit.cockpitReference.id);
    auto* ref = game.world.find(cockpit.reference.id);
    auto* view = game.world.find(cockpit.referenceView.id);
    Word elapsed = sub(now, cockpit.viewStartedAt);
    Word radius = engine3d::wrappingAbs(cockpit.viewCameraOffset[2]);
    auto* tracked = game.world.find(cockpit.trackedObject.id);
    switch (cockpit.viewConnectMode) {
    case 1: {
        cockpit.targetViewRotation = {};
        if (!tracked || !tracked->instance || !ship) {
            break;
        }
        auto dir = transformByRows(tracked->instance->worldPosition - targeting.cockpitPosition(cockpit),
                                   targeting.shipViewTransform(cockpit));
        if (dir.z <= 0) {
            break;
        }
        auto a = angles(dir);
        for (int i = 0; i < 2; ++i) {
            cockpit.targetViewRotation[i] = std::clamp(engine3d::signedTurn(a[i]), -16384, 16384);
        }
        break;
    }
    case 2:
        if (ship && ship->type == MainType::Ship) {
            int t = sector::cockpitTurret(game.data.objects, *ship, cockpit.cockpitNumber);
            cockpit.targetViewRotation = {};
            if (t >= 0 && std::size_t(t) < ship->turrets.size()) {
                cockpit.targetViewRotation = {std::clamp(ship->turrets[t].alpha, -16384, 16384),
                                              std::clamp(ship->turrets[t].beta, -16384, 16384), 0};
            }
        }
        break;
    case 3: {
        Basis b = rotation(cockpit.targetViewRotation);
        if (ship && ref && ship != ref && ref->instance) {
            auto orient = targeting.shipViewTransform(cockpit);
            auto dir = transformByRows(ref->instance->position - targeting.cockpitPosition(cockpit), orient);
            auto look = rotation(angles(dir));
            Basis absoluteView;
            multiply(look, orient, absoluteView);
            multiplyTransposed(absoluteView, sector::flightOrientation(*ref), b);
            auto r = engine3d::toEuler(b);
            cockpit.targetViewRotation = {engine3d::signedTurn(r.alpha), engine3d::signedTurn(r.beta),
                                          engine3d::signedTurn(r.gamma)};
        }
        cockpit.viewRotation = cockpit.targetViewRotation;
        cockpit.viewRotationMatrix = storeRotation(b);
        return;
    }
    case 4: {
        if (!ref) {
            break;
        }
        engine3d::Vec3 pos;
        if (cockpit.viewConnectFlags & 1) {
            auto a = engine3d::Angle(mulDiv(kFixedOne, elapsed, cockpit.cinematicLoopTime));
            pos = {fixedMul(radius, engine3d::sine(a)), 0, fixedMul(radius, engine3d::cosine(a))};
        } else {
            float t = float(cockpit.cinematicLoopTime / 2 - elapsed) * 0.70700002f /
                      float(cockpit.cinematicLoopTime);
            float squared = t * t;
            pos = {engine3d::truncateToWord(float(ref->radius) * 4.f * ((squared - 1.f) * squared + 0.25f)),
                   0, engine3d::truncateToWord((t / 0.70700002f) * float(radius))};
        }
        pos = transformByColumns(pos, rotation({0, 0, cockpit.orbitAngle}));
        cockpit.viewPosition = storeVector(pos);
        cockpit.targetViewRotation = angles(engine3d::Vec3{} - pos);
        if (elapsed < 0 || elapsed >= cockpit.cinematicLoopTime) {
            changeConnectMode(cockpit, 4);
        }
        break;
    }
    case 5:
        if (ref) {
            cockpit.targetViewRotation = angles(translated(ref) - asVector(cockpit.viewPosition));
            if (elapsed < 0 || elapsed > cockpit.cinematicLoopTime) {
                changeConnectMode(cockpit, 5);
            }
        }
        break;
    case 6: {
        if (cockpit.flags & 0x30) {
            if (cockpit.flags & 0x20) {
                cockpit.viewPosition =
                    storeVector(asVector(cockpit.referenceViewPosition) + asVector(cockpit.viewCameraOffset));
            } else if (view) {
                cockpit.viewPosition = storeVector(translated(view) + asVector(cockpit.viewCameraOffset));
            }
            if (cockpit.flags & 0x42) {
                auto aim = asVector(cockpit.referencePosition);
                if ((cockpit.flags & 0x40) && ref) {
                    aim = translated(ref);
                    if (cockpit.flags & 0x80) {
                        aim = aim +
                              transformByColumns(asVector(cockpit.viewCameraOffset),
                                                 rotation({ref->flight.angles.alpha, ref->flight.angles.beta,
                                                           ref->flight.angles.gamma}));
                    }
                }
                cockpit.targetViewRotation = angles(aim - asVector(cockpit.viewPosition));
            }
        } else if (cockpit.positionDuration && cockpit.viewDuration) {
            // ORIGINAL_BEHAVIOR: Camera travel extrapolates past its duration. Only the
            // aim offset and angle offsets clamp to the end of their interpolation.
            Word positionTime = sub(now, cockpit.positionStartedAt);
            auto local = interpolate(asVector(cockpit.viewCameraOffset), asVector(cockpit.viewCameraOffset2),
                                     positionTime, cockpit.positionDuration);
            if (cockpit.positionAngle1 != Vec3{}) {
                auto sweep =
                    asVector(cockpit.positionAngle1) +
                    scaleRatio(asVector(cockpit.positionAngle2), positionTime, cockpit.positionDuration);
                local = transformByColumns(local, rotation({sweep.x, 0, 0}));
                local = transformByColumns(local, rotation({0, sweep.y, sweep.z}));
            }
            if (ref && ref->instance) {
                auto world = transformByColumns(local, ref->instance->rotation) + translated(ref);
                cockpit.viewPosition = storeVector(world);
                cockpit.referencePosition = storeVector(world - local);
            } else {
                cockpit.viewPosition = storeVector(asVector(cockpit.referencePosition) + local);
            }
            if (view && view->instance) {
                cockpit.referenceViewPosition = storeVector(translated(view));
            }
            Word time = (elapsed < 0 || elapsed > cockpit.viewDuration) ? cockpit.viewDuration : elapsed;
            auto aim = asVector(cockpit.referenceViewPosition) +
                       interpolate(asVector(cockpit.viewPointOffset), asVector(cockpit.viewPointOffset2),
                                   time, cockpit.viewDuration);
            cockpit.viewPointPosition = storeVector(aim);
            auto look = angles(aim - asVector(cockpit.viewPosition));
            // ORIGINAL_BEHAVIOR: The direction helper writes alpha/beta only. Roll feeds back into the next call.
            look[2] = cockpit.targetViewRotation[2];
            for (int i = 0; i < 3; ++i) {
                cockpit.targetViewRotation[i] = sub(
                    add(look[i], cockpit.viewAngle1[i]),
                    mulDiv(sub(cockpit.viewAngle1[i], cockpit.viewAngle2[i]), time, cockpit.viewDuration));
            }
        }
        break;
    }
    case 8: {
        cockpit.viewDuration = 10000;
        if (!ref && !(cockpit.flags & 2)) {
            break;
        }
        if (std::uint32_t(elapsed) > 10000) {
            elapsed = 0;
        }
        cockpit.viewPosition = storeVector(interpolate(asVector(cockpit.viewCameraOffset),
                                                       asVector(cockpit.viewCameraOffset2), elapsed, 10000));
        auto aim = interpolate(asVector(cockpit.viewPointOffset), asVector(cockpit.viewPointOffset2), elapsed,
                               10000);
        if (cockpit.flags & 4) {
            aim = aim + ((cockpit.flags & 2) ? asVector(cockpit.referencePosition) : translated(ref));
        }
        auto target = angles(aim - asVector(cockpit.viewPosition));
        for (int i = 0; i < 2; ++i) {
            auto delta = sub(target[i], cockpit.viewRotation[i]);
            cockpit.targetViewRotation[i] = delta > 32768    ? sub(target[i], kFixedOne)
                                            : delta < -32768 ? add(target[i], kFixedOne)
                                                             : target[i];
        }
        cockpit.targetViewRotation[2] = 0;
        break;
    }
    case 9: {
        if ((!ref && !(cockpit.flags & 2)) || cockpit.cinematicLoopTime <= 0) {
            break;
        }
        if (elapsed < 0 || elapsed > cockpit.cinematicLoopTime) {
            cockpit.viewStartedAt = now;
            elapsed = 0;
        }
        auto angle = engine3d::Angle(mulDiv(kFixedOne, elapsed, cockpit.cinematicLoopTime));
        engine3d::Vec3 pos{fixedMul(radius, engine3d::sine(angle)), cockpit.viewCameraOffset2[2],
                           fixedMul(radius, engine3d::cosine(angle))};
        cockpit.viewPosition = storeVector(pos);
        cockpit.targetViewRotation = angles(engine3d::Vec3{} - pos);
        break;
    }
    default:
        cockpit.viewConnectMode = 0;
        break;
    }
    if (cockpit.viewLocked) {
        cockpit.viewRotation = cockpit.targetViewRotation;
    } else {
        for (int i = 0; i < 3; ++i) {
            Word& here = cockpit.viewRotation[i];
            Word& want = cockpit.targetViewRotation[i];
            Word& rate = cockpit.viewAngularVelocity[i];
            if (here != want) {
                bool increasing = here < want;
                auto motion = sector::integrateRotationAxis(engine3d::wrappingAbs(sub(want, here)),
                                                            increasing ? rate : sub(0, rate), kFixedOne,
                                                            kFixedOne, frame);
                rate = increasing ? motion.velocity : sub(0, motion.velocity);
                here = increasing ? add(here, motion.step) : sub(here, motion.step);
                if (increasing ? here > want : here < want) {
                    here = want;
                    rate = 0;
                }
            }
            if (!cockpit.noDecay) {
                auto drop = fixedDiv(frame, 3000);
                if (want > 0) {
                    want = std::max(0, sub(want, drop));
                } else if (want < 0) {
                    want = std::min(0, add(want, drop));
                }
            }
        }
    }
    cockpit.viewRotationMatrix = storeRotation(rotation(cockpit.viewRotation));
}

// IC_UpdateCockpit, sector camera, cockpit component and exterior obstruction handling.
// Linux 0x08139c40 | Windows 0x00421f50
void Cockpits::Impl::updateSectorCamera(Cockpit& c, engine3d::SceneInstance& camera,
                                        sector::SectorObject& ref, sector::SectorObject* ship,
                                        sector::SectorObject* space, const Basis& view, const Basis& shake) {
    auto& graph = game.data.graph;
    auto inSpace = [](const sector::SectorObject& object) {
        return object.parent && object.parent->type == MainType::Space;
    };
    auto* mount = c.viewMode == 1 && ship && ship->instance ? targeting.cockpitInstance(c) : nullptr;
    const types::Component* component = nullptr;
    if (mount && game.data.bodies.load(mount->bodyId)) {
        for (const auto& set : game.data.objects.components[1]) {
            if (game.world.bodyId(set.body) == mount->bodyId) {
                if (!set.components.empty()) {
                    component = &set.components.front();
                }
                break;
            }
        }
    }
    int overrideCut = -1;
    if (component) {
        engine3d::Vec3 eye = asVector(component->position);
        Basis local;
        engine3d::setIdentity(local);
        if (mount == ship->instance) {
            eye = engine3d::scale(eye, mount->size);
        } else {
            local = mount->rotation;
            eye = engine3d::scale(transformByColumns(eye, local), mount->size) + mount->position;
            auto* type = game.data.objects.find(MainType::Ship, ship->subtype);
            if (type && c.cockpitNumber > 0) {
                const auto& cockpits = std::get<types::Ship>(type->data).cockpits;
                if (std::size_t(c.cockpitNumber) < cockpits.size()) {
                    if (auto* cockpit = game.data.objects.find(MainType::Cockpit,
                                                               cockpits[c.cockpitNumber].cockpitType)) {
                        const auto& cut = std::get<types::Cockpit>(cockpit->data).scene;
                        overrideCut = cut.id.value_or(0);
                        if (!overrideCut && !cut.name.empty()) {
                            overrideCut = game.data.models.cutId(cut.name);
                        }
                    }
                }
            }
        }
        auto& rotation = inSpace(*ship) ? ship->instance->rotation : ship->instance->worldRotation;
        auto position = inSpace(*ship) ? ship->instance->position : ship->instance->worldPosition;
        camera.position = position + transformByColumns(eye + asVector(c.viewPosition), rotation);
        Basis orientation = view;
        if (c.viewConnectMode != 3) {
            multiply(orientation, local, orientation);
            multiply(orientation, rotation, orientation);
        }
        multiply(shake, orientation, camera.rotation);
    } else {
        bool fixed = c.viewConnectMode == 5 || c.viewConnectMode == 6 || (c.flags & 4);
        auto& rotation = inSpace(ref) ? sector::flightOrientation(ref) : ref.instance->worldRotation;
        camera.position = asVector(c.viewPosition);
        if (!fixed) {
            camera.position = transformByColumns(camera.position, rotation) +
                              (inSpace(ref) ? ref.instance->position : ref.instance->worldPosition);
        }
        if (!fixed && (c.viewConnectMode != 3 || (ship && ship != &ref))) {
            multiply(view, rotation, camera.rotation);
        } else {
            camera.rotation = view;
        }
    }
    if (overrideCut != c.cutscene.bodyOverride) {
        hud.freeCutsceneBodies(c);
        c.cutscene.bodyOverride = overrideCut;
    }
    auto offset = asVector(c.viewCameraOffset);
    if (!(offset.x || offset.y || offset.z) || (c.viewConnectMode >= 4 && c.viewConnectMode <= 6) ||
        c.viewConnectMode == 8 || c.viewConnectMode == 9) {
        return;
    }
    offset = transformByColumns(offset, camera.rotation);
    if (space && (space->flags2 & 0x8000)) {
        graph.createLensflareScene();
        if (auto* probe = graph.find(graph.lensflareProbeId)) {
            fromEuler(probe->rotation, engine3d::directionAngles(offset));
            probe->worldRotation = probe->rotation;
            probe->worldPosition = probe->position = camera.position;
            int size = engine3d::maxAbs(offset);
            int nearest = INT32_MAX;
            for (auto* wall : space->children[static_cast<unsigned>(MainType::InStation)]) {
                if (!wall->instance) {
                    continue;
                }
                graph.setSize(*probe, size);
                if (graph.checkPairAndStoreContacts(*probe, *wall->instance, size, 0)) {
                    nearest = std::min(nearest, probe->collisionCenter.z);
                }
            }
            if (nearest < INT32_MAX) {
                offset = engine3d::normalizeTo(offset, nearest);
            }
        }
    }
    camera.position = camera.position + offset;
}

// IC_UpdateCockpit. Linux 0x08139c40 | Windows 0x00421f50
void Cockpits::Impl::updateCockpit(Cockpit& cockpit) {
    auto& graph = game.data.graph;
    auto* ref = game.world.find(cockpit.reference.id);
    auto* ship = game.world.find(cockpit.cockpitReference.id);
    auto* space = game.world.find(cockpit.space.id);
    auto* observer = graph.find(cockpit.sectorCamera.id);
    auto* local = graph.find(cockpit.camera.id);
    updateView(cockpit);
    updateCutscene(cockpit, ship);
    Basis view = asRotation(cockpit.viewRotationMatrix);
    Basis shake = cockpitShake(cockpit, ship);
    if (local) {
        multiply(view, shake, local->rotation);
        local->position = transformByColumns(asVector(cockpit.cutscene.offset), local->rotation);
    }
    if (observer && ref && ref->instance) {
        updateSectorCamera(cockpit, *observer, *ref, ship, space, view, shake);
    }
    if (space && observer) {
        for (auto& list : space->children) {
            for (auto* object : list) {
                if (object->instance) {
                    object->instance->cameraPosition = engine3d::transformByRows(
                        object->instance->position - observer->position, observer->rotation);
                }
            }
        }
    }
    copyLights(cockpit);
    cockpit.scanTarget = {};
    if (hasMethod(311, "GetCurrentObjectIDInSector")) {
        int id = queryInteger(311, "GetCurrentObjectIDInSector");
        if (id && game.world.find(id)) {
            cockpit.scanTarget = {id};
        }
    }
    targeting.findMissionOffers(cockpit);
    targeting.collectContacts(cockpit);
    updateHud(cockpit);
    updateGrid(cockpit);
    updateDistanceLines(cockpit);
    hud.updateMessage(cockpit, game.time.gameTimeMs);
    hud.updateNavMap(cockpit, game.time.gameTimeMs, [this, &cockpit](Word tex, ObjectRef object) {
        drawNavMap(cockpit, tex, game.world.find(object.id));
    });
    hud.updateCameraMessage(cockpit);
    updateTip(cockpit);
    // Immediate HUD calls can replace the reference objects and cameras.
    if (!game.world.find(cockpit.reference.id)) {
        return;
    }
    ship = game.world.find(cockpit.cockpitReference.id);
    local = graph.find(cockpit.camera.id);
    Word focus = owner.manager.focus;
    Word localFocus = 16384;
    if (ship && cockpit.viewMode == 1) {
        if (cockpit.zoomFlags & 1) {
            if (cockpit.zoomFlags & 2) {
                Word elapsed = sub(game.time.realTimeMs, cockpit.zoomStartedAt);
                cockpit.zoomScale = std::uint32_t(elapsed) > 999 ? cockpit.zoomTo
                                    : elapsed
                                        ? eased(cockpit.zoomFrom, cockpit.zoomTo, 2 * elapsed - 1000, 2000)
                                        : cockpit.zoomFrom;
            } else {
                game.sound.playSound({}, 979);
                cockpit.zoomFrom = cockpit.zoomScale;
                cockpit.zoomTo = fixedMul(cockpit.zoomScale, 131072);
                cockpit.zoomStartedAt = game.time.realTimeMs;
            }
            cockpit.zoomFlags |= 2;
        } else {
            if (cockpit.zoomScale != kFixedOne) {
                if (cockpit.zoomFlags & 2) {
                    cockpit.zoomFlags &= ~4u;
                    cockpit.zoomFrom = cockpit.zoomScale;
                    cockpit.zoomTo = kFixedOne;
                    cockpit.zoomStartedAt = game.time.realTimeMs;
                } else {
                    Word elapsed = sub(game.time.realTimeMs, cockpit.zoomStartedAt);
                    if (std::uint32_t(elapsed) >= 3000) {
                        cockpit.zoomScale = kFixedOne;
                    } else if (elapsed > 2000) {
                        if (!(cockpit.zoomFlags & 4)) {
                            game.sound.playSound({}, 979);
                            cockpit.zoomFlags |= 4;
                        }
                        cockpit.zoomScale = eased(cockpit.zoomFrom, cockpit.zoomTo, 2 * elapsed - 5000, 2000);
                    }
                }
                cockpit.zoomFlags &= ~2u;
            }
        }
        cockpit.zoomFlags &= ~1u;
        localFocus = fixedDiv(16384, cockpit.zoomScale);
        focus = fixedDiv(focus, cockpit.zoomScale);
        if (auto* instance = targeting.cockpitInstance(cockpit)) {
            instance->flags |= engine3d::InstanceFlag::CullWhenCameraInside;
        }
    } else if (cockpit.viewConnectMode == 6) {
        focus = cockpit.cameraFocus;
    }
    if (local) {
        local->focus = std::max(262, localFocus);
    }
    cockpit.cameraFocus = std::max(262, focus);
    for (auto ref : {cockpit.galaxyCamera, cockpit.sectorCamera, cockpit.dustCamera}) {
        if (auto* camera = graph.find(ref.id)) {
            camera->focus = cockpit.cameraFocus;
        }
    }
    updateInstruments(cockpit);
    observer = graph.find(cockpit.sectorCamera.id);
    space = game.world.find(cockpit.space.id);
    if (!observer || !space) {
        return;
    }
    Word dt = sub(game.time.gameTimeMs, observer->previousFrameTime);
    if (observer->previousFrameTime && dt > 0 && dt < 3000) {
        engine3d::Vec3 delta = observer->position - observer->previousPosition;
        if (engine3d::length(delta) <= 4999999) {
            observer->velocity = engine3d::scaleRatio(delta, 1000, dt);
            observer->forwardVelocity = engine3d::scaleRatio(
                engine3d::forwardAxis(observer->rotation) - engine3d::forwardAxis(observer->previousRotation),
                1000, dt);
        }
    }
    if (auto* type = game.data.objects.find(MainType::Background, space->backgroundType)) {
        const auto& bg = std::get<types::Background>(type->data);
        engine3d::updateCameraFogParameters(*observer, bg.fogNear ? 0xffffff : 0, bg.fogNear, bg.fogFar);
    }
    if (auto* galaxy = graph.find(cockpit.galaxyCamera.id)) {
        galaxy->position = engine3d::scaleRatio(observer->position, 1, 10);
        galaxy->rotation = observer->rotation;
        auto* type = game.data.objects.find(MainType::Background, space->backgroundType);
        if (type && space->galaxyScene) {
            auto& bg = std::get<types::Background>(type->data);
            auto bodyAt = [&](const auto& layers, int index) {
                return index >= 0 && std::size_t(index) < layers.size() ? game.world.bodyId(layers[index])
                                                                        : 0;
            };
            int stars = bodyAt(bg.stars, space->starsIndex);
            int nebula = bodyAt(bg.nebulae, space->nebulaIndex);
            auto sky = rotation({space->backgroundAlpha, space->backgroundBeta, space->backgroundGamma});
            for (auto* n : space->galaxyScene->instances) {
                if (n->bodyId == stars || n->bodyId == nebula) {
                    n->rotation = sky;
                }
            }
        }
    }
    if (auto* dust = graph.find(cockpit.dustCamera.id)) {
        updateDust(*dust, *space, *observer);
    }
    if (ship && ship->instance && (observer->cameraFlags & engine3d::CameraFlag::Listener)) {
        if (cockpit.viewMode == 1) {
            ship->instance->soundFlags |= audio::SceneSoundFlag::Muted;
        } else {
            ship->instance->soundFlags &= ~audio::SceneSoundFlag::Muted;
        }
    }
}
} // namespace x3fl::presentation

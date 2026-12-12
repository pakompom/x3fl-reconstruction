#include "../client/input.hpp"
#include "../game/data.hpp"
#include "../game/profile.hpp"
#include "../types/dock_flags.hpp"
#include "object_subtypes.hpp"
#include "sector_world.hpp"

#include <algorithm>
#include <cstdlib>

namespace x3fl::sector {
using types::Bullet;
using namespace engine3d;

namespace {

int motionTime(int now, int previous) {
    int d = sub(now, previous);
    return d < 0 || d > 1000 ? 1000 : d;
}

bool energyUser(MainType kind) {
    return kind == MainType::Ship || kind == MainType::Dock || kind == MainType::Factory ||
           kind == MainType::WarpGate;
}

int decay(int value, int step) {
    if (value < 0) {
        return std::min(0, add(value, step));
    }
    return std::max(0, sub(value, step));
}

// O_UpdateBulletPositionRelativeToFiringObject. Linux 0x08104710 | Windows 0x00451430
void positionChargingBullet(SectorObject& shot) {
    auto* source = shot.bulletSource;
    if (!source || !source->instance) {
        return;
    }
    auto& gun = *source->instance;
    auto& instance = *shot.instance;
    instance.position = gun.position + transformByColumns(shot.bullet.localAnchor, gun.rotation);
    shot.instancePosition = shot.worldPosition = instance.worldPosition = instance.position;
    shot.worldRotation = instance.worldRotation = instance.rotation;
}

void connectCamera(SectorObject& object) {
    if (!object.instance || !object.cameraTarget || !object.cameraTarget->instance) {
        return;
    }
    object.instancePosition = object.cameraTarget->instance->position;
    switch (object.cameraConnectMode) {
    case 2:
        object.instancePosition.y = add(object.instancePosition.y, object.cameraDistance);
        break;
    case 3:
        object.instancePosition.z = add(object.instancePosition.z, object.cameraDistance);
        break;
    default:
        object.instancePosition.x = add(object.instancePosition.x, object.cameraDistance);
        break;
    }
    object.instance->position = object.instancePosition;
    if (object.externalCamera) {
        object.externalCamera->position = object.instancePosition;
    }
}
}

// Linux 0x080f13c0 | Windows 0x00443b10
void SectorWorld::update(int now, int duration) {
    setClock(now, duration);
    auto eachSpace = [&](const auto& visit) {
        for (std::size_t i = 0; i < roots_.size();) {
            auto* root = roots_[i];
            if (root->type == MainType::Space && !(root->spaceFlags & SectorObject::SimulationPaused)) {
                visit(*root);
            }
            if (i < roots_.size() && roots_[i] == root) {
                ++i;
            }
        }
    };
    eachSpace([](SectorObject& space) {
        for (auto& list : space.children) {
            for (auto* object : list) {
                auto* instance = object->instance;
                if (!instance) {
                    continue;
                }
                // J3D jobs, cockpit switching and sound mixing all update this same native instance.
                object->instancePosition = instance->position;
                object->worldPosition = instance->worldPosition;
                object->flight.orientation = instance->rotation;
                object->worldRotation = instance->worldRotation;
                object->flight.velocity = instance->velocity;
                object->instanceSize = instance->size;
                object->instanceScale = instance->scale;
                object->alphaOverride = instance->alphaOverride;
                object->instanceFlags = instance->flags;
                object->instanceFlags2 = instance->flags2;
                object->soundFlags = instance->soundFlags;
            }
        }
    });
    if (simulationEnabled) {
        eachSpace([&](SectorObject& space) {
            checkCollisions(space);
            updateCourses(space);
            updateObjects(space);
        });
    }
    eachSpace([&](SectorObject& space) {
        integrateSpace(space);
        updateAttachments(space);
    });
}

// Linux 0x08112400 | Windows 0x0045c810 (camera course)
void SectorWorld::updateCameraCourse(SectorObject& object) {
    auto* target = object.cameraTarget;
    if (target && object.cameraConnectMode) {
        object.flight.desiredSpeed = 0;
    } else if (target && target->instance && object.instance) {
        int range = maxAbs(object.instance->position - target->instance->position);
        int hold = add(target->radius, object.cameraDistance);
        steerTowardPositionXY(object, target->instance->position);
        const auto& remaining = object.flight.rotationRemaining;
        if (engine3d::wrappingAbs(remaining.x) > 1819 || engine3d::wrappingAbs(remaining.y) > 1819) {
            object.flight.desiredSpeed =
                client::CL_MapClampedInputRange(hold, add(hold, 100000), 0, 5000, range);
        } else {
            int maximum = maxSpeed(combat, object, now_);
            object.flight.desiredSpeed =
                range >= hold ? client::CL_MapClampedInputRange(hold, add(hold, 100000), target->flight.speed,
                                                                maximum, range)
                              : client::CL_MapClampedInputRange(target->radius, hold, sub(0, maximum),
                                                                target->flight.speed, range);
        }
    } else if (!target && object.cameraSource) {
        object.cameraTarget = object.cameraSource;
    }
    if (object.externalCamera && object.instance) {
        object.externalCamera->position = object.instance->position;
        object.externalCamera->rotation = object.instance->rotation;
    }
}

// Linux 0x08112400 | Windows 0x0045c810
void SectorWorld::updateCourses(SectorObject& space) {
    int frameDeltaMs = std::min(1000, frameTime_);
    if (auto* player = const_cast<SectorObject*>(combat.player);
        player && player->parent &&
        (player->parent->type == MainType::Dock || player->parent->type == MainType::Factory)) {
        // ORIGINAL_BUG: A docked player regenerates once per active space.
        combat.updateEnergyAndDamage(*player, now_, frameTime_);
    }
    bool missileThreat = false;
    for (auto& list : space.children) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            auto& object = *list[i];
            if (object.flags & SectorObject::PendingRemoval) {
                continue;
            }
            if (object.instance) {
                object.previousPosition = object.instance->position;
            }
            object.previousAngles = object.flight.angles;
            if (object.flags & 0x200) {
                continue;
            }
            if (object.flags & SectorObject::AttachedTransform) {
                if (energyUser(object.type)) {
                    combat.updateEnergyAndDamage(object, now_, frameTime_);
                }
                continue;
            }
            if (object.tractorTarget) {
                applyTractorForce(object, frameDeltaMs);
            }
            if (object.flags2 & SectorObject::AttachedUntilLaunch) {
                continue;
            }
            auto* record = data.objects.find(object.type, object.subtype);
            auto& flightState = object.flight;
            switch (object.type) {
            case MainType::Bullet:
                if (record) {
                    auto& b = std::get<types::Bullet>(record->data);
                    auto& step = record->common.rotationStep;
                    flightState.rotationSpeed = {step[0], step[1], step[2]};
                    if (sub(now_, object.bulletExpires) < 0) {
                        flightState.speed = flightState.desiredSpeed;
                    } else {
                        if ((b.flags & Bullet::Fragmentation) && object.bullet.laser) {
                            weapons.spawnBulletFragments(object, now_);
                        }
                        killObject(object, 4, 0, 0);
                    }
                }
                break;
            case MainType::Sun:
                if (record && bodyId(record->common.body) > 0) {
                    auto& step = record->common.rotationStep;
                    flightState.rotationSpeed = {step[0], step[1], step[2]};
                }
                break;
            case MainType::Dock:
            case MainType::Factory:
            case MainType::WarpGate:
                combat.updateEnergyAndDamage(object, now_, frameTime_);
                break;
            case MainType::Ship:
                combat.updateEnergyAndDamage(object, now_, frameTime_);
                if (!flightState.course) {
                    if (object.flags & SectorObject::Autopilot) {
                        if (!(object.flags2 & 4)) {
                            flightState.desiredSpeed = 0;
                        }
                        object.courseTarget = nullptr;
                    } else if ((!services.activeViewObject || services.activeViewObject() != &object) &&
                               (flightState.rotationSpeed.x || flightState.rotationSpeed.y ||
                                flightState.rotationSpeed.z)) {
                        auto step = rotationSteps(data.objects, object);
                        int rate = mulDiv(add(add(step.x, step.y), step.z), frameDeltaMs, 1000);
                        flightState.rotationSpeed = {
                            decay(flightState.rotationSpeed.x, fixedMul(rate, 31129)),
                            decay(flightState.rotationSpeed.y, fixedMul(rate, 31129)),
                            decay(flightState.rotationSpeed.z, fixedMul(rate, 16384))};
                    }
                    if (flightState.courseStage) {
                        object.flags &= ~0x400u;
                    }
                    flightState.courseStage = 0;
                    object.courseHasTimeout = false;
                    object.courseUpdateTime = now_;
                } else {
                    updateShipCourse(object, space, frameDeltaMs);
                }
                break;
            case MainType::Camera:
                updateCameraCourse(object);
                break;
            case MainType::Missile:
                updateMissileCourse(object, space, missileThreat);
                break;
            default:
                break;
            }
        }
    }
    if (services.missileThreat) {
        services.missileThreat(missileThreat);
    }
    for (auto& list : space.children) {
        for (auto* object : list) {
            approachCommandedSpeed(combat, *object, now_, frameDeltaMs);
        }
    }
}

// Linux 0x0811da90 | Windows 0x00465030
void SectorWorld::updateObjects(SectorObject& space) {
    for (auto& list : space.children) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            auto* object = list[i];
            if (!object->hasDockingFacilities() || (object->flags & SectorObject::PendingRemoval)) {
                continue;
            }
            if (object->type >= MainType::Dock && object->type <= MainType::Ship) {
                updateDockPortGeometry(*object);
            }
            if (object->type == MainType::WarpGate) {
                if (object->subtype != SS_WG_HYPERSPEED || gameEdition() != GameEdition::FL) {
                    animateGate(*object);
                }
                for (auto* ship : object->children[unsigned(MainType::Ship)]) {
                    if (ship->flags & SectorObject::WaitingForLaunch) {
                        launchFromHangar(*ship, *object);
                        // ORIGINAL_BEHAVIOR: A successful launch puts the ship at the end of the space list.
                        // Following its new next link ends this gate's launch pass.
                        if (ship->parent != object) {
                            break;
                        }
                    }
                }
                for (std::size_t n = 0; n < object->gateExpiry.size(); ++n) {
                    if (sub(object->gateExpiry[n], now_) <= 0) {
                        object->gateExpiry[n] = now_;
                        object->gatePassages[n] = nullptr;
                    }
                }
            } else {
                object->dockUpdateTime = now_;
            }
            object->flags &= 0xedffffffu;
        }
    }
    updateSectorVideo(space);
}

// Linux 0x0811b250 | Windows 0x00463000 (projectile motion and visual envelope)
void SectorWorld::integrateBullet(SectorObject& object, int frameDeltaMs) {
    auto* record = data.objects.find(MainType::Bullet, object.subtype);
    if (!record || !object.instance) {
        return;
    }
    const auto& b = std::get<types::Bullet>(record->data);
    auto& shot = object.bullet;
    if (b.flags & Bullet::Beam) {
        weapons.positionBeam(object, now_);
        if (frameDeltaMs) {
            Vec3 delta = object.instancePosition - shot.previousPosition;
            auto rate = [=](int d) {
                return engine3d::wrappingAbs(d) > 536869 ? 0 : wrap(4ll * mulDiv(d, 1000, frameDeltaMs));
            };
            object.flight.velocity = {rate(delta.x), rate(delta.y), rate(delta.z)};
            shot.previousPosition = object.instancePosition;
        }
        return;
    }
    int left = sub(object.bulletExpires, now_);
    auto baseSize = [&] {
        auto* model = data.bodies.load(bodyId(record->common.body));
        return model && !model->meshes.empty() ? model->meshes.front().baseSize : object.instanceSize;
    };
    if (b.flags & Bullet::Charged) {
        if ((shot.flags & BulletState::ChargingAtMuzzle) && sub(now_, shot.chargeDeadline) < 0) {
            positionChargingBullet(object);
            shot.flags &= ~BulletState::ChargingAtMuzzle;
            int growth = mulDiv(wrap(std::int64_t(b.chargedSizeMultiplier) * kFixedOne),
                                sub(add(now_, b.chargeTime), shot.chargeDeadline), b.chargeTime);
            int base = baseSize();
            object.instanceSize = add(base, fixedMul(base, growth));
            return;
        }
        shot.flags |= BulletState::ChargeReleased;
    } else if (b.flags & Bullet::Zigzag) {
        weapons.updateArcGeometry(object);
        return;
    } else if (b.flags & Bullet::Area) {
        int t = fixedDiv(sub(b.lifetime, left), b.lifetime);
        object.instanceSize = add(100, fixedMul(t, fixedMul(t, combat.projectileRange(object))));
        object.alphaOverride = client::CL_MapClampedInputRange(0, b.lifetime, 1, 255, left);
        object.radius = fixedMul(object.instanceSize, shot.longitudinalScale);
        return;
    } else {
        object.instanceSize =
            std::min(add(object.instanceSize, mulDiv(object.flight.speed, frameDeltaMs, 2000)), baseSize());
    }
    if (left < b.lifetime / 3) {
        object.alphaOverride = client::CL_MapClampedInputRange(0, b.lifetime / 3, 1, 255, left);
    }
    object.radius = std::max(object.instanceSize, mulDiv(object.flight.speed, frameDeltaMs, 1700));
}

// Linux 0x0811b250 | Windows 0x00463000
void SectorWorld::integrateSpace(SectorObject& space) {
    bool updateFollowers = false;
    int spaceDelta = motionTime(now_, space.flight.lastUpdateTime);
    if (space.backgroundRotationRate) {
        int period = fixedDiv(1000, space.backgroundRotationRate);
        if (period) {
            space.backgroundRotationTime =
                std::int64_t(add(space.backgroundRotationTime, spaceDelta)) % period;
            space.backgroundGamma = mulDiv(space.backgroundRotationRate, space.backgroundRotationTime, 1000);
        }
    }
    for (auto& list : space.children) {
        for (auto* object : list) {
            if (object->flags & SectorObject::PendingRemoval) {
                continue;
            }
            if (object->type == MainType::Camera && object->cameraTarget && object->cameraConnectMode) {
                updateFollowers = true;
            }
            if (!object->instance || ((object->flags2 & SectorObject::AttachedUntilLaunch) &&
                                      !(object->flags & SectorObject::AttachedTransform))) {
                continue;
            }
            int frameDeltaMs = motionTime(now_, object->flight.lastUpdateTime);
            int previousSpeed = object->flight.previousSpeed;
            auto previousRates = object->flight.previousRotationSpeed;
            integrateKinematics(data.objects, *object, now_, flight, clientDataFlags);
            if (object->type == MainType::Bullet) {
                integrateBullet(*object, frameDeltaMs);
            }
            if (object->type == MainType::Ship) {
                updateTurretAimAndModels(*object);
            }
            if (object->type == MainType::Ship && object->flight.course == ClearHangar &&
                object->courseTarget && object->courseTarget->type == MainType::Ship &&
                object->dockPortIndex >= 0) {
                updateFollowers = true;
            }
            syncLocalTransform(*object);
            if (mode) {
                if (services.movingEffects) {
                    services.movingEffects(*object);
                }
                auto* entry = data.objects.find(object->type, object->subtype);
                int volume = 0;
                if (entry) {
                    if (auto* b = std::get_if<types::Bullet>(&entry->data)) {
                        volume = b->soundVolumeMax;
                        if ((b->flags & Bullet::Beam) && object->alphaOverride < 255) {
                            volume = mulDiv(volume, object->alphaOverride, 255);
                        }
                    } else if (auto* s = std::get_if<types::Ship>(&entry->data)) {
                        int top = tunedTopSpeed(data.objects, *object);
                        updateShipEngines(*object, top, frameDeltaMs, previousSpeed, previousRates);
                        volume = client::CL_MapClampedInputRange(0, top, s->soundVolumeMin, s->soundVolumeMax,
                                                                 maxAbs(object->flight.velocity));
                    } else if (auto* s = std::get_if<types::Factory>(&entry->data)) {
                        volume = s->soundVolume;
                    } else if (auto* s = std::get_if<types::Dock>(&entry->data)) {
                        volume = s->soundVolume;
                    } else if (auto* m = std::get_if<types::Missile>(&entry->data);
                               m && object->isFlyingMissile()) {
                        volume = m->soundVolumeMax;
                    }
                }
                object->instance->soundVolume = volume;
            }
        }
    }
    space.flight.lastUpdateTime = now_;
    if (!updateFollowers) {
        return;
    }
    for (auto* camera : space.children[unsigned(MainType::Camera)]) {
        if (!(camera->flags & SectorObject::PendingRemoval) && camera->cameraConnectMode) {
            connectCamera(*camera);
        }
    }
    for (auto* ship : space.children[unsigned(MainType::Ship)]) {
        auto* carrier = ship->courseTarget;
        if ((ship->flags & SectorObject::PendingRemoval) || ship->flight.course != ClearHangar || !carrier ||
            carrier->type != MainType::Ship || ship->dockPortIndex < 0 ||
            std::size_t(ship->dockPortIndex) >= carrier->dockPorts.size()) {
            continue;
        }
        auto* ports = data.scenes.dockPorts(carrier->type, carrier->subtype);
        if (!ports || unsigned(ship->dockPortIndex) >= ports->animatedDummies.size()) {
            continue;
        }
        auto index = ports->animatedDummies[ship->dockPortIndex];
        if (index >= data.objects.dummies[0].size() ||
            !(data.objects.dummies[0][index].flags & types::DockPortFlag::QuickLaunch)) {
            continue;
        }
        if (ship->instance && carrier->instance) {
            ship->instancePosition = ship->instance->position =
                ship->instance->position +
                scaleRatio(carrier->flight.glide + carrier->instance->velocity, spaceDelta, 1000);
        }
    }
}

// Linux 0x08111f80 | Windows 0x0045c3b0
void SectorWorld::updateAttachments(SectorObject& space) {
    for (auto& list : space.children) {
        for (auto* object : list) {
            if (object->flags & SectorObject::PendingRemoval) {
                continue;
            }
            if (object->flags2 & SectorObject::AttachedUntilLaunch) {
                auto* parent = object->creationParent;
                if (parent && parent->instance && object->instance) {
                    auto& carrier = *parent->instance;
                    auto& child = *object->instance;
                    multiply(object->launchRelativeRotation, carrier.rotation, child.rotation);
                    child.position = carrier.position +
                                     transformByColumns(object->launchRelativePosition, carrier.rotation);
                    object->instancePosition = child.position;
                    object->flight.orientation = child.rotation;
                    if (sub(now_, object->launchReleaseTime) >= 0) {
                        if (object->type == MainType::Ship) {
                            setFlightMode(data.objects, *object, 4, true, true);
                        }
                        object->flight.glide = parent->flight.glide + carrier.velocity;
                        object->flight.speed = maxSpeed(combat, *object, now_) / 2;
                        child.velocity = object->flight.velocity =
                            scale(engine3d::forwardAxis(flightOrientation(*object)), object->flight.speed);
                        object->creationParent = nullptr;
                        object->launchReleaseTime = 0;
                        object->flight.lastUpdateTime = now_;
                    }
                    object->flight.angles = toEuler(child.rotation);
                }
                if (!object->creationParent) {
                    object->flags &= ~1u;
                    object->flags2 &= ~SectorObject::AttachedUntilLaunch;
                    if (object->eventObjectId) {
                        queueStory(object->eventObjectId, "MakeBreak", {});
                    }
                }
            }
            if ((object->flags & SectorObject::AttachedTransform) && object->attachmentOwner &&
                object->attachmentOwner->instance && object->attachedInstance && object->instance) {
                auto& parent = *object->attachmentOwner->instance;
                auto& mount = *object->attachedInstance;
                auto& child = *object->instance;
                // ORIGINAL_BEHAVIOR: The attachment pass writes local transforms. World-space queries
                // still see the prior transform until the scene graph updates.
                object->instancePosition = child.position =
                    parent.position + transformByColumns(mount.position, parent.rotation);
                multiply(mount.rotation, parent.rotation, child.rotation);
                object->flight.orientation = child.rotation;
                object->flight.velocity = child.velocity =
                    parent.velocity + transformByColumns(mount.velocity, parent.rotation);
                auto angles = object->flight.angles = toEuler(child.rotation);
                object->flight.rotationSpeed = {};
                object->flight.rotationRemaining = {angles.alpha, angles.beta, angles.gamma};
            }
            if ((object->flags2 & 4) && object->instance &&
                std::none_of(object->instance->children.begin(), object->instance->children.end(),
                             [](auto* child) { return JobFlag::running(child->jobFlags); })) {
                stopTask(*object, 1);
                markForRemoval(*object);
            }
        }
    }
}
} // namespace x3fl::sector

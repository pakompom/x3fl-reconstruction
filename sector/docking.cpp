#include "../client/input.hpp"
#include "../engine3d/scene_flags.hpp"
#include "../game_data.hpp"
#include "../types/dock_flags.hpp"
#include "../types/type_queries.hpp"
#include "object_subtypes.hpp"
#include "sector_world.hpp"

#include <algorithm>
#include <limits>

namespace x3fl::sector {
namespace DockPortFlag = types::DockPortFlag;
using namespace engine3d;

const types::Dummy* SectorWorld::dockDefinition(const SectorObject& owner, int port) const {
    const auto* ports = data.scenes.dockPorts(owner.type, owner.subtype);
    if (!ports || port < 0 || std::size_t(port) >= ports->animatedDummies.size() ||
        std::size_t(port) >= owner.dockPorts.size()) {
        return nullptr;
    }
    auto index = ports->animatedDummies[port];
    return index < data.objects.dummies[0].size() ? &data.objects.dummies[0][index] : nullptr;
}

// O_GetDockPortPosByShipType. Linux 0x08111340 | Windows inlined in IC_CollectScannerContacts at 0x00424d2d
SceneInstance* SectorWorld::dockNodeForShipType(const SectorObject& owner, int port, int shipSubtype,
                                                int path) const {
    const auto* type = data.objects.find(MainType::Ship, shipSubtype);
    return type ? dockNode(owner, port, type->common.groupSubType, path) : nullptr;
}

// Linux 0x08111980 | Windows 0x0045bee0
void SectorWorld::startDockAnimation(SectorObject& owner, int index, int shipClass, int mode) {
    auto* def = dockDefinition(owner, index);
    if (!def) {
        return;
    }
    auto& port = owner.dockPorts[index];
    if (port.animatedCount <= 0) {
        return;
    }
    auto* node = dockNode(owner, index, shipClass);
    auto& range = def->animationRanges;
    bool running = true;
    bool open = false;
    int first = 0;
    int last = 1;
    if (def->flags & DockPortFlag::QuickLaunch) {
        switch (mode) {
        case 0:
            first = range[1].first;
            last = range[1].second;
            open = true;
            break;
        case 1:
            first = range[1].second;
            last = range[1].first;
            break;
        case 2:
            first = range[2].first;
            last = range[2].second;
            open = true;
            running = false;
            break;
        case 3:
            first = range[0].first;
            last = range[0].second;
            running = false;
            break;
        }
    } else {
        bool alternate = !(def->flags & DockPortFlag::Hangar) && node != port.path[0];
        int end = range[alternate ? 3 : 1].second;
        switch (mode) {
        case 0:
            first = end;
            last = range[0].first;
            break;
        case 1:
            first = range[0].first;
            last = end;
            open = true;
            break;
        case 2:
            first = range[0].first;
            last = range[0].second;
            running = false;
            break;
        case 3:
            first = range[alternate ? 4 : 2].first;
            last = range[alternate ? 4 : 2].second;
            open = true;
            running = false;
            break;
        }
    }
    if (open) {
        port.flags |= DockPort::Open;
    } else {
        port.flags &= ~DockPort::Open;
    }
    for (int i = 0; i < std::min<int>(port.animatedCount, port.animated.size()); ++i) {
        if (auto* instance = port.animated[i]; instance && instance->cut) {
            data.graph.jobs.start(*instance, *instance->cut, instance->pathIndex, first, last, running);
        }
    }
}

// O_SetShipAtDockPort. Linux 0x08110960 | Windows 0x0045b300
bool SectorWorld::setShipAtDockPort(SectorObject& owner, int index, SectorObject* ship, unsigned flags) {
    auto* def = dockDefinition(owner, index);
    if (!def || (ship && ship->type != MainType::Ship) || (def->flags & DockPortFlag::QuickLaunch)) {
        return false;
    }
    auto& port = owner.dockPorts[index];
    const auto paths = std::span(port.path).first(std::clamp(port.pathCount, 0, int(port.path.size())));
    if (def->flags & DockPortFlag::Hangar) {
        if (ship && ship->instance) {
            int best = 0x7ffffff;
            SceneInstance* closest = nullptr;
            for (auto* instance : paths) {
                if (instance) {
                    int d = distance(ship->instance->position, instance->worldPosition);
                    if (d < best) {
                        best = d;
                        closest = instance;
                    }
                }
            }
            if (closest) {
                auto& node = *ship->instance;
                ship->instancePosition = ship->worldPosition = node.position = node.worldPosition =
                    closest->worldPosition;
                ship->flight.orientation = ship->worldRotation = node.rotation = node.worldRotation =
                    closest->worldRotation;
            }
        }
        return true;
    }
    for (auto* instance : paths) {
        if (instance) {
            auto children = instance->children;
            for (auto* c : children) {
                if (!(c->cutFlags & 146)) {
                    data.graph.destroy(*c);
                } else if (c->cutFlags & 0x80) {
                    data.graph.detachFromParent(*c);
                }
            }
        }
    }
    auto* type = ship ? data.objects.find(MainType::Ship, ship->subtype) : nullptr;
    int shipClass = type ? type->common.groupSubType : int(types::ShipClass::M5);
    if (flags & 0x100) {
        startDockAnimation(owner, index, shipClass, flags & 255);
    }
    if (!ship || !ship->instance || !type) {
        return true;
    }
    auto* portNode = dockNode(owner, index, shipClass);
    if (!portNode) {
        return true;
    }
    auto pos = absolutePosition(*portNode);
    auto basis = absoluteRotation(*portNode);
    bool preview = (flags & 0x20000) != 0;
    SceneInstance* node = ship->instance;
    if (preview) {
        node = data.graph.createInstance();
        if (!node) {
            return true;
        }
        data.graph.setBody(*node, bodyId(type->common.body));
        data.graph.makeCollisionBox(*node, 0);
        // ORIGINAL_BEHAVIOR: The dock displays the stock TShips cut, even when the live ship uses another cut.
        if (!buildObjectCutScene(types::sceneId(data.objects, {MainType::Ship, ship->subtype}), node,
                                 nullptr)) {
            return true;
        }
    }
    if (flags & 0x10000) {
        const auto shipPosition = ship->instance->position;
        const auto shipRotation = ship->instance->rotation;
        node->worldPosition = preview ? pos : shipPosition;
        node->worldRotation = preview ? basis : shipRotation;
        node->position = transformByRows(shipPosition - pos, basis);
        multiplyTransposed(shipRotation, basis, node->rotation);
    } else if (!preview) {
        node->worldPosition = pos;
        node->worldRotation = basis;
        node->position = {};
        setIdentity(node->rotation);
    }
    node->cutFlags |= 0x80;
    if (!preview) {
        ship->instancePosition = node->position;
        ship->flight.orientation = node->rotation;
        ship->worldPosition = node->worldPosition;
        ship->worldRotation = node->worldRotation;
        // ORIGINAL_BEHAVIOR: The astronaut receives the docking transform but stays outside the dock node's children.
        if (ship->subtype == SS_SH_ASTRON) {
            return true;
        }
    }
    data.graph.attach(*node, *portNode);
    if (!preview) {
        for (auto* child : node->children) {
            if (child->flags2 & 1) {
                data.graph.setScale(*child, {kFixedOne, kFixedOne, 655});
                setInvisible(*child, true);
            } else if (child->flags & engine3d::InstanceFlag::RollTowardCamera) {
                data.graph.setSize(*child, 655);
            }
        }
    }
    return true;
}

// Linux 0x080fe580 | Windows 0x0044ccb0
int SectorWorld::startInHangar(SectorObject& ship, SectorObject& owner, int index) {
    if (&ship == &owner || !ship.instance || !owner.instance) {
        return -1;
    }
    auto* space = owner.parent;
    if (ship.type == MainType::Ship) {
        ship.dockPortIndex = index;
        setFlightMode(data.objects, ship, 0, true);
    }
    bool gate = owner.type == MainType::WarpGate;
    if (gate && !isCapitalShip(ship, data.objects)) {
        std::array<int, 7> slots{};
        int count = 0;
        for (int i = 0; i < 6 + int(&ship == combat.player); ++i) {
            if (!owner.gatePassages[i] || sub(owner.gateExpiry[i], now_) <= 0) {
                slots[count++] = i;
            }
        }
        if (!count) {
            return 0;
        }
        int slot = slots[randomInteger(count)];
        owner.gatePassages[slot] = &ship;
        owner.gateExpiry[slot] = add(now_, 20000);
    }
    leaveSpace(ship);
    linkLoadedObject(ship, &owner);
    if (gate && ship.parent == &owner) {
        auto& list = owner.children[unsigned(ship.type)];
        std::rotate(list.begin(), list.end() - 1, list.end());
    }
    ship.flags &= ~SectorObject::WaitingForLaunch;
    if (owner.type < MainType::Dock || owner.type > MainType::Ship) {
        ship.flags |= SectorObject::WaitingForLaunch;
        return 1;
    }
    if (!space || space->type != MainType::Space) {
        return -1;
    }
    auto& flightState = ship.flight;
    if (index >= 0) {
        auto* def = dockDefinition(owner, index);
        auto* shipType = data.objects.find(ship.type, ship.subtype);
        auto* node = shipType ? dockNode(owner, index, shipType->common.groupSubType) : nullptr;
        if (!def || !node) {
            return -1;
        }
        auto attached = ship.instance->parent != nullptr;
        if (!(def->flags & DockPortFlag::QuickLaunch)) {
            setShipAtDockPort(owner, index, nullptr, 0x100);
            if (ship.flags & SectorObject::PlayerObject) {
                owner.dockPorts[index].guideUntil = add(now_, 10000);
            }
        } else {
            attached = false;
        }
        auto basis = absoluteRotation(*node);
        auto pos = absolutePosition(*node);
        if (attached) {
            ship.instancePosition = pos + transformByColumns(ship.instancePosition, basis);
            multiply(flightState.orientation, basis, flightState.orientation);
        } else {
            ship.instancePosition = pos;
            flightState.orientation = basis;
        }
        flightState.desiredSpeed = 0;
        flightState.speed = 0;
        flightState.glide = owner.flight.glide;
        flightState.rotationSpeed = {};
        flightState.angles = toEuler(flightState.orientation);
        startInSpace(ship, *space);
        ship.courseUpdateTime = now_;
        ship.flags &= ~4u;
        auto up = scale(flightState.orientation.axis(1), 10000);
        auto thrust = scale(scale(flightState.orientation.axis(2), 10000), 2500000);
        if (def->flags & DockPortFlag::UndockDown) {
            flightState.glide = flightState.glide - up;
        }
        if (def->flags & DockPortFlag::UndockBack) {
            flightState.glide.y = sub(flightState.glide.y, 100000);
            flightState.glide = flightState.glide - thrust;
        }
        if (def->flags & DockPortFlag::ForwardPush) {
            flightState.glide.y = add(flightState.glide.y, 100000);
            flightState.glide = flightState.glide + thrust + owner.flight.glide + owner.flight.velocity;
        }
        return 2;
    }
    flightState.desiredSpeed = 0;
    flightState.speed = 0;
    flightState.glide = owner.flight.glide;
    auto it = std::ranges::find_if(owner.instance->children, [](auto* n) { return n->bodyId == 19030; });
    if (it == owner.instance->children.end()) {
        ship.instancePosition = owner.instancePosition;
        setIdentity(flightState.orientation);
        findClearPosition(ship, &owner);
    } else {
        auto* exit = *it;
        flightState.orientation = absoluteRotation(*exit);
        int z = add(randomInteger(1000000), 500000);
        int y = sub(randomInteger(1000000), 500000);
        int x = sub(randomInteger(1000000), 500000);
        findSafePosition(ship,
                         absolutePosition(*exit) + transformByColumns({x, y, z}, flightState.orientation));
    }
    flightState.angles = toEuler(flightState.orientation);
    startInSpace(ship, *space);
    ship.courseUpdateTime = now_;
    ship.flags &= ~4u;
    return 2;
}

// Linux 0x080fee70 | Windows 0x0044d3b0
void SectorWorld::launchFromHangar(SectorObject& ship, SectorObject& owner) {
    if (!owner.parent || owner.parent->type != MainType::Space || !ship.instance || !owner.instance) {
        return;
    }
    bool gate = owner.type == MainType::WarpGate;
    bool capital = isCapitalShip(ship, data.objects);
    owner.dockUpdateTime = add(now_, gate ? 10000
                                          : client::CL_MapClampedInputRange(
                                                0, 17760, 20000, 10000, tunedTopSpeed(data.objects, ship)));
    auto& flightState = ship.flight;
    flightState.course = Stopped;
    if (ship.type == MainType::Ship) {
        setFlightMode(data.objects, ship, 0, true);
    }
    if (gate) {
        Vec3 p{0, 11100, fixedMul(owner.dockPosition.z, owner.radius)};
        if (!capital) {
            auto slot = std::ranges::find(owner.gatePassages, &ship);
            if (slot == owner.gatePassages.end()) {
                return;
            }
            auto angle = Angle(int(double(slot - owner.gatePassages.begin() - 3) * 15.0 / 360.0 * kFixedOne));
            p = scale({fixedMul(sine(angle), owner.dockPosition.y),
                       sub(0, fixedMul(cosine(angle), owner.dockPosition.y)), owner.dockPosition.z},
                      owner.radius);
        }
        p.z = sub(p.z, ship.radius);
        ship.instancePosition = owner.instancePosition + transformByColumns(p, owner.flight.orientation);
        Basis reverse{};
        fromEuler(reverse, {32768, 0, 0});
        multiply(reverse, owner.flight.orientation, flightState.orientation);
        flightState.angles = toEuler(flightState.orientation);
        flightState.course = WarpIn;
        flightState.courseStage = 1;
        ship.courseStageTime = add(now_, 900);
        ship.coursePosition = ship.instancePosition;
        ship.flags |= 0x400;
        ship.instancePosition = ship.instancePosition + scale(owner.flight.orientation.axis(2), 1348650);
        ship.courseTarget = &owner;
    } else {
        ship.instancePosition =
            owner.instancePosition +
            scale(transformByColumns(owner.dockPosition, owner.flight.orientation), owner.radius);
        flightState.angles = owner.flight.angles;
        if (owner.dockingApproach.z <= owner.dockPosition.z) {
            flightState.angles.alpha = Angle(flightState.angles.alpha + 32768u);
            flightState.angles.beta = sub(0, flightState.angles.beta);
        }
        fromEuler(flightState.orientation, flightState.angles);
        ship.instancePosition = ship.instancePosition +
                                transformByColumns({0, 0, wrap(2ll * ship.radius)}, flightState.orientation);
    }
    if (gate) {
        flightState.desiredSpeed = 20000;
        flightState.speed = capital ? 60000 : 120000;
    } else if (owner.type == MainType::Ship &&
               dot(flightState.orientation.axis(2), owner.flight.orientation.axis(2)) > 52428) {
        flightState.speed = owner.flight.speed;
        flightState.desiredSpeed = add(flightState.speed, 20000);
    } else {
        flightState.speed = 6666;
        flightState.desiredSpeed = 20000;
    }
    flightState.desiredSpeed = std::min(flightState.desiredSpeed, maxSpeed(combat, ship, now_));
    startInSpace(ship, *owner.parent);
    ship.courseUpdateTime = now_;
    ship.flags &= ~SectorObject::WaitingForLaunch;
    if ((ship.flags & SectorObject::PlayerObject) && (capital || !gate)) {
        for (auto* other : owner.parent->children[unsigned(MainType::Ship)]) {
            if (other == &ship || other->flight.course == EnterContainer || isBigShip(*other, data.objects)) {
                continue;
            }
            if (skipsDockingApproach(*other, data.objects)) {
                continue;
            }
            auto d = other->instancePosition - ship.instancePosition;
            if (maxAbs64(d) < wrap(2ll * add(ship.radius, other->radius))) {
                findClearPosition(*other, &owner);
            }
        }
    }
    stopTask(ship, 1);
    ship.flags &= ~4u;
}

namespace {
// O_AddWarpGateLightRing. Linux 0x08108430 | Windows 0x004545c0
void addWarpGateLightRing(SceneGraph& graph, SectorObject& gate, std::int16_t index, int body) {
    bool narrow = gate.subtype >= SS_WG_T_NORTH && gate.subtype <= SS_WG_T_EAST;
    int x = narrow ? 5570 : 45875;
    int y = narrow ? 9830 : 13107;
    int z = 63569 - 18162 * int(index);
    for (int lamp = 0; lamp < 4; ++lamp) {
        auto* light = graph.createInstance();
        if (!light) {
            continue;
        }
        // ORIGINAL_BEHAVIOR: A missing lamp mesh still occupies its slot in the ring.
        graph.setBody(*light, body);
        light->flags |= engine3d::InstanceFlag::UseCameraRotation;
        light->position = scale({lamp < 2 ? -x : x, lamp % 2 ? y : -y, z}, gate.radius);
        graph.setSize(*light, 15000);
        graph.attach(*light, *gate.instance);
        light->cutFlags |= 2;
        light->cutIndex = std::int16_t(index + 1);
    }
}
}

// O_AnimateWarpGateLights. Linux 0x08108570 | Windows 0x004546e0
void SectorWorld::animateGate(SectorObject& gate) {
    auto* root = gate.instance;
    if (!root) {
        return;
    }
    int count = int(std::ranges::count_if(root->children, [](auto* n) { return n->cutFlags & 2; })) / 4;
    int left = sub(gate.dockUpdateTime, now_);
    bool departing = (gate.flags & SectorObject::GateDeparture) && left < 0;
    bool arriving = left > 0 && left <= 39999;
    bool steady = !departing && !arriving;
    if (steady) {
        gate.gateLightStep = -1;
    }
    if (steady && !(gate.flags & SectorObject::ShipInApproach)) {
        if (count && sub(now_, gate.gateLightNext) >= 0) {
            gate.gateLightNext = add(gate.gateLightNext, 150);
            for (int i = 0; i < 4; ++i) {
                SceneInstance* last = nullptr;
                for (auto* instance : root->children) {
                    if ((instance->cutFlags & 2) && (!last || instance->cutIndex > last->cutIndex)) {
                        last = instance;
                    }
                }
                if (last) {
                    data.graph.destroy(*last);
                }
            }
        }
        return;
    }
    if (count < 8) {
        if (count && sub(now_, gate.gateLightNext) < 0) {
            return;
        }
        addWarpGateLightRing(data.graph, gate, std::int16_t(count), arriving ? 30 : 200);
        gate.gateLightNext = add(count ? gate.gateLightNext : now_, 150);
        if (!count && departing) {
            root->flags |= 0x200000;
            gate.instanceFlags = root->flags;
        }
        return;
    }
    if (!steady && gate.gateLightStep < 0) {
        gate.gateLightStep = departing ? 6 : 1;
        gate.gateLightNext = add(now_, 150);
    } else if (sub(now_, gate.gateLightNext) >= 0) {
        int steps = add(sub(now_, gate.gateLightNext) / 150, 1);
        gate.gateLightNext = add(gate.gateLightNext, wrap(150ll * steps));
        if (!steady) {
            gate.gateLightStep = (gate.gateLightStep + (departing ? -steps : steps)) & 7;
        }
    }
    for (auto* instance : root->children) {
        if (instance->cutFlags & 2) {
            int ring = instance->cutIndex - 1;
            int step = gate.gateLightStep;
            int intensity = 1;
            int body = 200;
            if (!steady) {
                if (ring == step) {
                    intensity = 3;
                } else if (ring == ((step + (departing ? 1 : 7)) & 7)) {
                    intensity = add(wrap(2ll * sub(gate.gateLightNext, now_)), 150);
                } else if (ring == ((step + (departing ? 7 : 1)) & 7)) {
                    intensity = add(wrap(2ll * sub(now_, gate.gateLightNext)), 450);
                }
                if (ring == step || ring == ((step + 1) & 7) || ring == ((step + 7) & 7)) {
                    body = departing ? 214 : 30;
                }
            }
            if (instance->bodyId != body) {
                data.graph.setBody(*instance, body);
            }
            int size = body == 200 ? 15000 : ring == step ? 45000 : mulDiv(intensity, 15000, 150);
            data.graph.setSize(*instance, size);
        }
    }
}
} // namespace x3fl::sector

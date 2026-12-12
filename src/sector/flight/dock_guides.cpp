#include "engine3d/scene/scene_flags.hpp"
#include "game/data.hpp"
#include "sector/sector_world.hpp"
#include "types/dock_flags.hpp"

#include <algorithm>

namespace x3fl::sector {
namespace DockPortFlag = types::DockPortFlag;
using namespace engine3d;

namespace {
struct GuideDimensions {
    int tunnel;
    int lamp;
    int depthStep;
    int lateral;
    int depth;
    int lateralStep;
};

GuideDimensions dimensions(int flags) {
    if (flags & DockPortFlag::Hangar) {
        return {25000, 2000, 50000, 40000, 20000, 5000};
    }
    if (flags & DockPortFlag::HugeShip) {
        return {250000, 10000, 150000, 200000, 5000, 1000};
    }
    return {25000, 2000, 50000, 15000, 5000, 1000};
}

void row(Basis& b, unsigned i, Vec3 p) {
    b.rows[i] = {p.x, p.y, p.z, 0};
}

// O_AddDockPortBodyInstance. Linux 0x08108b70 | Windows 0x00454c00
SceneInstance* addMarker(SceneGraph& graph, SceneInstance& parent, int body, int rowIndex, Vec3 direction,
                         int size, int side, int lateral, int depth, bool tunnel) {
    auto* instance = graph.createInstance();
    if (!instance) {
        return nullptr;
    }
    graph.setBody(*instance, body);
    graph.setSize(*instance, size);
    if (tunnel) {
        instance->cutFlags |= 16;
    } else {
        instance->cutFlags |= 2;
        instance->flags |= engine3d::InstanceFlag::UseCameraRotation;
    }
    instance->position = {wrap(std::int64_t(lateral) * side), fixedMul(depth, direction.y),
                          fixedMul(depth, direction.z)};
    instance->rotation.rows = {{{kFixedOne, 0, 0, 0},
                                {0, sub(0, direction.z), direction.y, 0},
                                {sub(0, direction.x), sub(0, direction.y), sub(0, direction.z), 0}}};
    graph.attach(*instance, parent);
    instance->cutIndex = std::int16_t(rowIndex);
    return instance;
}

void removeMarkers(SceneGraph& graph, SceneInstance& parent, int flag, int index = -1) {
    auto children = parent.children;
    for (auto* instance : children) {
        if ((instance->cutFlags & flag) && (index < 0 || instance->cutIndex == index)) {
            graph.destroy(*instance);
        }
    }
}

// O_UpdateDockPortGeometry. Linux 0x08108cf0 | Windows 0x00454d70 (curved manual-docking guide)
void buildTunnel(SceneGraph& graph, SectorObject& owner, SceneInstance& parent, const SectorObject& player,
                 Vec3 direction, int size, int tunnelBody, int range) {
    if (!player.instance || !owner.instance) {
        return;
    }
    Vec3 origin = absolutePosition(parent);
    Basis basis = absoluteRotation(parent);
    auto playerPos = transformByRows(player.instance->position - origin, basis);
    auto stationPos = transformByRows(owner.instance->position - origin, basis);
    int separation = distance(stationPos, playerPos);
    SceneInstance* previous = nullptr;
    for (int i = 0; i < 100; ++i) {
        int rangeFromStation = previous ? distance(stationPos, previous->position) : 0;
        if (previous && rangeFromStation > range) {
            break;
        }
        auto* instance = addMarker(graph, parent, tunnelBody, i, direction, size, 0, 0, 0, true);
        if (!instance) {
            break;
        }
        if (previous) {
            bool outside = rangeFromStation > owner.radius;
            if (outside) {
                // ORIGINAL_BEHAVIOR: The already allocated segment remains at its initial pose when the player is inside the station radius.
                if (owner.radius > separation) {
                    break;
                }
                Vec3 look = normalize(previous->position - playerPos);
                auto right = previous->rotation.axis(0);
                auto up = previous->rotation.axis(1);
                if (dot(look, up) > 39320) {
                    up = cross(look, right);
                } else {
                    right = cross(up, look);
                }
                Basis target{};
                row(target, 0, right);
                row(target, 1, up);
                row(target, 2, look);
                orthonormalizeRows(target);
                Basis relative{};
                multiplyTransposed(target, previous->rotation, relative);
                auto turn = rotationDifference(relative);
                if (turn.angle <= 65) {
                    instance->rotation = target;
                } else {
                    multiply(axisRotation(turn.axis, std::min(turn.angle, 5461)), previous->rotation,
                             instance->rotation);
                }
            }
            instance->position = previous->position - scale(instance->rotation.axis(2), 50000);
            if (outside && distance(playerPos, instance->position) <= add(player.radius, 49999)) {
                graph.destroy(*instance);
                break;
            }
        }
        previous = instance;
    }
    Basis quarterTurn{};
    fromEuler(quarterTurn, {0x4000, 0, 0});
    for (auto* instance : parent.children) {
        if (instance->cutFlags & 16) {
            multiply(quarterTurn, instance->rotation, instance->rotation);
        }
    }
}

// O_UpdateDockPortGeometry. Linux 0x08108cf0 | Windows 0x00454d70 (six-row running light pattern)
void pulseLamps(SceneGraph& graph, SceneInstance& parent, DockPort& port, int now, int body, int size,
                int direction) {
    int elapsed = sub(now, port.updateTime);
    if (elapsed >= 0) {
        int ticks = elapsed / 200 + 1;
        port.updateTime = add(port.updateTime, wrap(200LL * ticks));
        if (direction) {
            port.stage = (port.stage + direction * (ticks % 6) + 6) % 6;
        }
    }
    for (auto* instance : parent.children) {
        if (instance->cutFlags & 2) {
            if (instance->bodyId != body) {
                graph.setBody(*instance, body);
            }
            int value = size;
            if (direction) {
                int phase = instance->cutIndex % 6;
                if (phase == port.stage) {
                    value = fixedMul(229376, size);
                } else {
                    int t = 0;
                    if (phase == (port.stage + 6 - direction) % 6) {
                        t = sub(port.updateTime, now);
                    }
                    if (phase == (port.stage + 6 + direction) % 6) {
                        t = add(sub(now, port.updateTime), 200);
                    }
                    if (t) {
                        value = mulDiv(add(fixedMul(163840, t), 200), size, 200);
                    }
                }
            }
            graph.setSize(*instance, value);
        }
    }
}
}

// O_UpdateDockPortGeometry. Linux 0x08108cf0 | Windows 0x00454d70
void SectorWorld::updateDockPortGeometry(SectorObject& owner) {
    if (owner.type == MainType::Ship) {
        auto* row = data.objects.find(owner.type, owner.subtype);
        if (row && row->common.groupSubType == int(types::ShipClass::TM)) {
            return;
        }
    }
    for (int index = 0; unsigned(index) < owner.dockPorts.size(); ++index) {
        auto* def = dockDefinition(owner, index);
        if (!def) {
            continue;
        }
        auto& port = owner.dockPorts[index];
        if (def->flags & DockPortFlag::Hangar) {
            int state = port.flags & (DockPort::ShipEntering | DockPort::Open);
            if (state == DockPort::ShipEntering || state == DockPort::Open) {
                startDockAnimation(owner, index, 0, int(state == DockPort::ShipEntering));
            }
        }
        auto* node = dockNode(owner, index, -1);
        if (node && (def->flags & DockPortFlag::Hangar)) {
            node = node->parent;
        }
        if (!node) {
            continue;
        }
        node->flags |= 0x200000;
        auto dims = dimensions(def->flags);
        int lamps = 0, tunnels = 0;
        for (auto* instance : node->children) {
            lamps += bool(instance->cutFlags & 2);
            tunnels += bool(instance->cutFlags & 16);
        }
        int rows = lamps / 2;
        bool playerGuidance = port.flags & DockPort::PlayerEntering;
        bool departure =
            !playerGuidance && ((port.flags & DockPort::PlayerDeparting) || sub(port.guideUntil, now_) > 0);
        bool removeTunnel = !(port.flags & DockPort::ShowDockingTunnel);
        if (!playerGuidance && !departure && !(port.flags & DockPort::PlayerApproaching)) {
            if (rows > 0 && sub(now_, port.updateTime) >= 0) {
                int outer = -1;
                for (auto* instance : node->children) {
                    if (instance->cutFlags & 2) {
                        outer = std::max(outer, int(instance->cutIndex));
                    }
                }
                if (outer != -1) {
                    removeMarkers(data.graph, *node, 2, outer);
                }
                port.updateTime = add(port.updateTime, 200);
            }
            port.guideUntil = now_;
            removeTunnel = true;
        } else {
            Vec3 position{}, direction{};
            int reach = owner.radius;
            dockTransform(owner, index, nullptr, -1, position,
                          departure && (def->flags & DockPortFlag::UndockForward), &direction, &reach);
            if (playerGuidance && !tunnels && !removeTunnel && combat.player) {
                buildTunnel(data.graph, owner, *node, *combat.player, direction, dims.tunnel, dockTunnelBody_,
                            wrap(500LL * data.objects.global(types::SG_MAX_DISTANCE_COMM, 25000)));
            }
            int body = playerGuidance ? 214 : departure ? 265 : 30;
            if (rows < reach / dims.depthStep + 1) {
                if (!rows || sub(now_, port.updateTime) >= 0) {
                    for (int side : {-1, 1}) {
                        addMarker(data.graph, *node, body, rows, direction, dims.lamp, side,
                                  add(dims.lateral, wrap(std::int64_t(dims.lateralStep) * rows)),
                                  add(dims.depth, wrap(std::int64_t(dims.depthStep) * rows)),
                                  body == dockTunnelBody_);
                    }
                    port.updateTime = add(rows ? port.updateTime : now_, 200);
                }
            } else {
                pulseLamps(data.graph, *node, port, now_, body, dims.lamp,
                           playerGuidance ? -1
                           : departure    ? 1
                                          : 0);
            }
            if (!departure) {
                port.guideUntil = now_;
            }
        }
        if (removeTunnel && tunnels) {
            removeMarkers(data.graph, *node, 16);
        }
        port.flags &= ~DockPort::FrameRequests;
    }
}
} // namespace x3fl::sector

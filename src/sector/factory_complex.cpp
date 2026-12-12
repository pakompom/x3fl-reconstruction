#include "engine3d/render/renderer.hpp"
#include "game/data.hpp"
#include "game/profile.hpp"
#include "sector/commands/command_args.hpp"
#include "sector_world.hpp"

#include <cmath>
#include <limits>

namespace x3::sector {
using namespace engine3d;

namespace {
struct Socket {
    Vec3 position;
    Vec3 direction;
    Basis orientation;
    bool occupied{};
};

struct Station {
    SectorObject* object{};
    std::vector<Socket> sockets;
    int parent{-1};
    int parentSocket{-1};
    int socket{-1};
    system::HashTable<SectorObject*> segments;
};

void addSocket(Station& s, const SceneInstance& instance, Euler rotation, Vec3 direction) {
    Basis local{};
    Basis orientation{};
    fromEuler(local, rotation);
    multiply(local, instance.worldRotation, orientation);
    s.sockets.push_back(
        {instance.worldPosition + scale(direction, fixedMul(instance.size, 26214)), direction, orientation});
}

// SA_CreateFactoryConnections. Linux 0x080f6150 | Windows 0x00447500 (station connection points)
bool collectSockets(SectorWorld& world, Station& station) {
    auto* root = station.object ? station.object->instance : nullptr;
    if (!root) {
        return false;
    }
    root->worldPosition = root->position;
    root->worldRotation = root->rotation;
    updateWorldTransforms(*root);
    for (auto* instance : root->children) {
        if (instance->bodyId == 10444 || instance->bodyId == 10524) {
            station.sockets.clear();
            if (instance->bodyId == 10444) {
                addSocket(station, *instance, {0xc000, 0, 0}, instance->worldRotation.axis(0));
                addSocket(station, *instance, {0x4000, 0, 0}, Vec3{} - instance->worldRotation.axis(0));
            } else {
                addSocket(station, *instance, {0, 0, 0}, instance->worldRotation.axis(2));
            }
            auto up = instance->worldRotation.axis(1);
            addSocket(station, *instance, {0, 0x4000, 0x4000}, up);
            addSocket(station, *instance, {0, 0xc000, 0x4000}, Vec3{} - up);
            break;
        }
        if (station.sockets.size() >= 32) {
            continue;
        }
        for (const auto& dummy : world.data.objects.dummies[4]) {
            if (instance->bodyId == world.bodyId(dummy.body)) {
                Basis quarter{};
                Basis direction{};
                fromEuler(quarter, {0, 0x4000, 0});
                multiply(quarter, instance->worldRotation, direction);
                addSocket(station, *instance, {0, 0x4000, 0}, direction.axis(2));
                break;
            }
        }
    }
    // ORIGINAL_BEHAVIOR: A single port is duplicated so the complex can continue on through the same physical socket.
    if (station.sockets.size() == 1) {
        station.sockets.push_back(station.sockets.front());
    }
    return !station.sockets.empty();
}

// SA_CreateFactoryConnections. Linux 0x080f6150 | Windows 0x00447500 (nearest free socket spanning tree)
bool connectStations(std::vector<Station>& stations) {
    for (std::size_t connected = 1; connected < stations.size(); ++connected) {
        int best = std::numeric_limits<int>::max();
        int parent = -1;
        int child = -1;
        int outlet = -1;
        int inlet = -1;
        for (int p = 0; unsigned(p) < stations.size(); ++p) {
            if (p && stations[p].parent < 0) {
                continue;
            }
            for (int c = 1; unsigned(c) < stations.size(); ++c) {
                if (stations[c].parent >= 0) {
                    continue;
                }
                for (int a = 0; unsigned(a) < stations[p].sockets.size(); ++a) {
                    auto& source = stations[p].sockets[a];
                    if (source.occupied) {
                        continue;
                    }
                    for (int b = 0; unsigned(b) < stations[c].sockets.size(); ++b) {
                        int range = distance(source.position, stations[c].sockets[b].position);
                        if (range < best) {
                            best = range;
                            parent = p;
                            child = c;
                            outlet = a;
                            inlet = b;
                        }
                    }
                }
            }
        }
        if (parent < 0) {
            return false;
        }
        auto& s = stations[child];
        s.parent = parent;
        s.socket = inlet;
        s.parentSocket = outlet;
        s.sockets[inlet].occupied = true;
        stations[parent].sockets[outlet].occupied = true;
    }
    return true;
}

// SA_BuildFactoryConnectionOrientation. Linux 0x080f5d70 | Windows 0x00447170
Basis pipeOrientation(Vec3 line, Vec3 up) {
    auto forward = normalize(line);
    auto right = normalize(cross(up, forward));
    up = cross(forward, right);
    Basis r{};
    r.rows = {{{right.x, right.y, right.z, 0}, {up.x, up.y, up.z, 0}, {forward.x, forward.y, forward.z, 0}}};
    return r;
}

void orient(SectorObject& object, const Basis& rotation) {
    object.flight.orientation = object.instance->rotation = rotation;
    object.flight.angles = toEuler(rotation);
}

SectorObject* terminal(SectorWorld& world, Station& connection, const Socket& socket, SectorObject& space,
                       bool receiving) {
    auto* end = world.create(MainType::Special, receiving ? 47 : 45);
    if (!end || !end->instance) {
        return nullptr;
    }
    world.setPosition(*end, socket.position + scale(socket.direction, end->instance->size));
    Basis local{}, rotation{};
    fromEuler(local, {receiving ? 0x8000 : 0, 0, 0});
    multiply(local, socket.orientation, rotation);
    orient(*end, rotation);
    world.startInSpace(*end, space);
    connection.segments.add(end->id, end);
    return end;
}

// SA_CreateFactoryConnections. Linux 0x080f6150 | Windows 0x00447500 (build overlapping tube sections)
void createTube(SectorWorld& world, Station& connection, const Socket& from, const Socket& to,
                SectorObject& space) {
    auto* first = terminal(world, connection, from, space, false);
    auto* last = terminal(world, connection, to, space, true);
    if (!first || !last) {
        return;
    }
    Vec3 start = from.position + scale(from.direction, add(first->instance->size, first->instance->size));
    Vec3 end = to.position + scale(to.direction, add(last->instance->size, last->instance->size));
    Vec3 line = end - start;
    // ORIGINAL_BUG: The first tube section is allocated even for coincident endpoints. It remains in the unlinked list.
    auto* pipe = world.create(MainType::Special, 46);
    if (!pipe || !pipe->instance) {
        return;
    }
    const int radius = pipe->instance->size;
    const int length = distance(start, end);
    if (radius <= 0 || length <= 0) {
        return;
    }
    // TC 0x0043f998 and AP 0x0043eda8 keep the reciprocal in x87 through ceil,
    // then reload its float copy for scaling. FL 0x004485c6 rounds before both.
    const bool fl = gameEdition() == GameEdition::FL;
    const float span = fl ? 2.f * radius - radius * 0.06f : float(2.0 * radius - double(radius) * 0.06f);
    const float inverseSpan = 1.f / span;
    const int count = truncateToWord(std::ceil(fl ? float(length) * inverseSpan : length * (1.0 / span)));
    if (count <= 0) {
        return;
    }
    const double spacing = fl ? float(length) / float(count) : float(length) / double(count);
    const float step = float(spacing);
    const float zScale = fl ? step * inverseSpan : float(spacing * inverseSpan);
    const float inverseLength = 1.f / length;
    auto direction = [&](int component) {
        return fl ? float(component) * inverseLength : float(float(component) / double(length));
    };
    float dx = direction(line.x), dy = direction(line.y), dz = direction(line.z);
    auto rotation = pipeOrientation(line, {0, kFixedOne, 0});
    for (int i = 0; i < count; ++i) {
        if (i) {
            pipe = world.create(MainType::Special, 46);
        }
        if (!pipe || !pipe->instance) {
            return;
        }
        double middle = i + 0.5;
        world.setPosition(*pipe,
                          start + Vec3{truncateToWord(middle * dx * step), truncateToWord(middle * dy * step),
                                       truncateToWord(middle * dz * step)});
        orient(*pipe, rotation);
        world.startInSpace(*pipe, space);
        pipe->instanceScale = {kFixedOne, kFixedOne, truncateToWord(float(kFixedOne) * zScale)};
        world.data.graph.setScale(*pipe->instance, pipe->instanceScale);
        connection.segments.add(pipe->id, pipe);
    }
}
}

// SA_CreateFactoryConnections. Linux 0x080f6150 | Windows 0x00447500
story::Value SectorWorld::createFactoryConnections(SectorObject& dock, const story::Array* ids) {
    if (!ids || !dock.parent || dock.parent->type != MainType::Space) {
        return 0;
    }
    std::vector<Station> stations(ids->elements.size() + 1);
    stations[0].object = &dock;
    for (std::size_t i = 0; i < ids->elements.size(); ++i) {
        stations[i + 1].object = find(detail::word(ids->elements[i]));
    }
    for (auto& s : stations) {
        if (!collectSockets(*this, s)) {
            return 0;
        }
    }
    if (!connectStations(stations)) {
        return 0;
    }
    auto links = story::makeArray();
    for (std::size_t i = 1; i < stations.size(); ++i) {
        auto& child = stations[i];
        auto& parent = stations[child.parent];
        createTube(*this, child, parent.sockets[child.parentSocket], child.sockets[child.socket],
                   *dock.parent);
        auto row = story::makeArray();
        row->elements = {parent.object->id, child.object->id};
        // The original hash iteration determines the order of the attached piece IDs.
        for (int id = child.segments.nextKey(); id; id = child.segments.nextKey(id)) {
            row->elements.emplace_back(id);
        }
        links->elements.emplace_back(row);
    }
    return links;
}
} // namespace x3::sector

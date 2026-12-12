#include "galaxy_routes.hpp"

#include "game/profile.hpp"
#include "story/runtime.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace x3fl::sector {
namespace {

constexpr int kPositionScale = 500000;
constexpr std::uint16_t kUnknown = 0xffff;
constexpr std::uint16_t kUnreachable = 0x0fff;
constexpr std::uint16_t kInfiniteDistance = 0x7fff;
constexpr SectorCoord kNowhere{-1, -1};

// GS_SysCall and GS_FindWeightedRoute, AP 0x00418b80 and TC 0x0041a170.
// The minimum weight used by the search excludes the extra FL owners.
std::size_t ownerCount() {
    return gameEdition() == GameEdition::FL ? OwnerWeights{}.size() : 20;
}

bool inside(SectorCoord s) {
    return s.x >= 0 && s.x < GalaxyRoutes::kWidth && s.y >= 0 && s.y < GalaxyRoutes::kHeight;
}

Position scaled(Position p) {
    return {p.x / kPositionScale, p.y / kPositionScale, p.z / kPositionScale};
}

int separation(Position a, Position b = {}) {
    auto delta = [](std::int32_t x, std::int32_t y) {
        return static_cast<float>(static_cast<std::int32_t>(std::uint32_t(x) - std::uint32_t(y)));
    };
    float x = delta(a.x, b.x);
    float y = delta(a.y, b.y);
    float z = delta(a.z, b.z);
    float sum = x * x + y * y + z * z;
#ifdef _WIN32
    auto length = std::sqrt(sum);
#else
    auto length = std::sqrt(static_cast<double>(sum));
#endif
    return length >= 2147483648.0 ? INT32_MIN : static_cast<int>(length);
}

struct HeapEntry {
    SectorCoord sector;
    std::uint32_t priority;
};

// Linux 0x08151fd0 | Windows 0x00419c80
void siftUp(std::vector<HeapEntry>& heap, std::size_t hole, HeapEntry value) {
    while (hole > 0) {
        auto parent = (hole - 1) / 2;
        if (heap[parent].priority <= value.priority) {
            break;
        }
        heap[hole] = heap[parent];
        hole = parent;
    }
    heap[hole] = value;
}

// Linux 0x08151ef0 | Windows 0x00419cd0
SectorCoord popLowest(std::vector<HeapEntry>& heap) {
    auto root = heap.front().sector;
    auto last = heap.back();
    heap.pop_back();
    if (heap.empty()) {
        return root;
    }
    std::size_t hole = 0;
    while (hole * 2 + 1 < heap.size()) {
        auto child = hole * 2 + 1;
        // ORIGINAL_BEHAVIOR: Equal priorities choose the right child, affecting which first gate is returned.
        if (child + 1 < heap.size() && heap[child + 1].priority <= heap[child].priority) {
            ++child;
        }
        heap[hole] = heap[child];
        hole = child;
    }
    siftUp(heap, hole, last);
    return root;
}

} // namespace

int GalaxyRoutes::index(SectorCoord s) {
    if (!inside(s)) {
        throw std::out_of_range("galaxy sector coordinates");
    }
    return s.x * kHeight + s.y;
}

GalaxyRoutes::CacheEntry& GalaxyRoutes::entry(SectorCoord from, SectorCoord to) {
    return routes_[index(from) * kSectorCount + index(to)];
}

// Linux 0x081500f0 | Windows 0x004181e0 (native group registration is performed by the host)
GalaxyRoutes::GalaxyRoutes(Diagnostic diagnostic)
    : report_(std::move(diagnostic)), sectors_(kSectorCount), routes_(kSectorCount * kSectorCount) {
    static_assert(sizeof(Gate) == 32 && offsetof(Gate, scaledPosition) == 16);
    static_assert(offsetof(Sector, travelDistance) == 208 && sizeof(CacheEntry) == 4);
    static_assert(std::endian::native == std::endian::little);
#ifdef _WIN32
    static_assert(sizeof(Sector) == 224);
#else
    static_assert(sizeof(Sector) == 212);
#endif
    clear();
}

// Linux 0x08150160 | Windows 0x00418260
void GalaxyRoutes::clear() {
    for (Sector& sector : sectors_) {
        for (Gate& g : sector.gates) {
            g.destinationY = -1;
            g.destinationX = -1;
            g.destinationGate = -1;
            g.scaledPosition = {};
            g.fourthComponent = 0;
        }
        sector.minimumGateDistance = kUnknown;
        sector.owner = 0;
    }
    invalidateRoutes();
}

// Linux 0x08150210 | Windows inlined in GS_AddGate 0x00418700 and GS_RemoveGate 0x004187d0
void GalaxyRoutes::invalidateRoutes() {
    std::fill(routes_.begin(), routes_.end(), CacheEntry{});
}

// Linux 0x08150590 | Windows inline at 0x00419667
void GalaxyRoutes::setOwner(SectorCoord s, std::uint16_t value) {
    sectors_[index(s)].owner = value;
}

std::uint16_t GalaxyRoutes::owner(SectorCoord s) const {
    return sectors_[index(s)].owner;
}

Gate& GalaxyRoutes::gate(SectorCoord s, int slot) {
    return sectors_[index(s)].gates.at(slot);
}

const Gate& GalaxyRoutes::gate(SectorCoord s, int slot) const {
    return sectors_[index(s)].gates.at(slot);
}

// ORIGINAL_BUG: [port] Retail accepts gate 6 in a six-element array, writing over the sector owner
// and route-search state. GS_AddGate writes four destination bytes and 12 position bytes.
// On Linux, eight position bytes spill into the next sector at interior array entries.
// Windows position writes stay in the current sector. Emulate the alias with bounded byte copies.
Gate GalaxyRoutes::readGateSlot(SectorCoord s, int slot) const {
    if (slot != kGateCount) {
        return gate(s, slot);
    }
    Gate value;
    const auto bytes = std::as_bytes(std::span{sectors_});
    auto tail = bytes.subspan(index(s) * sizeof(Sector) + kGateCount * sizeof(Gate));
    const auto n = std::min(tail.size(), sizeof(Gate));
    std::memcpy(&value, tail.data(), n);
    if (n < sizeof(Gate)) {
        std::memcpy(reinterpret_cast<std::byte*>(&value) + n, routes_.data(), sizeof(Gate) - n);
    }
    return value;
}

void GalaxyRoutes::writeGateSlot(SectorCoord s, int slot, const Gate& value) {
    if (slot != kGateCount) {
        gate(s, slot) = value;
        return;
    }
    auto bytes = std::as_writable_bytes(std::span{sectors_});
    auto tail = bytes.subspan(index(s) * sizeof(Sector) + kGateCount * sizeof(Gate));
    const auto n = std::min(tail.size(), sizeof(Gate));
    std::memcpy(tail.data(), &value, n);
    if (n < sizeof(Gate)) {
        std::memcpy(routes_.data(), reinterpret_cast<const std::byte*>(&value) + n, sizeof(Gate) - n);
    }
}

// Linux 0x081505c0 | Windows 0x00418700
void GalaxyRoutes::addGate(SectorCoord from, unsigned departure, SectorCoord to, unsigned arrival,
                           Position world) {
    if (departure > kGateCount || arrival > kGateCount) {
#ifndef _WIN32
        if (report_) {
            char text[160];
            std::snprintf(text, sizeof(text),
                          "GS_AddGate() invalid gate ID! from=%d-%d, id=%d, to=%d-%d, toid=%d\n", from.x,
                          from.y, int(departure), to.x, to.y, int(arrival));
            report_(text);
        }
#endif
        return;
    }
    if (!inside(from)) {
        return;
    }
    auto g = readGateSlot(from, departure);
#ifndef _WIN32
    if (report_ && g.destinationGate != -1) {
        char text[128];
        std::snprintf(text, sizeof(text), "GS_AddGate(%d, %d, %d) gate entry already exists!\n", from.x,
                      from.y, int(departure));
        report_(text);
    }
#endif
    g.destinationX = static_cast<std::int8_t>(to.x);
    g.destinationY = static_cast<std::int8_t>(to.y);
    g.destinationGate = static_cast<std::int16_t>(arrival);
    g.scaledPosition = scaled(world);
    writeGateSlot(from, departure, g);
    recomputeMinGateDistance(from);
    invalidateRoutes();
}

// Linux 0x08150730 | Windows 0x004187d0
void GalaxyRoutes::removeGate(SectorCoord s, unsigned slot) {
    if (slot > kGateCount) {
#ifndef _WIN32
        if (report_) {
            char text[128];
            std::snprintf(text, sizeof(text), "GS_RemoveGate() invalid gate ID! sec=%d-%d, id=%d\n", s.x, s.y,
                          int(slot));
            report_(text);
        }
#endif
        return;
    }
    if (!inside(s)) {
        return;
    }
    auto g = readGateSlot(s, slot);
    g.destinationY = -1;
    g.destinationX = -1;
    g.destinationGate = -1;
    g.scaledPosition = {};
    g.fourthComponent = 0;
    writeGateSlot(s, slot, g);
    recomputeMinGateDistance(s);
    invalidateRoutes();
}

// Linux 0x081507e0 | Windows 0x00418860
void GalaxyRoutes::recomputeMinGateDistance(SectorCoord s) {
    Sector& sector = sectors_[index(s)];
    auto best = kUnknown;
    for (int a = 1; a < kGateCount; ++a) {
        if (sector.gates[a].destinationGate < 0) {
            continue;
        }
        for (int b = 0; b < a; ++b) {
            if (sector.gates[b].destinationGate < 0) {
                continue;
            }
            auto distance = separation(sector.gates[a].scaledPosition, sector.gates[b].scaledPosition);
            best = std::min(best, static_cast<std::uint16_t>(distance));
        }
    }
    sector.minimumGateDistance = best;
}

// Linux 0x081508a0 | Windows inlined in ID_BuildGalaxyMap 0x0041fa30
bool GalaxyRoutes::getGateDestination(SectorCoord s, int slot, SectorCoord& destination, int& arrival) const {
    if (slot < 0 || slot >= kGateCount || !inside(s)) {
        return false;
    }
    const auto& g = gate(s, slot);
    destination = {g.destinationX, g.destinationY};
    arrival = g.destinationGate;
    return arrival >= 0;
}

// Linux 0x08150900 | Windows 0x00418900
int GalaxyRoutes::nextGate(SectorCoord from, SectorCoord to) {
    if (!inside(from) || !inside(to)) {
        return -2;
    }
    auto& result = entry(from, to);
    if (result.gateAndHops == kUnknown && from == to) {
        result = {0, 0};
    }
    if (result.gateAndHops == kUnknown) {
        struct Visit {
            std::uint16_t distance{kInfiniteDistance};
            std::uint16_t hops{};
            int gateAtTarget{-1};
            int towardsTarget{-1};
            SectorCoord nextQueued{kNowhere};
        };

        std::array<Visit, kSectorCount> visited{};
        SectorCoord head = to;
        SectorCoord tail = to;
        visited[index(to)].distance = 0;
        for (;;) {
            auto& current = visited[index(head)];
            for (int slot = 0; slot < kGateCount; ++slot) {
                const auto& g = gate(head, slot);
                SectorCoord other{g.destinationX, g.destinationY};
                if (slot == current.towardsTarget || g.destinationGate < 0 ||
                    g.destinationGate > kGateCount || !inside(other) || other == head || other == to) {
                    continue;
                }
                auto origin = current.towardsTarget < 0
                                  ? Position{}
                                  : readGateSlot(head, current.towardsTarget).scaledPosition;
                auto distance =
                    static_cast<std::uint16_t>(current.distance + separation(g.scaledPosition, origin));
                auto& neighbor = visited[index(other)];
                bool firstVisit = neighbor.distance == kInfiniteDistance;
                if (!firstVisit) {
                    auto oldLeg = separation(readGateSlot(other, neighbor.towardsTarget).scaledPosition);
                    auto newLeg = separation(readGateSlot(other, g.destinationGate).scaledPosition);
                    if (distance + std::int64_t(newLeg) >= neighbor.distance + std::int64_t(oldLeg)) {
                        continue;
                    }
                }
                neighbor.distance = distance;
                neighbor.hops = current.hops + 1;
                neighbor.towardsTarget = g.destinationGate;
                neighbor.gateAtTarget = current.towardsTarget < 0 ? slot : current.gateAtTarget;
                // ORIGINAL_BUG: Queue membership is inferred from the successor. The tail has
                // no successor and can be reconsidered as though it had already been dequeued.
                if (firstVisit || neighbor.nextQueued == kNowhere) {
                    visited[index(tail)].nextQueued = other;
                    tail = other;
                    neighbor.nextQueued = kNowhere;
                }
            }
            if (head == tail) {
                break;
            }
            head = current.nextQueued;
            current.nextQueued = kNowhere;
        }
        for (int i = 0; i < kSectorCount; ++i) {
            auto& cache = routes_[i * kSectorCount + index(to)];
            const auto& visit = visited[i];
            if (visit.distance == kInfiniteDistance) {
                cache = {kUnreachable, kInfiniteDistance};
            } else if (visit.towardsTarget < 0) {
                cache = {0, 0};
            } else {
                cache.gateAndHops =
                    static_cast<std::uint16_t>((visit.towardsTarget << 12) | (visit.hops & 0xfff));
                // The cache measures between gate crossings. It excludes both in-sector endpoint legs.
                cache.distance = static_cast<std::uint16_t>(
                    visit.distance - separation(gate(to, visit.gateAtTarget).scaledPosition));
            }
        }
    }
    if (result.gateAndHops == kUnreachable || result.gateAndHops == kUnknown) {
        return -2;
    }
    return result.gateAndHops ? result.gateAndHops >> 12 : -1;
}

// Linux 0x08150ee0 | Windows standalone counterpart unlocated
int GalaxyRoutes::cachedDistance(SectorCoord from, SectorCoord to) {
    return nextGate(from, to) == -2 ? -2 : entry(from, to).distance;
}

// Linux 0x08150f70 | Windows 0x00418d90
int GalaxyRoutes::cachedLength(SectorCoord from, SectorCoord to) {
    return nextGate(from, to) == -2 ? -2 : entry(from, to).gateAndHops & 0x0fff;
}

// Linux 0x08151000 | Windows 0x00418e20
Route GalaxyRoutes::weightedRoute(SectorCoord from, SectorCoord to, Position start, Position end,
                                  const OwnerWeights& allWeights) {
    const auto weights = std::span(allWeights).first(ownerCount());
    start = scaled(start);
    end = scaled(end);
    if (!inside(from) || !inside(to)) {
        return {};
    }
    if (from == to) {
        return {-1, separation(start, end), 0};
    }
    if (nextGate(from, to) == -2) {
        return {};
    }

    std::uint32_t minWeight = 65535;
    std::uint32_t closest = 65535;
    for (auto w : weights) {
        minWeight = std::min(minWeight, w);
    }
    for (const auto& g : sectors_[index(to)].gates) {
        if (g.destinationGate >= 0) {
            closest = std::min(closest, static_cast<std::uint32_t>(separation(end, g.scaledPosition)));
        }
    }
    if (owner(to) >= weights.size()) {
        return {};
    }
    const auto finalLegEstimate = weights[owner(to)] * closest;
    enum class State : std::uint8_t { Unseen, Open, Closed };

    struct Visit {
        State state{};
        int entryGate{-1};
        SectorCoord previous{kNowhere};
        std::uint32_t cost{};
    };

    std::array<Visit, kSectorCount> visits{};
    std::vector<HeapEntry> open;
    auto enqueue = [&](SectorCoord s, std::uint32_t priority) {
        open.push_back({s, priority});
        siftUp(open, open.size() - 1, open.back());
    };
    sectors_[index(from)].travelDistance = 0;
    enqueue(from, finalLegEstimate + minWeight * entry(from, to).distance);
    while (!open.empty()) {
        auto current = popLowest(open);
        auto& visit = visits[index(current)];
        if (current == to) {
            // ORIGINAL_BEHAVIOR: First gate is recovered via the back-link in the *arrival*
            // sector. A mismatched gate pair can return a different gate from the outward one.
            auto step = current;
            for (int hops = 1; hops <= kSectorCount; ++hops) {
                const auto& path = visits[index(step)];
                if (path.previous == from) {
                    return {readGateSlot(step, path.entryGate).destinationGate,
                            sectors_[index(to)].travelDistance, hops};
                }
                if (!inside(path.previous)) {
                    break;
                }
                step = path.previous;
            }
            return {};
        }
        if (visit.state == State::Closed) {
            continue;
        }
        visit.state = State::Closed;
        if (owner(current) >= weights.size()) {
            continue;
        }
        auto origin = visit.entryGate < 0 ? start : readGateSlot(current, visit.entryGate).scaledPosition;
        for (int i = 0; i < kGateCount; ++i) {
            const auto& g = gate(current, i);
            SectorCoord other{g.destinationX, g.destinationY};
            if (i == visit.entryGate || g.destinationGate < 0 || g.destinationGate > kGateCount ||
                !inside(other) || owner(other) >= weights.size()) {
                continue;
            }
            auto& next = visits[index(other)];
            if (next.state == State::Closed) {
                continue;
            }
            auto travel = static_cast<std::uint32_t>(separation(origin, g.scaledPosition));
            auto cost = visit.cost + travel * weights[owner(current)];
            // ORIGINAL_BEHAVIOR: Only the cost up to the incoming gate participates in relaxation.
            // The last leg in the destination changes queue priority but cannot win this test.
            if (next.state == State::Open && cost >= next.cost) {
                continue;
            }
            travel += sectors_[index(current)].travelDistance;
            std::uint32_t estimate;
            if (other == to) {
                auto lastLeg = separation(readGateSlot(to, g.destinationGate).scaledPosition, end);
                travel += lastLeg;
                estimate = lastLeg * weights[owner(to)];
            } else {
                estimate = finalLegEstimate + minWeight * entry(other, to).distance +
                           weights[owner(other)] * sectors_[index(other)].minimumGateDistance;
            }
            next = {State::Open, g.destinationGate, current, cost};
            // ORIGINAL_BEHAVIOR: Physical travel wraps to 16 bits at every sector crossing.
            sectors_[index(other)].travelDistance = static_cast<std::uint16_t>(travel);
            enqueue(other, cost + estimate);
        }
    }
    // ORIGINAL_DEVIATION: A one-way graph can pass the reverse search and fail the forward
    // search. Retail then follows stale predecessors, even returning a gate removed since
    // the previous search. Report no route so ships never get sent to that missing gate.
    return {};
}

// Linux 0x08151a10 | Windows table 0x005a5d78 referenced in GS_Init 0x004181e0
std::span<const std::string_view> GalaxyRoutes::commandNames() {
    return story::shippedNativeGroups()[kNativeGroup];
}

// Linux 0x08151a20 | Windows 0x00419620
int GalaxyRoutes::dispatch(GalaxyCommand command, std::span<const story::Value> args) {
    auto word = [](const story::Value& value) -> std::int32_t {
        if (auto p = value.getIf<std::int32_t>()) {
            return *p;
        }
        if (auto p = value.getIf<story::PoolString>()) {
            return static_cast<std::int32_t>(p->offset);
        }
        return 0;
    };
    auto integer = [&](std::size_t i) { return i < args.size() ? word(args[i]) : 0; };
    auto isArray = [&](std::size_t i) { return i < args.size() && args[i].is<story::ArrayRef>(); };
    auto array = [&](std::size_t i) -> std::span<const story::Value> {
        if (isArray(i)) {
            const auto& ref = args[i].get<story::ArrayRef>();
            if (ref) {
                return ref->elements;
            }
        }
        return {};
    };
    auto position = [&](std::size_t i) -> Position {
        const auto values = array(i);
        return {values.size() >= 1 ? word(values[0]) : 0, values.size() >= 2 ? word(values[1]) : 0,
                values.size() >= 3 ? word(values[2]) : 0};
    };
    SectorCoord from{integer(0), integer(1)};
    SectorCoord to{integer(3), integer(4)};
    switch (command) {
    case GalaxyCommand::SetSectorOwner:
        if (inside(from)) {
            setOwner(from, static_cast<std::uint16_t>(integer(2)));
        }
        return 0;
    case GalaxyCommand::AddGate:
        addGate(from, integer(2), to, integer(5), position(6));
        return 0;
    case GalaxyCommand::RemoveGate:
        removeGate(from, integer(2));
        return 0;
    case GalaxyCommand::Route:
    case GalaxyCommand::RouteDistance:
    case GalaxyCommand::RouteLength:
        break;
    default:
#ifndef _WIN32
        if (report_) {
            char text[80];
            std::snprintf(text, sizeof(text), "GS_SysCall: Undefined System Call %d\n", int(command));
            report_(text);
        }
#endif
        return 0;
    }

    // ORIGINAL_BEHAVIOR: Six scalar arguments take the cache shortcut for Route and RouteLen.
    // RouteDist always runs the weighted search and includes both endpoint legs.
    if (args.size() == 6 && !isArray(2) && !isArray(5)) {
        if (command == GalaxyCommand::Route) {
            return nextGate(from, to);
        }
        if (command == GalaxyCommand::RouteLength) {
            return cachedLength(from, to);
        }
    }
    OwnerWeights allWeights;
    auto weights = std::span(allWeights).first(ownerCount());
    if (args.size() < 7) {
        std::fill(weights.begin(), weights.end(), 1);
    } else if (isArray(6)) {
        const auto values = array(6);
        auto fallback = values.empty() ? 1 : word(values[0]);
        if (fallback < 1 || fallback > 65535) {
            fallback = 1;
        }
        for (std::size_t i = 0; i < weights.size(); ++i) {
            auto raw = i < values.size() ? word(values[i]) : 0;
            // ORIGINAL_BEHAVIOR: The range check applies to the fallback alone. A nonzero
            // supplied element (even element zero) is retained verbatim.
            weights[i] = static_cast<std::uint32_t>(raw ? raw : fallback);
        }
    } else {
        auto mask = static_cast<std::uint32_t>(integer(6));
        for (std::size_t i = 0; i < weights.size(); ++i) {
            weights[i] = mask & (1u << i) ? 155 : 100;
        }
    }
    auto result = weightedRoute(from, to, position(2), position(5), allWeights);
    if (command == GalaxyCommand::Route) {
        return result.gate;
    }
    if (result.gate == -2) {
        return -1;
    }
    return command == GalaxyCommand::RouteDistance ? result.distance : result.hops;
}

} // namespace x3fl::sector

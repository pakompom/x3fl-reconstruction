#pragma once

#include "../engine3d/fixed_math.hpp"
#include "../story/native_commands.hpp"
#include "../story/runtime.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace x3fl::sector {

struct SectorCoord {
    int x;
    int y;
    friend bool operator==(SectorCoord, SectorCoord) = default;
};

using Position = engine3d::Vec3;

struct Gate {
    std::int8_t destinationX{-1};
    std::int8_t destinationY{-1};
    std::int16_t destinationGate{-1};
    std::array<std::byte, 12> reserved{};
    Position scaledPosition{};
    std::int32_t fourthComponent{};
};

struct Route {
    int gate{-2}; // -1 within a sector, -2 when no route exists
    int distance{};
    int hops{};
};

enum class GalaxyCommand { Route, RouteDistance, RouteLength, SetSectorOwner, AddGate, RemoveGate };
using OwnerWeights = std::array<std::uint32_t, 31>;

class GalaxyRoutes {
public:
    static constexpr int kWidth = 24;
    static constexpr int kHeight = 20;
    static constexpr int kGateCount = 6;

    static constexpr std::uint16_t kNativeGroup = story::NativeGroup::GS;
    using Diagnostic = std::function<void(std::string_view)>;
    explicit GalaxyRoutes(Diagnostic diagnostic = {});
    void clear();
    void invalidateRoutes();
    void setOwner(SectorCoord sector, std::uint16_t owner);
    std::uint16_t owner(SectorCoord sector) const;
    Gate& gate(SectorCoord sector, int index);
    const Gate& gate(SectorCoord sector, int index) const;
    bool getGateDestination(SectorCoord sector, int gate, SectorCoord& destination, int& arrivalGate) const;
    void addGate(SectorCoord from, unsigned departure, SectorCoord to, unsigned arrival, Position world);
    void removeGate(SectorCoord sector, unsigned gate);
    void recomputeMinGateDistance(SectorCoord sector);

    int nextGate(SectorCoord from, SectorCoord to);
    int cachedDistance(SectorCoord from, SectorCoord to);
    int cachedLength(SectorCoord from, SectorCoord to);
    Route weightedRoute(SectorCoord from, SectorCoord to, Position start, Position end,
                        const OwnerWeights& weights);

    static std::span<const std::string_view> commandNames();
    // The host supplies native arguments in registration order and returns this integer to the story task.
    int dispatch(GalaxyCommand command, std::span<const story::Value> args);

private:
    static constexpr int kSectorCount = kWidth * kHeight;

    struct Sector {
        std::array<Gate, kGateCount> gates;
        std::uint16_t minimumGateDistance{0xffff};
        std::uint16_t owner{};
        std::array<std::byte, 12> searchWorkspace{};
        std::uint16_t travelDistance{};
        std::uint16_t reserved{};
#ifdef _WIN32
        std::array<std::byte, 12> alignment{};
#endif
    };

    struct CacheEntry {
        std::uint16_t gateAndHops{0xffff};
        std::uint16_t distance{0xffff};
    };

    Diagnostic report_;
    std::vector<Sector> sectors_;
    std::vector<CacheEntry> routes_;

    static int index(SectorCoord sector);
    CacheEntry& entry(SectorCoord from, SectorCoord to);
    Gate readGateSlot(SectorCoord sector, int slot) const;
    void writeGateSlot(SectorCoord sector, int slot, const Gate& gate);
};

} // namespace x3fl::sector

#pragma once
#include "game/data.hpp"
#include "story/native/native_commands.hpp"

namespace x3fl::types {
namespace detail {
std::optional<story::NativeResult> dispatchTypeProperty(GameData&, const story::Program&, std::uint16_t,
                                                        std::span<const story::Value>, const Report&,
                                                        const Report&);

template <class T>
const T* record(const ObjectDatabase& database, MainType type, int sub, const Report& report) {
    if (const auto* row = database.find(type, sub)) {
        return std::get_if<T>(&row->data);
    }
    database.SA_ValidateMainAndSubType(int(type), sub, report);
    return nullptr;
}
} // namespace detail

// Keep the inner loop of GetShipPredefinedWareCounts inline in the sector dispatcher.
inline std::optional<story::NativeResult> dispatchTypeCommand(GameData& data, const story::Program& program,
                                                              std::uint16_t command,
                                                              std::span<const story::Value> args,
                                                              const Report& report = {},
                                                              const Report& validationReport = {}) {
    const auto& database = data.objects;
    auto n = [&](unsigned i) { return story::nativeIntegerOrStringOffset(args, i); };
    auto wareCount = [&](int list) { return database.wareCount(list, MainType(n(1)), std::int16_t(n(2))); };
    if (command == story::SA_GetShipTypePredefinedWareCount) {
        const auto* ship = detail::record<Ship>(database, MainType::Ship, n(0), validationReport);
        return story::nativeReturn(ship ? wareCount(ship->wareList) : 0);
    }
    if (command == story::SA_GetWareListWareCount) {
        return story::nativeReturn(wareCount(n(0)));
    }
    if (command == story::SA_GetNumSubTypes) {
        int main = n(0);
        if (unsigned(main) < database.tables.size()) {
            return story::nativeReturn(int(database.tables[main].size()));
        }
        database.SA_ValidateMainType(main, validationReport);
        return story::nativeReturn();
    }
    return detail::dispatchTypeProperty(data, program, command, args, report, validationReport);
}
} // namespace x3fl::types

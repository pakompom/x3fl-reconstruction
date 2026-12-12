#pragma once

#include "native_result.hpp"

#include <bit>
#include <cstdint>
#include <iterator>
#include <span>
#include <utility>

namespace x3fl::story {

// CL_GameMain. Linux 0x08052fd0 | Windows 0x00476c60
enum NativeGroup : std::uint16_t {
    SE = 1,
    B3D = 2,
    P = 3,
    TI = 4,
    SFX = 5,
    MOV = 6,
    GS = 7,
    SA = 8,
    X2 = 9,
    INS = 10
};

enum StoryEngineCommand : std::uint16_t {

#define X(id, name, handler) name = id,
#include "se_commands.inc"
#undef X
};

enum class StoryCommandHandler : std::uint8_t {
    Asset,
    String,
    Xml,
    Collection,
    Runtime,
    Math,
    Regexp,
    File,
    Diagnostics,
    Signature,
    Unknown
};

inline constexpr StoryCommandHandler kStoryCommandHandlers[] = {
#define X(id, name, handler) StoryCommandHandler::handler,
#include "se_commands.inc"
#undef X
};

constexpr StoryCommandHandler storyCommandHandler(std::uint16_t command) {
    return command < std::size(kStoryCommandHandlers) ? kStoryCommandHandlers[command]
                                                      : StoryCommandHandler::Unknown;
}

enum SceneCommand : std::uint16_t {

#define X(id, name) name = id,
#include "scene_commands.inc"
#undef X
};

enum PlatformCommand : std::uint16_t {

#define X(id, name) name = id,
#include "p_commands.inc"
#undef X
};

enum SoundCommand : std::uint16_t {

#define X(id, name) name = id,
#include "sfx_commands.inc"
#undef X
};

enum MovieCommand : std::uint16_t {

#define X(id, name) name = id,
#include "mov_commands.inc"
#undef X
};

enum SectorCommand : std::uint16_t {

#define X(id, name) name = id,
#include "sa_commands.inc"
#undef X
};

enum InstrumentCommand : std::uint16_t {

#define X(id, name) name = id,
#include "ins_commands.inc"
#undef X
};

enum ClientCommand : std::uint16_t {

#define X(id, name) name = id,
#include "x2_commands.inc"
#undef X
};

inline std::int32_t nativeInteger(const Value& value) {
    const auto integer = value.getIf<std::int32_t>();
    return integer ? *integer : 0;
}

inline std::int32_t nativeInteger(std::span<const Value> arguments, std::size_t index,
                                  std::int32_t missing = 0) {
    return index < arguments.size() ? nativeInteger(arguments[index]) : missing;
}

inline std::int32_t nativeIntegerOrStringOffset(const Value& value) {
    if (const auto string = value.getIf<PoolString>()) {
        return std::bit_cast<std::int32_t>(string->offset);
    }
    return nativeInteger(value);
}

inline std::int32_t nativeIntegerOrStringOffset(std::span<const Value> arguments, std::size_t index,
                                                std::int32_t missing = 0) {
    return index < arguments.size() ? nativeIntegerOrStringOffset(arguments[index]) : missing;
}

inline std::int32_t nativeInlineWord(std::span<const Value> arguments, std::size_t index) {
    return index < arguments.size() ? inlineWord(arguments[index]) : 0;
}

inline NativeResult nativeReturn(Value value = std::int32_t{0}) {
    return {NativeAction::Return, std::move(value)};
}

} // namespace x3fl::story

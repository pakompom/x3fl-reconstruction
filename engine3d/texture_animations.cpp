#include "texture_animations.hpp"

#include "../game/profile.hpp"
#include "../vfs/asset_store.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::engine3d {
namespace {

constexpr types::NameValue kKinds[] = {
    {"TAT_LOOP", Word(TextureAnimationKind::Loop)},
    {"TAT_PINGPONG", Word(TextureAnimationKind::PingPong)},
    {"TAT_ONESHOT", Word(TextureAnimationKind::OneShot)},
    {"TAT_MOVIE", Word(TextureAnimationKind::Movie)},
    {"TAT_TAGLOOP", Word(TextureAnimationKind::TaggedLoop)},
    {"TAT_TAGPINGPONG", Word(TextureAnimationKind::TaggedPingPong)},
    {"TAT_TAGONESHOT", Word(TextureAnimationKind::TaggedOneShot)},
    {"TAT_TAGCOLLECTION", Word(TextureAnimationKind::Collection)},
    {"TAT_TAGONESHOT_REINIT", Word(TextureAnimationKind::TaggedRestart)},
    {"TAT_SINGLESTEP", Word(TextureAnimationKind::SingleStep)},
    {"TAT_TAGSINGLESTEP", Word(TextureAnimationKind::TaggedSingleStep)},
    {"TAT_TAGARRAYSINGLESTEP", Word(TextureAnimationKind::ArraySingleStep)},
    {"NULL", 0}};

constexpr Word TADF_COORDS = 2;
constexpr Word TATF_REINITLOOP = 1;
constexpr Word TATF_COORDS = 2;
constexpr types::NameValue kDefinitionFlags[] = {{"TADF_COORDS", TADF_COORDS}, {"NULL", 0}};
constexpr types::NameValue kFrameFlags[] = {
    {"TATF_REINITLOOP", TATF_REINITLOOP}, {"TATF_COORDS", TATF_COORDS}, {"NULL", 0}};

void translate(Basis& matrix, Vec3 uv) {
    setIdentity(matrix);
    matrix.rows[2][0] = uv.x;
    matrix.rows[2][1] = uv.y;
}

void select(InstanceTexture& animation, const TextureAnimationDefinition& definition, Word index) {
    animation.frameIndex = index;
    const auto& frame = definition.frames[index];
    animation.activeTexture = frame.texture;
    translate(animation.uv, frame.offset);
}

void loadFrameView(TextureAnimationDefinition& definition, std::span<const std::int16_t> words) {
    // ORIGINAL_DEVIATION: TC_UpdateActiveTextureID indexes the union as 16-byte frames even for
    // packed 14-byte tiles and 4-byte single-step IDs. Keep just the reads within the allocation.
    for (std::size_t i = 1; i < words.size(); i += 8) {
        definition.savedFrameIds.push_back(words[i]);
    }
}
}

const TextureAnimationDefinition* TextureAnimations::find(Word id) const {
    return id >= 0 && std::size_t(id) < definitions_.size() ? &definitions_[id] : nullptr;
}

// TC_AnimLoadDefinitions. Linux 0x080cecb0 | Windows 0x00513860
bool TextureAnimations::load(const vfs::AssetStore& assets, RenderDefinitions& rendering, int language,
                             const types::Report& report) {
    auto source = assets.readPreferred(gamePath("types/Animations"), "pck txt", language);
    if (!source) {
        definitions_.clear();
        return false;
    }
    types::EgoReader reader(types::terminateUnpackedText(*source));
    return read(reader, rendering, report);
}

bool TextureAnimations::read(types::EgoReader& file, RenderDefinitions& rendering,
                             [[maybe_unused]] const types::Report& report) {
    std::vector<TextureAnimationDefinition> definitions;
    const auto count = static_cast<std::int16_t>(file.integer());
    auto texture = [&] { return static_cast<std::int16_t>(rendering.textureId(file.string())); };
    auto uv = [&] { return Vec3{file.fixed(), file.fixed(), 0}; };
    for (Word i = 0; i < count && !file.failed(); ++i) {
        auto& definition = definitions.emplace_back();
        definition.kind = static_cast<TextureAnimationKind>(file.namedInteger(kKinds));
        definition.flags = file.shortFlags(kDefinitionFlags);
        definition.first = texture();
        definition.last = texture();
        if (definition.flags & TADF_COORDS) {
            definition.startUv = uv();
            definition.endUv = uv();
        }
        if (definition.kind == TextureAnimationKind::Movie) {
            definition.movie = file.integer();
            for (auto& v : definition.movieStart) {
                v = file.integer();
            }
            for (auto& v : definition.movieEnd) {
                v = file.integer();
            }
            continue;
        }
        Word frames = file.integer();
        std::vector<std::int16_t> packed;
        for (Word f = 0; f < frames && !file.failed(); ++f) {
            if (definition.kind == TextureAnimationKind::Collection) {
                auto& tile = definition.tiles.emplace_back();
                tile.texture = texture();
                tile.x = file.integer();
                tile.y = file.integer();
                tile.textureX = file.integer();
                tile.textureY = file.integer();
                tile.width = file.integer();
                tile.height = file.integer();
                packed.insert(packed.end(), {tile.texture, tile.x, tile.y, tile.textureX, tile.textureY,
                                             tile.width, tile.height});
            } else if (definition.kind == TextureAnimationKind::TaggedSingleStep) {
                Word id = texture();
                definition.steps.push_back(id);
                packed.push_back(static_cast<std::int16_t>(id));
                packed.push_back(id < 0 ? -1 : 0);
            } else {
                auto& frame = definition.frames.emplace_back();
                frame.flags = file.shortFlags(kFrameFlags);
                frame.texture = texture();
                frame.delay = file.integer();
                if (frame.flags & TATF_COORDS) {
                    frame.offset = uv();
                }
                definition.duration =
                    definition.duration == -1 ? frame.delay : add(definition.duration, frame.delay);
                definition.savedFrameIds.push_back(static_cast<std::uint16_t>(frame.texture));
            }
        }
        loadFrameView(definition, packed);
        Word declared = file.integer();
        if (definition.duration == -1) {
            definition.duration = declared;
        }
#ifndef _WIN32
        if (declared != definition.duration && report) {
            report("Texture animation " + std::to_string(i) + " duration differs from frame delays");
        }
#endif
    }
    if (count < 0 || file.failed()) {
        return false;
    }
    definitions_ = std::move(definitions);
    return true;
}

// TC_CreateAnimations and TC_GetActiveTextureID. Linux 0x080cf5a0, 0x080cea20 | Windows 0x00514050
bool TextureAnimations::initialize(InstanceTexture& animation, Word id, Word clock) const {
    animation.definition = id;
    animation.startTime = animation.lastUpdate = clock;
    animation.activeMovie = 0;
    animation.frameIndex = 0;
    animation.frameStopTime = 0;
    animation.frameStartOffset = 0;
    if (id < 0) {
        animation.flags = TextureAnimationFlag::Static;
        animation.activeTexture = sub(0, id);
        translate(animation.uv, animation.start);
        return true;
    }
    const auto* definition = find(id);
    if (!definition) {
        return false;
    }
    animation.flags = 0;
    animation.start = animation.end = animation.pivot = {};
    animation.period = 0;
    animation.duration = 0;
    // ORIGINAL_BEHAVIOR: Tile collections and tagged single-step animations start with the range's
    // first texture and UV offset. A timed animation starts with its first frame's values.
    animation.activeTexture =
        definition->frames.empty() ? definition->first : definition->frames.front().texture;
    translate(animation.uv,
              definition->frames.empty() ? definition->startUv : definition->frames.front().offset);
    return true;
}

// I3D_SetAnimTextureCoords, TC_CreateStaticTextureAnimation. Linux 0x08083ad0, 0x080d1290 | Windows 0x004a3720
void TextureAnimations::setTextureCoords(SceneInstance& node, std::int16_t texture, const Basis& transform,
                                         Word clock) const {
    if (node.textures.empty()) {
        auto& animation = node.textures.emplace_back();
        // ORIGINAL_BEHAVIOR: The static constructor starts animation zero, retaining its cached image.
        // The supplied texture selects the material on which this transform is used.
        initialize(animation, 0, clock);
        animation.flags = TextureAnimationFlag::Static;
        animation.definition = -Word(texture);
        node.flags2 |= InstanceFlag2::HasTextureTransform;
    }
    node.textures.front().uv = transform;
}

// TC_AnimSetIndex. Linux 0x080d1020 | Windows 0x00515610
Word TextureAnimations::setIndex(std::span<InstanceTexture> animations, Word id, Word index) const {
    const auto* definition = find(id);
    if (!definition || definition->kind < TextureAnimationKind::SingleStep ||
        definition->kind > TextureAnimationKind::ArraySingleStep) {
        return 0;
    }
    auto animation =
        std::find_if(animations.begin(), animations.end(), [&](const auto& a) { return a.definition == id; });
    if (animation == animations.end()) {
        return 0;
    }
    Word count = definition->kind == TextureAnimationKind::TaggedSingleStep ? Word(definition->steps.size())
                 : definition->kind == TextureAnimationKind::ArraySingleStep
                     ? Word(definition->frames.size())
                     : definition->last - definition->first + 1;
    if (count <= 0 && definition->kind != TextureAnimationKind::SingleStep) {
        return 0;
    }
    animation->frameIndex = (index < 0 || index >= count) ? 0 : index;
    if (definition->kind == TextureAnimationKind::TaggedSingleStep) {
        animation->activeTexture = definition->steps[animation->frameIndex];
    } else if (definition->kind == TextureAnimationKind::ArraySingleStep) {
        select(*animation, *definition, animation->frameIndex);
    } else {
        animation->activeTexture = static_cast<std::int16_t>(definition->first + animation->frameIndex);
    }
    return animation->activeTexture;
}

// TC_RequestAnimationFrameStop. Linux 0x080d0fa0
bool TextureAnimations::requestFrameStop(InstanceTexture& animation) const {
    const auto* definition = find(animation.definition);
    if ((animation.flags & TextureAnimationFlag::Static) || !definition ||
        definition->kind != TextureAnimationKind::TaggedRestart || animation.frameIndex < 0) {
        return false;
    }
    for (std::size_t i = animation.frameIndex; i < definition->frames.size(); ++i) {
        if (definition->frames[i].flags & TATF_REINITLOOP) {
            animation.flags |= TextureAnimationFlag::RestartAtTag;
            return true;
        }
    }
    return false;
}

// TC_SetTextureAnimationRange. Linux 0x080cfd40 | Windows 0x00514670
void TextureAnimations::setRange(std::span<InstanceTexture> animations, Word tile, Word count) const {
    for (auto& animation : animations) {
        const auto* definition = find(animation.definition);
        if (animation.definition <= 0 || !definition || definition->kind != TextureAnimationKind::Movie ||
            definition->first == definition->last) {
            continue;
        }
        animation.flags |= TextureAnimationFlag::Reverse;
        animation.activeTexture = static_cast<std::int16_t>(definition->last - animation.frameIndex);
        setIdentity(animation.uv);
        if (!tile || count <= 0) {
            continue;
        }
        auto columns = Word(integerSquareRoot(count, count));
        if (!columns) {
            continue;
        }
        Word rows = count / columns;
        Word index = sub(tile, 1);
        animation.uv.rows[0][0] = fixedDiv(kFixedOne, wrap(std::int64_t(columns) * kFixedOne));
        animation.uv.rows[1][1] = fixedDiv(kFixedOne, wrap(std::int64_t(rows) * kFixedOne));
        animation.uv.rows[2][0] = fixedDiv(wrap(std::int64_t(index % columns) * kFixedOne),
                                           wrap(std::int64_t(columns) * kFixedOne));
        animation.uv.rows[2][1] =
            fixedDiv(wrap(std::int64_t(index / columns) * kFixedOne), wrap(std::int64_t(rows) * kFixedOne));
    }
}

// TC_SetTextureAnimationIndex. Linux 0x080cff70 | Windows 0x005148a0
void TextureAnimations::setMovieIndex(std::span<InstanceTexture> animations, Word index) const {
    for (auto& animation : animations) {
        const auto* definition = find(animation.definition);
        if (animation.definition <= 0 || !definition || definition->kind != TextureAnimationKind::Movie ||
            definition->first == definition->last) {
            continue;
        }
        animation.flags &= ~TextureAnimationFlag::Reverse;
        animation.activeTexture = static_cast<std::int16_t>(definition->first + animation.frameIndex);
        setIdentity(animation.uv);
        if (!index) {
            continue;
        }
        Word columns = fixedDiv(kFixedOne, definition->startUv.x);
        Word rows = fixedDiv(kFixedOne, definition->startUv.y);
        // ORIGINAL_DEVIATION: Keep the identity transform when either reciprocal is zero.
        // Both builds divide the tile index by the horizontal reciprocal without a zero check.
        if (!columns || !rows) {
            continue;
        }
        Word tile = sub(index, 1);
        animation.uv.rows[0][0] = fixedDiv(kFixedOne, columns);
        animation.uv.rows[1][1] = fixedDiv(kFixedOne, rows);
        // ORIGINAL_BUG: Tile division and modulo use the full reciprocal as an integer column count.
        animation.uv.rows[2][0] = fixedDiv(wrap(std::int64_t(tile % columns) * kFixedOne), columns);
        animation.uv.rows[2][1] = fixedDiv(wrap(std::int64_t(tile / columns) * kFixedOne), rows);
    }
}

// TC_AnimAnimate. Linux 0x080d02e0 | Windows 0x00514c50
bool TextureAnimations::update(InstanceTexture& animation, Word clock) const {
    if (animation.flags & TextureAnimationFlag::Static) {
        Word travel = animation.duration;
        Word period = animation.period < 0 ? sub(0, animation.period) : animation.period;
        if (!travel && !period) {
            return false;
        }
        if (travel && sub(clock, animation.startTime) < 0) {
            animation.startTime = clock;
        }
        if (period && sub(clock, animation.lastUpdate) < 0) {
            animation.lastUpdate = clock;
        }
        Word travelBase = animation.startTime;
        Word travelSpan = travel;
        Word rotationBase = animation.lastUpdate;
        // ORIGINAL_BEHAVIOR: Even negative translation durations wrap from the end clock.
        const Word pastEnd = sub(clock, add(animation.startTime, travel));
        if (travel && pastEnd >= 0) {
            travelBase = animation.startTime = sub(clock, pastEnd % travel);
        }
        if (period > 0 && sub(clock, rotationBase) >= period) {
            animation.lastUpdate = sub(clock, sub(clock, rotationBase) % period);
            // ORIGINAL_BUG: wrapping rotation also replaces the interpolation clock for this
            // call. Its angle still uses the previous rotation start and an unreduced phase.
            travelBase = animation.lastUpdate;
            travelSpan = period;
        }
        Vec3 delta{};
        if (travel && travelSpan) {
            delta = scaleRatio(animation.end - animation.start, sub(clock, travelBase), travelSpan);
        }
        if (!period) {
            translate(animation.uv, animation.start + delta);
            return false;
        }
        Basis left;
        Basis right;
        Basis rotation;
        Basis partial;
        translate(left, Vec3{} - animation.pivot);
        setIdentity(rotation);
        float radians = float(sub(clock, rotationBase)) / float(period) *
                        (animation.period > 0 ? 1.f : -1.f) * 6.2831855f;
        Word sine = truncateToWord(std::sin(double(radians)) * kFixedOne);
        Word cosine = truncateToWord(std::cos(double(radians)) * kFixedOne);
        rotation.rows[0][0] = rotation.rows[1][1] = cosine;
        rotation.rows[0][1] = -sine;
        rotation.rows[1][0] = sine;
        // ORIGINAL_BUG: rotating textures add only the translation delta, omitting start UV.
        translate(right, animation.pivot + delta);
        multiply(left, rotation, partial);
        multiply(partial, right, animation.uv);
        return false;
    }
    const auto* definition = find(animation.definition);
    if (!definition || definition->duration == 0 ||
        (definition->kind >= TextureAnimationKind::SingleStep &&
         definition->kind <= TextureAnimationKind::ArraySingleStep)) {
        return false;
    }
    if (definition->kind == TextureAnimationKind::Movie) {
        if (animation.definition > 0 && !animation.activeMovie) {
            if (startMovie) {
                startMovie(animation.activeTexture, *definition);
            }
            animation.activeMovie = definition->movie;
        }
        return false;
    }
    Word elapsed = sub(clock, animation.startTime);
    if (definition->kind == TextureAnimationKind::TaggedRestart) {
        if (animation.frameIndex < 0 || std::size_t(animation.frameIndex) >= definition->frames.size()) {
            return false;
        }
        const auto& frame = definition->frames[animation.frameIndex];
        Word end = add(animation.frameStartOffset, frame.delay);
        if (elapsed <= end) {
            return false;
        }
        // ORIGINAL_BEHAVIOR: even a long frame stall advances only one restartable frame per call.
        Word next = animation.frameIndex + 1;
        if ((animation.flags & TextureAnimationFlag::RestartAtTag) && (frame.flags & TATF_REINITLOOP)) {
            animation.flags &= ~TextureAnimationFlag::RestartAtTag;
            next = 0;
        } else if (std::size_t(next) >= definition->frames.size()) {
            return true;
        } else if (frame.flags & TATF_REINITLOOP) {
            animation.flags |= TextureAnimationFlag::StoppedAtTag;
            animation.frameStopTime = clock;
        }
        animation.frameStartOffset = end;
        select(animation, *definition, next);
        return false;
    }
    if (elapsed < 0) {
        animation.startTime = clock;
        elapsed = 0;
    }
    if (elapsed >= definition->duration) {
        bool pingPong = definition->kind == TextureAnimationKind::PingPong ||
                        definition->kind == TextureAnimationKind::TaggedPingPong;
        if (pingPong || definition->kind == TextureAnimationKind::Loop ||
            definition->kind == TextureAnimationKind::TaggedLoop) {
            if (definition->duration < 0) {
                return false;
            }
            Word cycles = elapsed / definition->duration;
            elapsed %= definition->duration;
            animation.startTime = sub(clock, elapsed);
            if (pingPong && (cycles & 1)) {
                animation.flags ^= TextureAnimationFlag::Reverse;
            }
        } else {
            if (definition->kind == TextureAnimationKind::TaggedOneShot && !definition->frames.empty()) {
                select(animation, *definition, Word(definition->frames.size()) - 1);
            } else {
                animation.frameIndex = definition->last - definition->first;
                animation.activeTexture = definition->last;
                translate(animation.uv, definition->endUv);
            }
            return true;
        }
    }
    bool reverse = (animation.flags & TextureAnimationFlag::Reverse) != 0;
    if (definition->frames.empty()) {
        Word first = reverse ? definition->last : definition->first;
        Word last = reverse ? definition->first : definition->last;
        // ORIGINAL_BUG: backwards playback also adds one to the signed texture delta.
        animation.frameIndex = mulDiv(last - first + 1, elapsed, definition->duration);
        animation.activeTexture = static_cast<std::int16_t>(first + animation.frameIndex);
        if (definition->flags & TADF_COORDS) {
            Vec3 difference =
                reverse ? definition->startUv - definition->endUv : definition->endUv - definition->startUv;
            // ORIGINAL_BUG: the range UV interpolation writes the delta without the starting offset.
            translate(animation.uv, scaleRatio(difference, elapsed, definition->duration));
        }
    } else {
        Word last = Word(definition->frames.size()) - 1;
        Word index = reverse ? last : 0;
        Word end = 0;
        for (;;) {
            end = add(end, definition->frames[index].delay);
            if (end >= elapsed || index == (reverse ? 0 : last)) {
                break;
            }
            index += reverse ? -1 : 1;
        }
        select(animation, *definition, index);
    }
    return false;
}

} // namespace x3fl::engine3d

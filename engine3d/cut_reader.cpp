#include "chunk_stream.hpp"
#include "cut_scene.hpp"
#include "load_workspace.hpp"

#include <algorithm>
#include <utility>

namespace x3fl::engine3d {
namespace {
using Bytes = std::span<const std::uint8_t>;
using types::EgoReader;

Word embeddedId(Word cutId, Word localId) {
    return wrap(100000LL * (std::int64_t(cutId) - 1) + localId);
}

std::optional<Cut> failed(Diagnostic report, const char* message) {
    if (report) {
        report(message);
    }
    return {};
}

// Linux 0x0808dec0 | Windows 0x004ac6b0
void finalizeKeys(MotionPath& path, Diagnostic report) {
    // ORIGINAL_BEHAVIOR: The finalize pass prepares position splines but skips the independent look-at target array.
    preparePositionKeys(path.position);
    prepareRotationKeys(path.rotation, report);
}

bool readConstraints(EgoReader& in, MotionPath& path) {
    Word count = in.integer();
    if (count < 0) {
        return false;
    }
    path.constraints.clear();
    for (Word i = 0; i < count && !in.failed(); ++i) {
        path.constraints.push_back({in.integer(), in.fixed()});
    }
    return !in.failed();
}

bool textEmbeddedBody(ChunkStream& stream, MotionPath& path, Word cutId, SceneResources& resources,
                      Diagnostic report) {
    path.bodyOrCutId = embeddedId(cutId, resources.resolveBody(path.resource));
    bool braced = stream.in.character("{") == '{';
    // ORIGINAL_BEHAVIOR: Brace scanning stops at the first delimiter, without balancing nested braces.
    auto length = stream.distanceTo(braced ? "}" : "{");
    if (!length) {
        return false;
    }
    if (!braced || !resources.bodyExists(path.bodyOrCutId)) {
        if (!resources.loadEmbeddedBody(path.bodyOrCutId, stream.remaining().first(*length), false, {}) &&
            report) {
            report("J3D_LoadCut2: unable to load embedded body");
        }
    }
    stream.advance(*length + (braced ? 1 : 0));
    return true;
}

bool textPathProperties(ChunkStream& stream, MotionPath& path, Cut& cut, SceneResources& resources,
                        Diagnostic report) {
    auto& in = stream.in;
    constexpr std::string_view kProperties = "CFENKMLTclbjfsp";
    while (!in.failed()) {
        switch (in.character(kProperties)) {
        case 'C':
            path.cockpit = in.integer();
            break;
        case 'F':
            path.parent = in.integer();
            break;
        case 'N':
            path.hasName = true;
            path.name = in.string();
            break;
        case 'K':
            if (!readConstraints(in, path)) {
                return false;
            }
            break;

        case 'M':
            // ORIGINAL_BEHAVIOR: The exported matrix is consumed and discarded.
            for (int i = 0; i < 9; ++i) {
                (void)in.fixed();
            }
            break;

        case 'L':
            if (!textEmbeddedBody(stream, path, cut.id, resources, report)) {
                return false;
            }
            break;

        case 'T': {
            path.events.clear();
            for (;;) {
                Word time = in.integer();
                if (time == -1) {
                    break;
                }
                if (in.failed() || path.events.size() == 100) {
                    return false;
                }
                path.events.push_back({time, in.string()});
            }
            break;
        }

        case 'b':
            break;
        case 'c':
            path.flags |= 1;
            break;
        case 'f':
            path.flags |= 0x20;
            break;
        case 'j':
            path.flags = (path.flags & ~0x40u) | 0x80;
            break;

        case 'l':
            path.flags |= 2;
            if (in.character("d") == 'd') {
                path.flags |= 4;
            } else if (in.character("p") == 'p') {
                path.flags |= 8;
            } else if (in.character("s") == 's') {
                path.flags |= 16;
            }
            break;

        case 'p':
            path.flags |= 0x100;
            break;
        case 's':
            path.flags |= 0x200;
            cut.flags |= 4;
            break;
        default:
            return true;
        }
    }
    return false;
}

bool binaryPath(ChunkStream& stream, Cut& cut, SceneResources& resources, CutLoadWorkspace& keys,
                Diagnostic report) {
    auto& in = stream.in;
    if (!stream.consume("PATH")) {
        return false;
    }
    MotionPath path;
    path.serial = in.integer();
    if (cut.version <= 5) {
        path.bodyOrCutId = in.integer();
    } else {
        path.resource = in.string();
    }
    path.cockpit = in.integer();
    path.parent = in.integer();
    path.flags = static_cast<std::uint32_t>(in.integer());
    if (cut.version <= 5) {
        path.flags |= 0x40;
    } else if (path.flags & 0x80) {
        path.bodyOrCutId = resources.resolveCut(path.resource);
    } else {
        path.flags |= 0x40;
        path.bodyOrCutId = resources.resolveBody(path.resource);
    }
    if (path.flags & 0x200) {
        cut.flags |= 4;
    }

    if (stream.consume("NAME")) {
        path.hasName = true;
        path.name = in.string();
        if (!stream.consume("/NAM")) {
            return false;
        }
    }
    if (stream.consume("CONS") && (!readConstraints(in, path) || !stream.consume("/CON"))) {
        return false;
    }
    auto body = stream.remaining();
    if (stream.consume("BOB1")) {
        path.bodyOrCutId = embeddedId(cut.id, path.bodyOrCutId);
        auto length = stream.distanceTo("/BOB");
        if (!length ||
            !resources.loadEmbeddedBody(path.bodyOrCutId, body.first(*length + 8), true, path.name)) {
            return false;
        }
        stream.advance(*length + 4);
    }
    Word events = in.integer();
    if (events < 0) {
        return false;
    }
    if (events) {
        if (!stream.consume("NOTE")) {
            return false;
        }
        for (Word i = 0; i < events && !in.failed(); ++i) {
            path.events.push_back({in.integer(), in.string()});
        }
        if (!stream.consume("/NOT")) {
            return false;
        }
    }
    Word states = in.integer();
    Word time = 0;
    if (states < 0) {
        return false;
    }
    keys.begin();
    if (states) {
        if (!stream.consume("STAT")) {
            return false;
        }
        for (Word i = 0; i < states; ++i) {
            auto flags = static_cast<std::uint32_t>(in.integer()) | 0x80u;
            if (!readPathState(in, flags, time, keys, report)) {
                return false;
            }
        }
        if (!stream.consume("/STA")) {
            return false;
        }
    }
    if (!stream.consume("/PAT")) {
        return false;
    }
    keys.finish(path);
    finalizeKeys(path, report);
    cut.paths.push_back(std::move(path));
    return true;
}
} // namespace

// Linux 0x0808fa60 | Windows 0x004ae0a0
std::optional<Cut> readTextCut(Bytes bytes, Word id, SceneResources& resources, Diagnostic report,
                               CutLoadWorkspace* workspace) {
    CutLoadWorkspace fallback;
    auto& keys = workspace ? *workspace : fallback;
    ChunkStream stream(bytes, false);
    auto& in = stream.in;
    in.skipWhitespaceAndComments();
    if (!stream.consume("VER:")) {
        return failed(report, "J3D_LoadCut2: version not found");
    }
    Cut cut;
    cut.id = id;
    cut.version = in.integer();
    if (in.failed()) {
        return failed(report, "J3D_LoadCut2: unable to load version");
    }
    while (in.character("P") == 'P') {
        if (cut.paths.size() == 4096) {
            return failed(report, "J3D_LoadCut2: path limit reached");
        }
        MotionPath path;
        path.bodyOrCutId = -99999;
        path.flags = 0x40;
        path.serial = in.integer();
        // ORIGINAL_BEHAVIOR: A missing B terminates the path loop and retains the preceding paths.
        if (in.character("B") != 'B') {
            break;
        }
        path.resource = in.string();
        if (!textPathProperties(stream, path, cut, resources, report)) {
            return failed(report, "J3D_LoadCut2: invalid path properties");
        }
        if (path.flags & 0x80) {
            path.bodyOrCutId = resources.resolveCut(path.resource);
        } else if (path.bodyOrCutId == -99999) {
            path.bodyOrCutId = resources.resolveBody(path.resource);
        }
        keys.begin();
        Word time = 0;
        while (in.character("{") == '{') {
            auto flags = cut.version <= 1 ? 1u : static_cast<std::uint32_t>(in.integer()) | 0x80u;
            if (!readPathState(in, flags, time, keys, report) || in.character("}") != '}') {
                return failed(report, "J3D_LoadCut2: invalid path state");
            }
        }
        keys.finish(path);
        finalizeKeys(path, report);
        cut.paths.push_back(std::move(path));
    }
    return cut;
}

// Linux 0x0808ec00 | Windows 0x004ad470
std::optional<Cut> readBinaryCut(Bytes bytes, Word id, SceneResources& resources, Diagnostic report,
                                 CutLoadWorkspace* workspace) {
    CutLoadWorkspace fallback;
    auto& keys = workspace ? *workspace : fallback;
    ChunkStream stream(bytes, true);
    if (!stream.consume("CUT1")) {
        return failed(report, "J3D_LoadCutBin: main cut chunk not found");
    }
    Cut cut;
    cut.id = id;
    if (stream.consume("INFO")) {
        cut.info = stream.in.string();
        if (!stream.consume("/INF")) {
            return failed(report, "J3D_LoadCutBin: unterminated info");
        }
    }
    cut.version = stream.in.integer();
    Word count = stream.in.integer();
    if (count < 0) {
        return failed(report, "J3D_LoadCutBin: invalid path count");
    }
    for (Word i = 0; i < count; ++i) {
        if (!binaryPath(stream, cut, resources, keys, report)) {
            return failed(report, "J3D_LoadCutBin: invalid path");
        }
    }
    if (!stream.consume("/CUT")) {
        return failed(report, "J3D_LoadCutBin: unterminated cut");
    }
    return cut;
}

} // namespace x3fl::engine3d

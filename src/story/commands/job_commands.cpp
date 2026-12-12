#include "job_commands.hpp"

#include "engine3d/assets/table_scenes.hpp"
#include "engine3d/scene/scene_graph.hpp"
#include "story/native/native_commands.hpp"

#include <algorithm>
#include <bit>

namespace x3fl::story {
namespace {
using namespace engine3d;

// J3D_FindPathByBodyOrCutId, J3D_FindPathBySerial (inlined). Linux 0x08092390, 0x080923e0 | Windows 0x004b00d0, 0x004b0100
Word findPath(const Cut& cut, Word key, bool bySerial) {
    for (std::size_t i = cut.paths.size(); i > 0; --i) {
        if ((bySerial ? cut.paths[i - 1].serial : cut.paths[i - 1].bodyOrCutId) == key) {
            return static_cast<Word>(i - 1);
        }
    }
    return -1;
}

// J3D_GetPathPosAndRot in B3D_SysCall, J3D_GetKeyRotation. Linux 0x080923e0, 0x080918c0 | Windows 0x004b0100, 0x004af7d0
Value positionAndRotation(const MotionPath& path, bool last, const Value* transform) {
    const auto array = transform ? transform->getIf<ArrayRef>() : std::nullopt;
    auto input = [&](std::size_t i) -> Word {
        return array && *array && i < (*array)->elements.size() ? inlineWord((*array)->elements[i]) : 0;
    };
    Vec3 position{input(0), input(1), input(2)};
    Basis rotation;
    fromEuler(rotation, {input(3), input(4), input(5)});
    // ORIGINAL_BUG: The last-position branch indexes by rotation count, and vice versa.
    // ORIGINAL_DEVIATION: Retail can read beyond a key track.
    // Raise a Story format error when the selected index is out of bounds.
    if (!path.position.empty()) {
        auto i = last ? path.rotation.size() - 1 : 0;
        if (i >= path.position.size()) {
            throw StoryFormatError("J3D last position key index is outside its track");
        }
        position = position + transformByColumns(path.position[i].position, rotation);
    }
    if (!path.rotation.empty()) {
        auto i = last ? path.position.size() - 1 : 0;
        if (i >= path.rotation.size()) {
            throw StoryFormatError("J3D last rotation key index is outside its track");
        }
        const auto& key = path.rotation[i];
        Basis keyRotation;
        if (key.flags & 2) {
            fromQuaternion(keyRotation, key.quaternion);
        } else {
            fromEuler(keyRotation, key.euler);
        }
        multiply(keyRotation, rotation, rotation);
    }
    auto angles = toEuler(rotation);
    auto out = makeArray();
    out->elements = {position.x, position.y, position.z, angles.alpha, angles.beta, angles.gamma};
    return out;
}

} // namespace

// B3D_SysCall, J3D arms. Linux 0x080923e0 | Windows 0x004b0100
std::optional<NativeResult> dispatchJobCommand(engine3d::SceneGraph& graph, engine3d::TableScenes& cuts,
                                               std::uint16_t command, std::span<const Value> args,
                                               TaskId caller) {
    const auto sceneCommand = static_cast<SceneCommand>(command);
    if (sceneCommand < J3D_GetNumPaths || sceneCommand > J3D_JobPlayAsyncS) {
        return {};
    }
    Value result = engine3d::Word{0};
    const auto wordArgument = [&](std::size_t index) { return nativeInlineWord(args, index); };
    auto action = NativeAction::Return;
    switch (sceneCommand) {
    case J3D_GetNumPaths:
    case J3D_GetPathBody:
    case J3D_GetPathCut:
    case J3D_GetPathSerial:
    case J3D_GetPathFather:
    case J3D_GetPathFlags:
    case J3D_GetPathPosAndRot:
    case J3D_GetPathName: {
        auto* cut = cuts.loadCut(wordArgument(0));
        if (!cut) {
            break;
        }
        if (sceneCommand == J3D_GetNumPaths) {
            result = static_cast<Word>(cut->paths.size());
            break;
        }
        auto index = wordArgument(1);
        if (index < 0 || static_cast<std::size_t>(index) >= cut->paths.size()) {
            break;
        }
        const auto& path = cut->paths[index];
        switch (sceneCommand) {
        case J3D_GetPathBody:
            if (path.flags & 0x40) {
                result = path.bodyOrCutId;
            }
            break;
        case J3D_GetPathCut:
            if (path.flags & 0x80) {
                result = path.bodyOrCutId;
            }
            break;
        case J3D_GetPathSerial:
            result = path.serial;
            break;
        case J3D_GetPathFather:
            result = path.parent;
            break;
        case J3D_GetPathFlags:
            result = std::bit_cast<Word>(path.flags);
            break;
        case J3D_GetPathPosAndRot:
            result = positionAndRotation(path, wordArgument(2) != 0, args.size() > 3 ? &args[3] : nullptr);
            break;
        case J3D_GetPathName:
            if (path.hasName || !path.name.empty()) {
                result = path.name;
            }
            break;
        default:
            break;
        }
        break;
    }

    case J3D_FindPath:
        // ORIGINAL_BEHAVIOR: The script receives 1 for any match, even at path index 0.
        if (auto* cut = cuts.loadCut(wordArgument(0))) {
            result = Word(story::findPath(*cut, wordArgument(1), false) >= 0);
        }
        break;
    case J3D_LoadCut:
        result = Word(cuts.loadCut(wordArgument(0)) != nullptr);
        break;
    case J3D_FreeCut:
        cuts.freeCut(wordArgument(0));
        break;
    case J3D_SetCutPos:
        if (auto* cut = cuts.findLoadedCut(wordArgument(0))) {
            setCutPosition(*cut, {wordArgument(1), wordArgument(2), wordArgument(3)});
        }
        break;

    case J3D_JobStart:
    case J3D_JobStartS:
    case J3D_JobPlay:
    case J3D_JobPlayS:
    case J3D_JobPlayAsync:
    case J3D_JobPlayAsyncS: {
        auto* node = graph.find(wordArgument(0));
        if (!node) {
            break;
        }
        auto* cut = cuts.loadCut(wordArgument(1));
        if (!cut) {
            break;
        }
        // ORIGINAL_BEHAVIOR: Both asynchronous variants compare serials, including J3D_JobPlayAsync.
        const bool serial = sceneCommand != J3D_JobStart && sceneCommand != J3D_JobPlay;
        auto index = story::findPath(*cut, wordArgument(2), serial);
        const bool ranged = sceneCommand >= J3D_JobPlay;
        if (index < 0 || !graph.jobs.start(*node, *cut, index, ranged ? wordArgument(3) : 0,
                                           ranged ? wordArgument(4) : 0)) {
            break;
        }
        if (node->jobFlags & engine3d::JobFlag::Stopped) {
            result = Word{11};
        } else if (sceneCommand == J3D_JobPlayAsync || sceneCommand == J3D_JobPlayAsyncS) {
            result = Word{1};
        } else {
            node->jobFlags |= engine3d::JobFlag::ReplyPending;
            node->replyEngine = NativeGroup::SE;
            node->replyCookie = caller;
            action = NativeAction::Wait;
        }
        break;
    }

    case J3D_JobStop:
        if (auto* node = graph.find(wordArgument(0))) {
            graph.jobs.stop(*node);
        }
        break;
    case J3D_JobGetRemainingTime:
        if (auto* node = graph.find(wordArgument(0))) {
            result = graph.jobs.remaining(*node);
        }
        break;
    case J3D_TakeAlloc:
        if (auto* take = graph.createTake()) {
            result = take->id;
        }
        break;

    case J3D_TakeStart: {
        if (args.size() != 3 && args.size() != 4) {
            break;
        }
        auto* camera = args.size() == 4 ? graph.find(wordArgument(3)) : nullptr;
        if (args.size() == 4 && (!camera || !(camera->flags & InstanceFlag::Camera))) {
            break;
        }
        auto* take = graph.findTake(wordArgument(0));
        if (!take) {
            break;
        }
        auto* cut = cuts.loadCut(wordArgument(1));
        if (!cut) {
            break;
        }
        auto* scene = graph.findScene(wordArgument(2));
        if (scene && graph.startTake(*take, *cut, *scene, camera)) {
            take->replyEngine = NativeGroup::SE;
            take->replyCookie = caller;
            action = NativeAction::Wait;
        }
        break;
    }

    case J3D_TakeStop:
        if (auto* take = graph.findTake(wordArgument(0)); take && take->state == 2) {
            graph.jobs.stopTake(*take);
        }
        break;
    case J3D_TakeFree:
        if (auto* take = graph.findTake(wordArgument(0))) {
            graph.destroy(*take);
        }
        break;
    default:
        return {};
    }
    return NativeResult{action, std::move(result)};
}

} // namespace x3fl::story

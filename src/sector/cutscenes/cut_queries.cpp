#include "cutscene_takes.hpp"
#include "game/data.hpp"
#include "sector/commands/command_args.hpp"
#include "sector/sector_world.hpp"
#include "story/native/native_commands.hpp"
#include "types/type_queries.hpp"

#include <algorithm>

namespace x3fl::sector {
using namespace engine3d;

namespace {

std::optional<types::TypeId> pathType(const GameData& game, const MotionPath& p) {
    if (p.bodyOrCutId && !p.position.empty() && !p.rotation.empty()) {
        return types::typeFromBody(game.objects, p.bodyOrCutId);
    }
    return {};
}

Basis orientation(Vec3 angles) {
    Basis result;
    fromEuler(result, {angles.x, angles.y, angles.z});
    return result;
}

} // namespace

// SA_SysCall, object cut creation and debris search arms. Linux 0x08124060 | Windows 0x0046a640
std::optional<story::NativeResult> CutsceneTakes::dispatchCutQuery(std::uint16_t command,
                                                                   std::span<const story::Value> args) {
    auto op = static_cast<story::SectorCommand>(command);
    if (op != story::SA_CreateObjectCutScene && op != story::SA_FindIndexInCut &&
        op != story::SA_GetTypePosAndDirectionInCut && op != story::SA_GetSubTypeFormCutIndex &&
        op != story::SA_FindNearestRockInDebris) {
        return {};
    }
    detail::Arguments a{args};
    auto& game = world_.data;
    story::Value result = Word{0};
    if (op == story::SA_CreateObjectCutScene) {
        // ORIGINAL_BEHAVIOR: Both builds fetch the third argument as a string. The scene builder never uses it.
        auto* root = world_.buildObjectCutScene(a[0], game.graph.find(a[1]), world_.find(a[3]));
        if (root) {
            result = root->id;
        }
    } else if (op == story::SA_FindNearestRockInDebris) {
        auto* cluster = world_.find(a[0]);
        if (world_.find(a[1]) && a[2] >= -1 && cluster && cluster->type == MainType::Debris &&
            (cluster->flags2 & SectorObject::HighDetail) && cluster->parent) {
            // ORIGINAL_BEHAVIOR: The query only checks that its reference object exists.
            // The last matching asteroid in the list wins; a pending deletion then suppresses it.
            const SectorObject* pick = nullptr;
            for (auto* rock : cluster->parent->children[unsigned(MainType::Asteroid)]) {
                if (rock->creationParent == cluster && (a[2] == -1 || rock->subtype == a[2])) {
                    pick = rock;
                }
            }
            if (pick && !(pick->flags & SectorObject::PendingRemoval)) {
                result = pick->id;
            }
        }
    } else {
        const int density = a[op == story::SA_FindIndexInCut                ? 5
                              : op == story::SA_GetTypePosAndDirectionInCut ? 4
                                                                            : 3];
        auto model = world_.debrisTypeAtDensity(
            {static_cast<MainType>(a[0]), static_cast<std::int16_t>(a[1])}, density);
        const auto cutId = types::sceneId(game.objects, model);
        auto* cut = cutId != 0 && cutId != -1 ? game.scenes.loadCut(cutId) : nullptr;
        if (op == story::SA_GetSubTypeFormCutIndex || op == story::SA_FindIndexInCut) {
            result = Word{-1};
        }
        if (cut && op == story::SA_FindIndexInCut) {
            auto first = args.size() > 6 ? add(a[6], 1) : 0;
            const auto main = static_cast<MainType>(a[2]);
            const auto subType = static_cast<std::int16_t>(a[3]);
            const bool nearest = args.size() > 7;
            Vec3 offset{};
            Vec3 reference{};
            Basis basis{};
            if (nearest) {
                offset = a.triple(4, 0);
                basis = orientation(a.triple(4, 3));
                reference = a.triple(7, 0);
            }
            Word bestDistance = -1;
            for (int i = first; i >= 0 && std::size_t(i) < cut->paths.size(); ++i) {
                const auto& path = cut->paths[i];
                auto type = pathType(game, path);
                if (!type || type->main != main || (subType != -1 && type->sub != subType)) {
                    continue;
                }
                if (nearest) {
                    auto pos = offset + transformByColumns(path.position.back().position, basis);
                    auto distance = maxAbs(pos - reference);
                    // ORIGINAL_BEHAVIOR: Equal distances prefer the later path.
                    if (bestDistance != -1 && bestDistance < distance) {
                        continue;
                    }
                    bestDistance = distance;
                    result = i;
                } else {
                    // ORIGINAL_BEHAVIOR: Each match gets a one-in-five chance to end the search.
                    // If all draws fail, the last matching path wins.
                    result = i;
                    if (!world_.randomInteger(5)) {
                        break;
                    }
                }
            }
        } else if (cut && a[2] >= 0 && std::size_t(a[2]) < cut->paths.size()) {
            const auto& path = cut->paths[a[2]];
            auto type = pathType(game, path);
            if (type && op == story::SA_GetSubTypeFormCutIndex) {
                result = static_cast<std::int16_t>(type->sub);
            } else if (type && op == story::SA_GetTypePosAndDirectionInCut) {
                auto basis = orientation(a.triple(3, 3));
                auto pos = a.triple(3, 0) + transformByColumns(path.position.back().position, basis);
                Basis local;
                const auto& key = path.rotation.back();
                if (key.flags & 2) {
                    fromQuaternion(local, key.quaternion);
                } else {
                    fromEuler(local, key.euler);
                }
                multiply(local, basis, local);
                auto angles = toEuler(local);
                auto pose = story::makeArray();
                pose->elements = {pos.x, pos.y, pos.z, angles.alpha, angles.beta, angles.gamma};
                result = std::move(pose);
            }
        }
    }
    return story::NativeResult{story::NativeAction::Return, std::move(result)};
}

} // namespace x3fl::sector

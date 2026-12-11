#include "../client/client_state.hpp"
#include "body_store.hpp"
#include "table_scenes.hpp"

#include <algorithm>

namespace x3fl::engine3d {
namespace {
// SA_SetComponents. Linux 0x080e8070 | Windows 0x0043df90
void setComponents(types::ComponentGroups& groups, const ModelBody& body, const ResourceCatalog& catalog,
                   Diagnostic report) {
    if (body.meshes.empty()) {
        return;
    }
    const auto& mesh = body.meshes.front();
    std::array<std::vector<types::Component>, 3> found;
    constexpr std::array<unsigned, 3> kPartFlags{MeshPart::LaserMount, MeshPart::CockpitPosition,
                                                 MeshPart::DockingPosition};
    constexpr std::array<const char*, 3> kLabels{"lasers", "cockpits", "docking positions"};
    for (const auto& part : mesh.parts) {
        for (std::size_t kind = 0; kind < found.size(); ++kind) {
            if (!(part.flags & kPartFlags[kind])) {
                continue;
            }
            if (found[kind].size() == 50) {
                if (report) {
                    report(("SA_SetComponents: Too many " + std::string(kLabels[kind]) + " in body " +
                            std::to_string(body.id))
                               .c_str());
                }
                client::P_Leave(40);
            }
            auto& entry = found[kind].emplace_back();
            auto center = part.boundsCenter;
            if (kind == 2) {
                center.z = sub(center.z, part.halfExtent.z);
            }
            entry.position = {center.x, center.y, center.z};
            if (kind == 2) {
                continue;
            }
            const unsigned faceFlag = kind == 0 ? 0x20 : 0x40;
            for (const auto& group : part.groups) {
                auto face =
                    std::ranges::find_if(group.faces, [&](const auto& f) { return f.flags & faceFlag; });
                if (face == group.faces.end() || unsigned(face->vertices[0]) >= mesh.vertices.size()) {
                    continue;
                }
                // ORIGINAL_BEHAVIOR: Each group contributes its first matching face. Later groups replace the direction.
                auto normal = unpack(mesh.vertices[face->vertices[0]].normal);
                entry.flags = 1;
                entry.direction = {normal.x, normal.y, normal.z};
            }
        }
    }
    for (std::size_t kind = 0; kind < found.size(); ++kind) {
        if (!found[kind].empty()) {
            groups[kind].push_back({{catalog.bodyFilename(body.id, false), body.id}, std::move(found[kind])});
        }
    }
}
}

// Component collection in SA_LoadTypeDefinitions. Linux 0x080e9780 | Windows 0x0043e710
void TableScenes::scanComponentBodies(types::ComponentGroups& groups, std::unordered_set<Word>& seen,
                                      Word bodyId, Word cutId) {
    auto* store = dynamic_cast<BodyStore*>(meshBackend);
    if (!store) {
        return;
    }
    auto load = [&](Word id) -> ModelBody* {
        if (id < 0 || seen.contains(id)) {
            return nullptr;
        }
        if (seen.size() == 10000) {
            if (report) {
                report("SA_LoadObjectDB: Too many bodies to search for components!");
            }
            client::P_Leave(40);
        }
        seen.insert(id);
        auto* body = store->load(id);
        if (body) {
            setComponents(groups, *body, catalog_, report);
        }
        return body;
    };
    if (cutId <= 0) {
        if (auto* body = load(bodyId)) {
            store->release(*body);
        }
        return;
    }
    auto* cut = loadCut(cutId);
    if (!cut) {
        return;
    }
    constexpr std::array<unsigned, 5> kDefaultState{0, 0, 3, 0, 0};
    for (auto& path : cut->paths) {
        Word id = path.bodyOrCutId;
        if (!load(id)) {
            continue;
        }
        for (unsigned kind = 0; kind < types_.dummies.size(); ++kind) {
            for (auto& dummy : types_.dummies[kind]) {
                if (idOf(dummy.body) != id) {
                    continue;
                }
                Word childId = idOf(dummy.states[kDefaultState[kind]]);
                auto* child = loadCut(childId);
                if (!child) {
                    continue;
                }
                for (auto& part : child->paths) {
                    if (auto* body = load(part.bodyOrCutId)) {
                        store->release(*body);
                    }
                }
                freeCut(childId);
            }
        }
        if (auto* body = store->find(id)) {
            store->release(*body);
        }
    }
    freeCut(cutId);
}
} // namespace x3fl::engine3d

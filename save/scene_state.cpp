#include "scene_state.hpp"

#include "../audio/sound_flags.hpp"
#include "../engine3d/scene_flags.hpp"
#include "../engine3d/texture_animations.hpp"
#include "../game/profile.hpp"
#include "../system/hash_table.hpp"

#include <algorithm>
#include <limits>
#include <unordered_set>

namespace x3fl::save {
namespace {
using Word = SceneWord;

struct Record {
    Reader* in;
    Writer* out;

    template <class T> void field(T& value) {
        if (in) {
            value = static_cast<T>(in->u32());
        } else {
            out->u32(static_cast<std::uint32_t>(value));
        }
    }

    template <class T, std::size_t N> void field(std::array<T, N>& array) {
        for (auto& item : array) {
            field(item);
        }
    }

    template <class... T> void fields(T&... values) {
        (field(values), ...);
    }

    void padding(int words) {
        // ORIGINAL_DEVIATION: Retail writes unused stack words into packed records. Write zero in those fields.
        Word discarded{};
        for (int i = 0; i < words; ++i) {
            field(discarded);
        }
    }
};

std::string_view cstring(std::string_view s) {
    return s.substr(0, s.find('\0'));
}

void textureFields(Record io, TextureAnimation& animation) {
    io.fields(animation.definition, animation.startTime, animation.lastUpdate, animation.flags,
              animation.frameStartOffset, animation.frameStopTime, animation.activeMovie, animation.startUv,
              animation.endUv, animation.translationDuration, animation.rotationPivot,
              animation.rotationPeriod, animation.frameIndex, animation.uvTransform);
}

// Linux 0x080cfa30 | Windows 0x00514460 (TC_WriteAnimations)
void writeTexture(Writer& out, TextureAnimation& animation, const SceneSaveHost& host) {
    textureFields({nullptr, &out}, animation);
    if (animation.flags & engine3d::TextureAnimationFlag::Static) {
        auto name = cstring(
            host.textureName(static_cast<std::uint16_t>(0u - static_cast<unsigned>(animation.definition))));
        // ORIGINAL_BUG: The filename length wraps to one byte before writing the name.
        auto length = static_cast<std::uint8_t>(name.size());
        out.u8(length);
        out.cookie(name.substr(0, length));
    }
}

// Linux 0x080cec40 | Windows inlined in TC_ReadAnimations 0x00514240
bool updateActiveTexture(TextureAnimation& animation, const SceneSaveHost& host) {
    if (animation.flags & engine3d::TextureAnimationFlag::Static) {
        animation.activeTexture =
            static_cast<std::uint16_t>(0u - static_cast<unsigned>(animation.definition));
        return true;
    }
    // ORIGINAL_DEVIATION: Reject the load if a mod removed the definition or shortened its
    // frame table past the saved index. Retail uses both indices without checking them.
    auto range = host.textureFrames(animation.definition);
    if (!range) {
        return false;
    }
    if (range->timedTextureIds) {
        if (static_cast<std::size_t>(animation.frameIndex) >= range->timedTextureIds->size()) {
            return false;
        }
        animation.activeTexture = (*range->timedTextureIds)[animation.frameIndex];
    } else {
        auto frame = static_cast<std::uint16_t>(animation.frameIndex);
        animation.activeTexture = static_cast<std::uint16_t>(
            animation.flags & engine3d::TextureAnimationFlag::Reverse ? range->last - frame
                                                                      : range->first + frame);
    }
    return true;
}

// Linux 0x080cf780 | Windows 0x00514240 (TC_ReadAnimations)
bool readTexture(Reader& in, TextureAnimation& animation, SceneSaveHost& host) {
    textureFields({&in, nullptr}, animation);
    if (animation.flags & engine3d::TextureAnimationFlag::Static) {
        auto length = in.u8();
        if (length) {
            auto name = in.bytes(length);
            if (!in.good()) {
                return false;
            }
            animation.definition =
                -host.resolveTexture(cstring({reinterpret_cast<const char*>(name.data()), name.size()}));
        }
    }
    if (!in.good()) {
        return false;
    }
    return updateActiveTexture(animation, host);
}

void cameraFields(Record io, CameraState& camera) {
    io.fields(camera.flags, camera.accumulatedRoll, camera.yMin, camera.yMax, camera.xMin, camera.xMax,
              camera.focus, camera.priority, camera.backgroundColor, camera.dustScale, camera.dustRotation,
              camera.aspectX, camera.aspectY, camera.previousFrameTime, camera.previousPosition,
              camera.previousRotation, camera.forwardVelocity, camera.fogRgb, camera.fogStart, camera.fogEnd,
              camera.causticId, camera.fade, camera.environmentSource);
}

struct InstanceLengths {
    Word children{};
    Word textures{};
    std::uint32_t name{};
};

void instanceFields(Record io, SceneInstance& instance, InstanceLengths& lengths) {
    // B3D_SaveInst. TC 0x00479010 and AP 0x00478690 pack 480 bytes. FL 0x00491cf0
    // adds a quality word and aligns the job orientation, bringing the record to 496 bytes.
    const bool fl = gameEdition() == GameEdition::FL;
    Word flags = instance.flags & ~static_cast<Word>(engine3d::InstanceFlag::DeviceEnabled);
    Word soundFlags = instance.soundFlags & ~static_cast<Word>(audio::SceneSoundFlag::ChannelAllocated);
    Word soundChannel = -1;
    io.fields(instance.id, instance.field08, lengths.children, instance.parentId, instance.sceneId,
              instance.position, instance.rotation, instance.size, instance.scale, instance.motionAngles,
              instance.scaledSize, instance.worldPosition, instance.worldRotation, instance.cameraPosition,
              instance.cameraVelocity, instance.soundVelocity, instance.soundPriority, instance.soundVolume,
              instance.appliedSoundVolume, flags, instance.flags2, soundFlags,
              instance.soundReferenceDistance, instance.alphaOverride);
    if (fl) {
        io.field(instance.qualityModifier);
    }
    io.fields(instance.bodyId, instance.soundId, soundChannel, instance.bodyPartIndex, instance.lightColor);
    io.padding(2);
    io.fields(instance.lightRange, instance.lightAttenuation, instance.shadowRange, instance.cutIndex,
              instance.cutFlags, instance.field180, instance.lensflareType, instance.overrideEffect,
              lengths.textures, instance.lensflareAttenuation, instance.collisionMesh, instance.renderPass,
              lengths.name, instance.colorModifier, instance.skin, instance.detailLevel,
              instance.detailThreshold, instance.jobStart, instance.jobUpdate, instance.pathStart,
              instance.pathEnd, instance.frameEvent, instance.jobFlags, instance.linkedJobInstance);
    if (fl) {
        io.padding(3);
    }
    io.fields(instance.jobOrientation, instance.jobVector1f0, instance.jobVector200);
    io.padding(2);
    io.fields(instance.jobFields210, instance.replyEngine, instance.replyCall, instance.cutId,
              instance.pathIndex, instance.cockpit, instance.speechMarker);
    io.padding(2);
    if (io.in) {
        instance.flags = flags;
        instance.soundFlags = soundFlags;
        instance.soundChannel = soundChannel;
    }
}

// Linux 0x08070b30 | Windows 0x00491cf0 (B3D_SaveInst)
bool writeInstance(Writer& out, SceneInstance& instance, SceneSaveHost& host) {
    auto name = instance.name ? cstring(*instance.name) : std::string_view{};
    InstanceLengths n{out.checkedCount(instance.children.size()), out.checkedCount(instance.textures.size()),
                      instance.name ? out.checkedSize(name.size(), UINT32_MAX - 1) + 1 : 0};
    instanceFields({nullptr, &out}, instance, n);
    for (auto& texture : instance.textures) {
        writeTexture(out, texture, host);
    }
    if (instance.flags & engine3d::InstanceFlag::Camera) {
        if (!instance.camera) {
            return false;
        }
        auto& camera = *instance.camera;
        cameraFields({nullptr, &out}, camera);
        if (camera.causticId && camera.caustic) {
            writeTexture(out, *camera.caustic, host);
        }
    }
    if (instance.name) {
        out.cookie(name);
        out.u8(0);
    }
    return out.good();
}

// Linux 0x08071c40 | Windows 0x00493000 (B3D_LoadInst)
bool readInstance(Reader& in, SceneInstance& instance, InstanceLengths& lengths, RendererPlatform platform,
                  SceneSaveHost& host) {
    instanceFields({&in, nullptr}, instance, lengths);
    for (Word i = 0; i < lengths.textures; ++i) {
        if (!readTexture(in, instance.textures.emplace_back(), host)) {
            return false;
        }
    }
    instance.flags2 = (instance.flags2 & ~InstanceSaveFlag::ReferencedOnLoad) | InstanceSaveFlag::NewlyLoaded;
    if (instance.soundId) {
        host.setBodySound(instance);
    }
    if (instance.flags & engine3d::InstanceFlag::Camera) {
        auto& c = instance.camera.emplace();
        cameraFields({&in, nullptr}, c);
        if (c.causticId && !readTexture(in, c.caustic.emplace(), host)) {
            return false;
        }
        // ORIGINAL_BEHAVIOR: [port] Linux widens this exact legacy viewport when loading. Windows leaves it as saved.
        if (platform == RendererPlatform::LinuxGL && c.xMin == 200 && c.xMax == 65336) {
            c.xMin = 0;
            c.xMax = 65536;
        }
    }
    if (lengths.name) {
        auto bytes = in.bytes(lengths.name);
        if (!in.good()) {
            return false;
        }
        instance.name.emplace(cstring({reinterpret_cast<const char*>(bytes.data()), bytes.size()}));
    }
    if (!in.good()) {
        return false;
    }
    if (instance.flags & engine3d::InstanceFlag::CollisionBox) {
        host.makeCollisionBox(instance);
    }
    return true;
}

bool writeRoots(Writer& out, const std::vector<Word>& roots, SceneState& state, SceneSaveHost& host,
                bool filterRoots) {
    std::vector<Word> pending;
    std::unordered_set<Word> visited;
    for (Word root : roots) {
        auto found = state.instances.find(root);
        if (found == state.instances.end()) {
            return false;
        }
        if (filterRoots && (found->second.flags2 & InstanceSaveFlag::OmitFromSave)) {
            continue;
        }
        pending.push_back(root);
        while (!pending.empty()) {
            Word id = pending.back();
            pending.pop_back();
            auto item = state.instances.find(id);
            if (item == state.instances.end() || !visited.insert(id).second) {
                return false;
            }
            auto& instance = item->second;
            if (!writeInstance(out, instance, host)) {
                return false;
            }
            // ORIGINAL_BEHAVIOR: Children inherit their root’s inclusion in the save, even if individually excluded.
            pending.insert(pending.end(), instance.children.rbegin(), instance.children.rend());
        }
    }
    return true;
}

bool readRoots(Reader& in, Word count, SceneState& sceneState, std::vector<Word>& loadOrder,
               SceneSaveHost& host) {
    // B3D_LoadInst registered each node detached in preorder. Parent and scene
    // IDs, rather than the enclosing record, determine its final list.
    std::int64_t pending = count;
    while (pending > 0) {
        SceneInstance instance;
        InstanceLengths n;
        if (!readInstance(in, instance, n, sceneState.platform, host)) {
            return false;
        }
        Word id = instance.id;
        auto [it, inserted] = sceneState.instances.emplace(id, std::move(instance));
        if (!inserted) {
            return false;
        }
        loadOrder.push_back(id);
        if (it->second.cutId) {
            host.loadCut(it->second.cutId);
        }
        pending += std::int64_t(std::max(n.children, 0)) - 1;
    }
    return true;
}

void mark(SceneState& sceneState, Word id) {
    if (id) {
        auto found = sceneState.instances.find(id);
        if (found != sceneState.instances.end()) {
            found->second.flags2 |= InstanceSaveFlag::ReferencedOnLoad;
        }
    }
}

void linkInstances(SceneState& sceneState, const std::vector<Word>& order) {
    std::unordered_map<Word, SavedScene*> byId;
    for (auto& scene : sceneState.scenes) {
        byId[scene.id] = &scene;
    }
    for (Word id : order) {
        auto& inst = sceneState.instances.at(id);
        auto scene = byId.find(inst.sceneId);
        auto parent = sceneState.instances.find(inst.parentId);
        bool hasScene = inst.sceneId && scene != byId.end();
        if (hasScene && (inst.flags & engine3d::InstanceFlag::Camera)) {
            scene->second->cameras.push_back(id);
            inst.flags2 |= InstanceSaveFlag::ReferencedOnLoad;
        } else if (inst.parentId && parent != sceneState.instances.end()) {
            parent->second.children.push_back(id);
            inst.flags2 |= InstanceSaveFlag::ReferencedOnLoad;
        } else if (!inst.parentId && hasScene) {
            scene->second->roots.push_back(id);
            inst.flags2 |= InstanceSaveFlag::ReferencedOnLoad;
        } else {
            sceneState.detached.push_back(id);
        }
        mark(sceneState, inst.linkedJobInstance);
        if (inst.camera) {
            mark(sceneState, inst.camera->environmentSource);
        }
    }
    mark(sceneState, sceneState.firstLight);
    mark(sceneState, sceneState.lensflareProbe);
}

Word rootCount(Writer& out, const std::vector<Word>& roots, const SceneState& sceneState) {
    auto count = std::count_if(roots.begin(), roots.end(), [&](Word id) {
        auto it = sceneState.instances.find(id);
        return it != sceneState.instances.end() && !(it->second.flags2 & InstanceSaveFlag::OmitFromSave);
    });
    return out.checkedCount(count);
}

Word scaleWord(float scale) {
    float scaled = (scale * 10000.0f) * 65536.0f;
    if (!(scaled >= -2147483648.0f && scaled < 2147483648.0f)) {
        return std::numeric_limits<Word>::min();
    }
    return static_cast<Word>(scaled);
}

void takeFields(Record io, SceneTake& take, Word& count) {
    io.fields(take.id, take.cutId, take.callbackGroup, take.callbackCookie, count);
    io.padding(2);
    io.fields(take.sceneId, take.cameraId, take.position, take.rotation, take.velocity, take.field70,
              take.state);
}
} // namespace

// Linux 0x08082a40 | Windows 0x004a2930 plus the caller's load mark
InstanceRef SceneState::restoreInstance(Word id) {
    auto it = instances.find(id);
    if (!id || it == instances.end()) {
        return {};
    }
    it->second.flags2 |= InstanceSaveFlag::ReferencedOnLoad;
    return {id, static_cast<std::uint32_t>(it->second.flags2)};
}

// Linux 0x08082b00 | Windows 0x004a2970 plus the caller's load mark
CameraRef SceneState::restoreCamera(Word id) {
    auto it = instances.find(id);
    if (it == instances.end() || !(it->second.flags & engine3d::InstanceFlag::Camera)) {
        return {};
    }
    it->second.flags2 |= InstanceSaveFlag::ReferencedOnLoad;
    return {id};
}

// Linux 0x08084f30 | Windows 0x004a4ef0 (B3DB_FindScene)
SceneRef SceneState::restoreScene(Word id) const {
    return {std::any_of(scenes.begin(), scenes.end(), [id](const auto& s) { return s.id == id; }) ? id : 0};
}

// Linux 0x08091ac0 | Windows 0x004afa10 (J3D_TakeFind)
TakeRef SceneState::restoreTake(Word id) const {
    return {std::any_of(takes.begin(), takes.end(), [id](const auto& take) { return take.id == id; }) ? id
                                                                                                      : 0};
}

// Linux 0x08083100 | Windows 0x004a2d90 (B3DB_FinishLoadedInstances)
void finishLoadedInstances(SceneState& sceneState, SceneSaveHost& host) {
    system::HashTable<bool> registered;
    for (Word id : sceneState.registrationOrder) {
        registered.add(id, true);
    }
    std::unordered_set<Word> removed;
    for (Word next = registered.nextKey(); next;) {
        Word key = next;
        next = registered.nextKey(key);
        auto it = sceneState.instances.find(key);
        if (it == sceneState.instances.end()) {
            continue;
        }
        if ((it->second.flags2 & InstanceSaveFlag::LoadMarks) != InstanceSaveFlag::NewlyLoaded) {
            it->second.flags2 &= ~InstanceSaveFlag::LoadMarks;
            host.clearLoadMarks(it->second);
            continue;
        }
        // B3D_FreeInst recursively removes children from the same table being traversed.
        std::vector<Word> pending{key};
        while (!pending.empty()) {
            Word id = pending.back();
            pending.pop_back();
            auto found = sceneState.instances.find(id);
            if (found == sceneState.instances.end()) {
                continue;
            }
            auto& node = found->second;
            pending.insert(pending.end(), node.children.rbegin(), node.children.rend());
            host.releaseInstanceResources(node);
            registered.remove(id);
            sceneState.instances.erase(found);
            removed.insert(id);
        }
    }
    auto dead = [&](Word id) { return removed.contains(id); };
    std::erase_if(sceneState.detached, dead);
    std::erase_if(sceneState.registrationOrder, dead);
    for (auto& scene : sceneState.scenes) {
        std::erase_if(scene.roots, dead);
        std::erase_if(scene.cameras, dead);
    }
    for (auto& [id, node] : sceneState.instances) {
        std::erase_if(node.children, dead);
    }
}

// Linux 0x08071520 | Windows 0x00492600 (B3D_SaveGame)
bool writeSceneState(Writer& out, SceneState& sceneState, const engine3d::ResourceCatalog& catalog,
                     SceneSaveHost& host) {
    Record io{nullptr, &out};
    out.cookie("B3D ");
    host.clearCameraLensflares(sceneState);
    auto detached = rootCount(out, sceneState.detached, sceneState);
    const auto sceneCount =
        std::count_if(sceneState.scenes.begin(), sceneState.scenes.end(),
                      [](const auto& x) { return !(x.flags & engine3d::SceneFlag::OmitFromSave); });
    auto scenes = out.checkedCount(sceneCount);
    auto takes = out.checkedCount(sceneState.takes.size());
    io.fields(detached, scenes, sceneState.flags, sceneState.frameProjectionScale, sceneState.lensflareScene,
              sceneState.firstLight, sceneState.lensflareProbe);
    io.padding(1);
    io.fields(takes, sceneState.fade, sceneState.gamma);
    io.padding(8);
    out.cookie("NAME");
    if (!catalog.writeDynamic(out)) {
        return false;
    }
    out.cookie("INST");
    if (!writeRoots(out, sceneState.detached, sceneState, host, true)) {
        return false;
    }
    out.cookie("SCEN");
    for (auto& scene : sceneState.scenes) {
        if (scene.flags & engine3d::SceneFlag::OmitFromSave) {
            continue;
        }
        auto roots = rootCount(out, scene.roots, sceneState);
        auto cameras = out.checkedCount(scene.cameras.size());
        auto scale = scaleWord(scene.systemScale);
        io.fields(scene.id, roots, scene.flags, cameras, scale, scene.ambientColor);
        out.cookie("INST");
        if (!writeRoots(out, scene.roots, sceneState, host, true) ||
            !writeRoots(out, scene.cameras, sceneState, host, false)) {
            return false;
        }
    }
    out.cookie("CUT ");
    auto cutCount = std::count_if(sceneState.cuts.begin(), sceneState.cuts.end(),
                                  [](const auto& cut) { return cut.flags & 1; });
    out.u32(out.checkedCount(cutCount));
    for (auto& cut : sceneState.cuts) {
        if (cut.flags & 1) {
            io.fields(cut.id, cut.position, cut.rotation);
        }
    }
    out.cookie("TAKE");
    for (auto& take : sceneState.takes) {
        auto count = out.checkedCount(take.instances.size());
        takeFields(io, take, count);
        for (Word id : take.instances) {
            out.u32(id);
        }
    }
    out.cookie("/B3D");
    return out.good();
}

// Linux 0x08072740 | Windows 0x00493a30 (B3D_LoadGame)
bool readSceneState(Reader& in, SceneState& sceneState, engine3d::ResourceCatalog& catalog,
                    SceneSaveHost& host) {
    if (!in.cookie("B3D ")) {
        return false;
    }
    Record io{&in, nullptr};
    Word detached{};
    Word scenes{};
    Word takes{};
    std::array<Word, 2> ignored{};
    io.fields(detached, scenes, sceneState.flags, ignored, sceneState.lensflareScene, sceneState.firstLight,
              sceneState.lensflareProbe);
    io.padding(1);
    io.fields(takes, sceneState.fade, sceneState.gamma);
    io.padding(8);
    if (sceneState.platform == RendererPlatform::WindowsD3D) {
        host.setGammaRamp(sceneState.gamma);
    }
    sceneState.flags &= ~static_cast<Word>(engine3d::SceneGraphFlag::Recording);
    if (!in.cookie("NAME") || !catalog.readDynamic(in) || !in.cookie("INST")) {
        return false;
    }
    sceneState.instances.clear();
    sceneState.detached.clear();
    sceneState.registrationOrder.clear();
    sceneState.scenes.clear();
    sceneState.takes.clear();
    sceneState.cuts.clear();
    auto& order = sceneState.registrationOrder;
    if (!readRoots(in, detached, sceneState, order, host) || !in.cookie("SCEN")) {
        return false;
    }
    for (Word i = 0; i < scenes; ++i) {
        auto& scene = sceneState.scenes.emplace_back();
        Word roots{};
        Word cameras{};
        Word scale{};
        io.fields(scene.id, roots, scene.flags, cameras, scale, scene.ambientColor);
        scene.systemScale = (static_cast<float>(scale) / 65536.0f) / 10000.0f;
        if (!in.cookie("INST") || !readRoots(in, roots, sceneState, order, host) ||
            !readRoots(in, cameras, sceneState, order, host)) {
            return false;
        }
    }
    linkInstances(sceneState, order);
    if (!in.cookie("CUT ")) {
        return false;
    }
    auto cuts = static_cast<Word>(in.u32());
    for (Word i = 0; i < cuts; ++i) {
        CutTransform cut;
        io.fields(cut.id, cut.position, cut.rotation);
        if (!in.good()) {
            return false;
        }
        cut.flags = 1;
        if (host.applyCutTransform(cut)) {
            sceneState.cuts.push_back(cut);
        }
    }
    if (!in.cookie("TAKE")) {
        return false;
    }
    for (Word i = 0; i < takes; ++i) {
        auto& take = sceneState.takes.emplace_back();
        Word count{};
        takeFields(io, take, count);
        if (!in.good()) {
            return false;
        }
        if (!sceneState.instances.contains(take.cameraId)) {
            take.cameraId = 0;
        }
        if (std::none_of(sceneState.scenes.begin(), sceneState.scenes.end(),
                         [&](const auto& sc) { return sc.id == take.sceneId; })) {
            take.sceneId = 0;
        }
        mark(sceneState, take.cameraId);
        if (take.cutId) {
            host.loadCut(take.cutId);
        }
        for (Word j = 0; j < count; ++j) {
            auto id = static_cast<Word>(in.u32());
            if (!in.good()) {
                return false;
            }
            take.instances.push_back(sceneState.instances.contains(id) ? id : 0);
            mark(sceneState, id);
        }
    }
    // ORIGINAL_BEHAVIOR: Both renderer operations run before the closing cookie is checked.
    host.enableAllObjects(sceneState);
    host.createLensflareScene(sceneState);
    return in.cookie("/B3D");
}
} // namespace x3fl::save

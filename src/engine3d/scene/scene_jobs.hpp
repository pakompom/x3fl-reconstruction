#pragma once

#include "device_lights.hpp"
#include "engine3d/assets/cut_scene.hpp"
#include "scene_flags.hpp"
#include "system/game_string.hpp"
#include "system/record_allocator.hpp"

#include <functional>
#include <memory>
#include <unordered_map>

namespace x3fl::engine3d {

struct InstanceTexture {
    Word definition{};
    Word activeTexture{};
    Basis uv;
    Vec3 start{};
    Vec3 end{};
    Vec3 pivot{};

    Word duration{};
    Word period{};
    Word startTime{};
    Word lastUpdate{};
    Word frameStartOffset{};
    Word frameStopTime{};
    Word activeMovie{};
    Word frameIndex{};
    std::uint32_t flags{};

    InstanceTexture() {
        setIdentity(uv);
    }
};

struct JobScene;

enum class CameraViewport { Released, Allocated, Updated };

struct SceneInstance {
    Word id{};
    Word bodyId{-1};
    Word size{};
    Word scaledSize{};
    Word totalSize{-1};
    Word bodyPartIndex{};
    Vec3 scale{kFixedOne, kFixedOne, kFixedOne};
    Basis worldRotation;
    std::uint32_t flags2{};

    system::GameString<0> name;
    Word field08{};
    Word field180{};
    Word alphaOverride{};
    Word qualityModifier{};
    Word collisionMesh{};
    Word soundId{-1};
    Word soundChannel{-1};
    std::uint32_t soundFlags{};
    std::uint32_t cameraFlags{};
    Vec3 cameraPosition{};
    Vec3 soundVelocity{};

    Word soundPriority{};
    Word soundVolume{};
    Word appliedSoundVolume{};
    Word soundReferenceDistanceOffset{};

    Vec4 colorModifier{0, kFixedOne, kFixedOne, kFixedOne};
    std::array<Word, 4> viewport{0, kFixedOne, 0, kFixedOne}; // Y min/max, X min/max
    Word lightRange{};
    Word shadowRange{};
    Word priority{};
    Word aspectX{};
    Word aspectY{};
    Word accumulatedRoll{};
    Vec3 lightAttenuation{};

    std::uint16_t cutFlags{};
    std::int16_t cutIndex{};
    Euler motionAngles{};
    Word speechMarker{};

    Vec3 backgroundColor{};
    Vec3 previousPosition{};
    Vec3 forwardVelocity{};
    Basis previousRotation{};
    Basis dustRotation{};
    Vec3 dustScale{};
    Word previousFrameTime{};

    Word fogColor{};
    Word fogStart{};
    Word fogEnd{};
    Word lensflareType{};
    Word lensflareAttenuation{};
    Word skin{};
    Word renderPass{};
    Word detailLevel{};
    Word detailThreshold{};

    std::vector<InstanceTexture> textures;
    const Cut* cut{};
    Word pathIndex{};
    Word cockpit{};
    Word frameEvent{};
    Word replyEngine{};
    Word replyCookie{};

    Word startClock{};
    Word updateClock{};
    Word pathStart{};
    Word pathEnd{};
    std::uint32_t flags{};
    std::uint32_t jobFlags{};

    Vec3 position{};
    Vec3 worldPosition{};
    Vec3 velocity{};
    Vec3 lightColor{};
    Word focus{};
    Word overrideEffect{};
    Word causticId{};
    Word fadeValue{};
    InstanceTexture causticAnimation;
    Basis rotation;

    // Native storage is shared between (alpha,beta,gamma) and (w,x,y,z).
    std::array<Word, 4> jobOrientation{};
    Vec3 jobVector1f0{};
    Vec3 jobVector200{};
    std::array<Word, 8> jobFields210{};

    Vec3 collisionCenter{};
    SceneInstance* collisionPartner{};

    JobScene* scene{};
    SceneInstance* parent{};
    std::vector<SceneInstance*> children;

    system::RecordPtr<DeviceLight, 6, 108> deviceLight;
    CameraViewport deviceViewport{};

    SceneInstance() {
        setIdentity(rotation);
        setIdentity(worldRotation);
    }

    const MotionPath* path() const;

    SceneInstance* linkedCamera() const {
        return linkedCamera_;
    }

    void setLinkedCamera(SceneInstance* target) {
        linkedCamera_ = reference(target);
    }

    SceneInstance* environmentSource() const {
        return environmentSource_;
    }

    void setEnvironmentSource(SceneInstance* target) {
        environmentSource_ = reference(target);
    }

    const auto& bones() const {
        return bones_;
    }

    void addBone(SceneInstance* bone) {
        bones_.push_back(reference(bone));
    }

    Basis& billboardOrientation(SceneInstance& node) {
        node.mayBeReferenced_ = true;
        return billboardOrientations_[node.id];
    }

private:
    friend class SceneGraph;

    // Only targets of cross-instance links need a graph scan on destruction.
    // Keep the flag set after unlinking since several instances may share a target.
    bool mayBeReferenced_{};
    SceneInstance* linkedCamera_{};
    SceneInstance* environmentSource_{};
    std::vector<SceneInstance*> bones_;
    std::unordered_map<Word, Basis> billboardOrientations_;

    static SceneInstance* reference(SceneInstance* target) {
        if (target) {
            target->mayBeReferenced_ = true;
        }
        return target;
    }
};

template <class Visitor> void visitInstanceTree(SceneInstance& root, const Visitor& visit) {
    visit(root);
    for (auto* child : root.children) {
        visitInstanceTree(*child, visit);
    }
}

class SceneBuffers;
struct SceneParticles;

struct JobScene {
    std::string name;
    std::vector<SceneInstance*> instances;
    std::vector<SceneInstance*> cameras;
    std::shared_ptr<SceneBuffers> buffers;
    std::shared_ptr<SceneParticles> particles;
    Word id{};
    std::uint32_t flags{};
    float systemScale{0.01f};
    Vec3 ambientColor{32, 32, 64};
};

struct AnimationTake {
    Word id{};
    JobScene* scene{};
    SceneInstance* camera{};
    const Cut* cut{};
    using InstanceArray = std::vector<SceneInstance*, system::RecordAllocator<SceneInstance*, 4, 4>>;
    InstanceArray instances;

    void releaseInstanceArray() {
        InstanceArray{}.swap(instances);
    }

    Vec3 position{};
    Vec3 velocity{};
    Basis rotation{};
    Word field70{};
    Word state{};
    Word replyEngine{};
    Word replyCookie{};

    AnimationTake() {
        setIdentity(rotation);
    }
};

struct SpeechInterval {
    Word start{-1};
    Word end{-1};
    bool loop{};
};

std::optional<SpeechInterval> speechInterval(const Cut& cut, Word marker);

struct SceneJobs {
    Word clock{};
    std::vector<SceneInstance*> detached;
    std::vector<JobScene*> scenes;
    std::vector<AnimationTake*> takes; // Original take hash-table iteration order.
    std::vector<SceneInstance*> linkedForUpdate;
    std::function<void(Word frameEvent, std::string_view name, Word value)> storyCutEvent;
    std::function<void(Word engine, Word cookie, Word result)> engineReply;
    std::function<void(SceneInstance&)> updateDeviceLight{updateLightParameters};
    Diagnostic report{};

    bool start(SceneInstance& instance, const Cut& cut, Word pathIndex, Word startTime = 0, Word endTime = 0,
               bool preserveTime = false);
    bool startByBody(SceneInstance& instance, const Cut& cut, Word body);
    void stop(SceneInstance& instance);
    void setLightColor(SceneInstance& light, Vec3 color) const;
    Word evaluate(SceneInstance& instance, Word time);
    Word remaining(const SceneInstance& instance) const;
    Word remaining(const AnimationTake& take) const;
    void processFrame(SceneInstance& root);
    void update(Word gameClock);
    void stopTake(AnimationTake& take);
    void runEventsAtFrame(SceneInstance& instance, Word time);
    void executeTrackCommand(SceneInstance& instance, const MotionPath& path, std::size_t index);
};

void setInvisible(SceneInstance& node, bool invisible);
Vec3 absolutePosition(const SceneInstance& node);
Basis parentRotation(const SceneInstance& node);
Basis absoluteRotation(const SceneInstance& node);
void transformInstanceByCut(SceneInstance& node, const Cut& cut);
void setCutRotation(Cut& cut, const Basis& rotation);

} // namespace x3fl::engine3d

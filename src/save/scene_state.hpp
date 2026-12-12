#pragma once

#include "engine3d/assets/resource_catalog.hpp"
#include "scene_refs.hpp"
#include "stream.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace x3fl::save {

using SceneWord = std::int32_t;
using Uv = std::array<SceneWord, 2>;

struct TextureAnimation {
    SceneWord definition{};
    SceneWord startTime{};
    SceneWord lastUpdate{};
    SceneWord flags{};
    SceneWord frameStartOffset{};
    SceneWord frameStopTime{};
    SceneWord activeMovie{};
    Uv startUv{};
    Uv endUv{};
    SceneWord translationDuration{};
    Uv rotationPivot{};
    SceneWord rotationPeriod{};
    SceneWord frameIndex{};
    Matrix3 uvTransform{};
    std::uint16_t activeTexture{}; // recomputed by TC_UpdateActiveTextureID
};

struct TextureFrameRange {
    std::uint16_t first{};
    std::uint16_t last{};
    std::optional<std::span<const std::uint16_t>> timedTextureIds;
};

struct CameraState {
    SceneWord flags{};
    SceneWord accumulatedRoll{};
    SceneWord yMin{};
    SceneWord yMax{};
    SceneWord xMin{};
    SceneWord xMax{};
    SceneWord focus{};
    SceneWord priority{};
    Vec3 backgroundColor{};
    Vec3 dustScale{};
    Matrix3 dustRotation{};
    SceneWord aspectX{};
    SceneWord aspectY{};
    SceneWord previousFrameTime{};
    Vec3 previousPosition{};
    Matrix3 previousRotation{};
    Vec3 forwardVelocity{};
    SceneWord fogRgb{};
    SceneWord fogStart{};
    SceneWord fogEnd{};
    SceneWord causticId{};
    SceneWord fade{};
    SceneWord environmentSource{};
    std::optional<TextureAnimation> caustic;
};

struct SceneInstance {
    SceneWord id{};
    SceneWord field08{};
    SceneWord parentId{};
    SceneWord sceneId{};
    Vec3 position{};
    Matrix3 rotation{};
    SceneWord size{};
    Vec3 scale{};
    Vec3 motionAngles{};
    SceneWord scaledSize{};
    Vec3 worldPosition{};
    Matrix3 worldRotation{};
    Vec3 cameraPosition{};
    Vec3 cameraVelocity{};
    Vec3 soundVelocity{};
    SceneWord soundPriority{};
    SceneWord soundVolume{};
    SceneWord appliedSoundVolume{};
    SceneWord flags{};
    SceneWord flags2{};
    SceneWord soundFlags{};
    SceneWord soundReferenceDistance{};
    SceneWord alphaOverride{};
    SceneWord qualityModifier{};
    SceneWord bodyId{};
    SceneWord soundId{};
    SceneWord soundChannel{-1};
    SceneWord bodyPartIndex{};
    std::array<std::int16_t, 3> lightColor{};
    SceneWord lightRange{};
    Vec3 lightAttenuation{};
    SceneWord shadowRange{};
    std::int16_t cutIndex{};
    std::int16_t cutFlags{};
    SceneWord field180{};
    SceneWord lensflareType{};
    SceneWord overrideEffect{};
    SceneWord lensflareAttenuation{};
    SceneWord collisionMesh{};
    SceneWord renderPass{};
    std::array<SceneWord, 4> colorModifier{};
    SceneWord skin{};
    SceneWord detailLevel{};
    SceneWord detailThreshold{};
    SceneWord jobStart{};
    SceneWord jobUpdate{};
    SceneWord pathStart{};
    SceneWord pathEnd{};
    SceneWord frameEvent{};
    SceneWord jobFlags{};
    SceneWord linkedJobInstance{};
    std::array<SceneWord, 4> jobOrientation{};
    Vec3 jobVector1f0{};
    Vec3 jobVector200{};
    std::array<SceneWord, 8> jobFields210{};
    SceneWord replyEngine{};
    SceneWord replyCall{};
    SceneWord cutId{};
    SceneWord pathIndex{};
    SceneWord cockpit{};
    SceneWord speechMarker{};
    std::vector<TextureAnimation> textures;
    std::optional<CameraState> camera;
    std::optional<std::string> name;
    std::vector<SceneWord> children;
};

struct SavedScene {
    SceneWord id{};
    SceneWord flags{};
    float systemScale{};
    Vec3 ambientColor{};
    std::vector<SceneWord> roots;
    std::vector<SceneWord> cameras;
};

struct CutTransform {
    SceneWord id{};
    SceneWord flags{};
    Vec3 position{};
    Matrix3 rotation{};
};

struct SceneTake {
    SceneWord id{};
    SceneWord cutId{};
    SceneWord callbackGroup{};
    SceneWord callbackCookie{};
    SceneWord sceneId{};
    SceneWord cameraId{};
    Vec3 position{};
    Matrix3 rotation{};
    Vec3 velocity{};
    SceneWord field70{};
    SceneWord state{};
    std::vector<SceneWord> instances;
};

enum class RendererPlatform { LinuxGL, WindowsD3D };

struct SceneState {
#ifdef _WIN32
    RendererPlatform platform{RendererPlatform::WindowsD3D};
#else
    RendererPlatform platform{RendererPlatform::LinuxGL};
#endif
    SceneWord flags{};
    SceneWord lensflareScene{};
    SceneWord firstLight{};
    SceneWord lensflareProbe{};
    SceneWord fade{};
    SceneWord gamma{};
    std::array<SceneWord, 2> frameProjectionScale{};
    std::unordered_map<SceneWord, SceneInstance> instances;
    std::vector<SceneWord> detached;
    std::vector<SceneWord> registrationOrder; // instance table insertion, used by the load sweep
    std::vector<SavedScene> scenes;
    // Table iteration order used by B3D_SaveGame.
    std::vector<CutTransform> cuts;
    std::vector<SceneTake> takes;
    InstanceRef restoreInstance(SceneWord id);
    CameraRef restoreCamera(SceneWord id);
    SceneRef restoreScene(SceneWord id) const;
    TakeRef restoreTake(SceneWord id) const;
};

class SceneSaveHost {
public:
    virtual ~SceneSaveHost() = default;
    virtual void clearCameraLensflares(SceneState&) = 0;
    virtual void setGammaRamp(SceneWord gamma) = 0;
    virtual std::string_view textureName(std::uint16_t texture) const = 0;
    virtual std::int16_t resolveTexture(std::string_view name) = 0;
    virtual std::optional<TextureFrameRange> textureFrames(SceneWord definition) const = 0;
    virtual void setBodySound(SceneInstance&) = 0;
    virtual void makeCollisionBox(SceneInstance&) = 0;
    virtual void loadCut(SceneWord cutId) = 0;
    // Apply only if the cut has already been loaded into the scene engine.
    virtual bool applyCutTransform(const CutTransform&) = 0;
    virtual void enableAllObjects(SceneState&) = 0;
    virtual void createLensflareScene(SceneState&) = 0;

    virtual void clearLoadMarks(SceneInstance&) {}

    // Release native texture/shadow, outstanding job reply and device resources of one removed node.
    virtual void releaseInstanceResources(SceneInstance&) = 0;
};

void finishLoadedInstances(SceneState&, SceneSaveHost&);
bool writeSceneState(Writer&, SceneState&, const engine3d::ResourceCatalog&, SceneSaveHost&);
bool readSceneState(Reader&, SceneState&, engine3d::ResourceCatalog&, SceneSaveHost&);

} // namespace x3fl::save

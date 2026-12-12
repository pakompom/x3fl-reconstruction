#pragma once

#include "engine3d/scene/scene_graph.hpp"
#include "platform.hpp"

namespace x3fl::audio {

SpatialSource spatialSource(const engine3d::SceneInstance& node);
bool setBodySound(engine3d::BodyStore& bodies, engine3d::SceneInstance& node, int sound);

class SceneSound {
public:
    SceneSound(engine3d::SceneGraph& graph, engine3d::BodyStore& bodies, SoundSystem& sound,
               NativeOutput& output, const std::uint32_t& soundFlags)
        : graph_(graph), bodies_(bodies), sound_(sound), output_(output), soundFlags_(soundFlags) {}

    void beginView(const engine3d::SceneInstance& camera);
    void endView(const engine3d::SceneInstance& camera);
    void update(engine3d::JobScene& scene, const engine3d::SceneInstance& camera, int maxChannels);
    void stopSceneChannels();

private:
    engine3d::SceneGraph& graph_;
    engine3d::BodyStore& bodies_;
    SoundSystem& sound_;
    NativeOutput& output_;
    const std::uint32_t& soundFlags_;
    bool listenerAvailable_{true};
    bool listening(const engine3d::SceneInstance& camera) const;
    void sortByPriority(engine3d::JobScene& scene);
    void updateInstance(engine3d::SceneInstance& node, const engine3d::SceneInstance& camera,
                        std::int16_t& active, int maxChannels);
    void updatePlaying(engine3d::SceneInstance& node, const engine3d::SceneInstance& camera, int size);
    void start(engine3d::SceneInstance& node, std::int16_t& active);
    void stop(engine3d::SceneInstance& node);
};
} // namespace x3fl::audio

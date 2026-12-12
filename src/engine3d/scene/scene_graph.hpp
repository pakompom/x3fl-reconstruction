#pragma once

#include "scene_jobs.hpp"
#include "system/hash_table.hpp"

#include <list>
#include <span>
#include <unordered_map>
#include <vector>

namespace x3fl::engine3d {

class BodyStore;
struct ModelBody;
class TextureAnimations;
class QueuedMeshParts;
struct SceneView;

class SceneGraph {
public:
    explicit SceneGraph(BodyStore& bodies);
    SceneGraph(const SceneGraph&) = delete;
    SceneGraph& operator=(const SceneGraph&) = delete;

    void reset(bool newCatalog = false);
    JobScene* createScene();
    JobScene* createSceneWithId(Word id);
    JobScene* findScene(Word id);
    void setActive(JobScene& scene, bool active);
    void destroy(JobScene& scene);

    SceneInstance* createInstance();
    SceneInstance* createInstanceWithId(Word id, bool camera = false);
    SceneInstance* find(Word id) const;
    std::span<SceneInstance* const> following(SceneInstance& cursor);
    SceneInstance* createBody(Word id);
    SceneInstance* createLight();
    SceneInstance* createCamera();
    SceneInstance* createCamera(JobScene& scene);
    void attach(SceneInstance& child, SceneInstance& parent);
    void attach(SceneInstance& child, JobScene& scene);
    void detach(SceneInstance& child);
    void detachFromParent(SceneInstance& child);
    void destroy(SceneInstance& instance);

    bool setBody(SceneInstance& instance, Word body);
    static Word totalSize(SceneInstance& instance, bool skipUnflagged = false);
    void setSize(SceneInstance& instance, Word size);
    void setScale(SceneInstance& instance, Vec3 scale);
    void setIcon(SceneInstance& instance, Word atlas, Word icon);
    void setAtlasRect(SceneInstance&, Word atlas, Word x, Word y, Word width, Word height);
    void setIconSubrect(SceneInstance& instance, Word atlas, Word icon, Word x, Word y, Word uScale,
                        Word vScale);
    void setAlpha(SceneInstance& instance, Word alpha);

    void makeCollisionBox(SceneInstance& instance, Word mesh);
    Word checkPairAndStoreContacts(SceneInstance& first, SceneInstance& second, Word firstRadius,
                                   Word secondRadius);
    Word testInstanceCollision(SceneInstance& first, SceneInstance& second);
    Word testFilteredCollision(SceneInstance& first, SceneInstance& second, Word firstRadius,
                               Word secondRadius);
    bool testCollisionRelativeToCamera(SceneInstance& probe, const SceneInstance& endpoint,
                                       SceneInstance& target, bool includeInside);

    AnimationTake* createTake();
    AnimationTake* createTakeWithId(Word id);
    AnimationTake* findTake(Word id) const;
    bool startTake(AnimationTake& take, const Cut& cut, JobScene& scene, SceneInstance* camera);
    void destroy(AnimationTake& take);
    void rebaseJobTimes();

    void setDeviceObjectsEnabled(bool enabled);
    void setViewportRect(SceneInstance& camera, Word xMin, Word xMax, Word yMin, Word yMax);
    void prepareBodyMaterialTextures(const ModelBody& body);

    JobScene* createLensflareScene();
    void clearCameraLensflares();
    void beginLensflareFrame();
    void projectLensflare(SceneInstance& source, const SceneView& view);
    void checkLensflareVisibility(const SceneView& view);
    void updateLensflareInstances(Word scaleX, Word scaleY);

    SceneJobs jobs;
    std::shared_ptr<QueuedMeshParts> queuedParts;

    std::uint32_t flags{};
    std::size_t lightSlots{8};
    Word fadeValue{};
    Word gammaValue{127};
    Word shadowAlpha{200};
    Word lensflareSceneId{};
    Word firstLightId{};
    Word lensflareProbeId{};
    std::string screenOverlay;
    int screenOverlayTiled{};

    TextureAnimations* textureAnimations{};
    std::function<void(const SceneInstance&)> beginViewSound;
    std::function<void(const SceneInstance&)> endViewSound;
    std::function<void(JobScene&, SceneInstance&)> updateSceneSound;
    std::function<void(JobScene&)> releaseSceneParticles;
    std::function<void(Word)> loadOriginalTexture;
    std::function<void(Word, Word)> stopSound;

private:
    JobScene* allocateScene(Word savedId);
    SceneInstance* allocateInstance(Word savedId, bool camera);
    void releaseLensflares(Word instance);
    std::vector<SceneInstance*>& instanceList(SceneInstance&);
    void unlink(SceneInstance&);
    void setSceneRecursive(SceneInstance&, JobScene*);
    void setEnabled(SceneInstance&, bool);
    void setEnabledRecursive(SceneInstance&, bool);

    void orderTakes();
    void releaseTakeInstances(AnimationTake& take);
    void loadTakeCut(AnimationTake& take, const Cut& cut, JobScene& scene, SceneInstance* camera);

    struct Lensflare {
        Word source{};
        Word definition{};
        Word visibility{};
        Word sizeFactor{};
        Vec3 projected{};
        bool visible{};
        std::array<Word, 13> elements{};
    };

    std::unordered_map<Word, std::list<Lensflare>> lensflares_;
    BodyStore& bodies_;
#ifdef _WIN32
    static constexpr unsigned kInstanceBytes = 0x270;
    static constexpr unsigned kCameraBytes = 0x790;
    static constexpr unsigned kTakeBytes = 0x80;
#else
    static constexpr unsigned kInstanceBytes = 0x248;
    static constexpr unsigned kCameraBytes = 0x75c;
    static constexpr unsigned kTakeBytes = 0x78;
#endif
    struct OwnedInstance : SceneInstance {
        explicit OwnedInstance(bool camera) : cameraAllocation(camera) {
            if (camera) {
                system::accountRepresentedAllocation(2, kCameraBytes - kInstanceBytes, 0);
            }
        }

        ~OwnedInstance() {
            if (cameraAllocation) {
                system::accountRepresentedRelease(2, kCameraBytes - kInstanceBytes);
            }
        }

        const bool cameraAllocation;
    };

    using Instances = std::list<OwnedInstance, system::RecordAllocator<OwnedInstance, 2, kInstanceBytes>>;
    using Scenes = std::list<JobScene, system::RecordAllocator<JobScene, 2, 0x58>>;
    Instances nodes_;
    Scenes scenes_;
    std::list<AnimationTake, system::RecordAllocator<AnimationTake, 4, kTakeBytes>> takes_;
    system::HashTable<AnimationTake*> takeIds_;
    system::HashTable<Instances::iterator> byId_;
    system::HashTable<Scenes::iterator> sceneIds_;
};

} // namespace x3fl::engine3d

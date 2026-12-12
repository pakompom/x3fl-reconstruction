#pragma once

#include "game/profile.hpp"
#include "save/scene_refs.hpp"
#include "system/game_string.hpp"
#include "system/hash_table.hpp"

#include <optional>
#include <span>
#include <vector>

namespace x3fl::presentation {
using save::CameraRef;
using save::InstanceRef;
using save::Matrix3;
using save::ObjectRef;
using save::SceneRef;
using save::Vec3;

struct InstrumentBody {
    bool visible{};
    InstanceRef instance;
    std::int32_t bodyId{-1};
    std::int32_t parameter{};
    std::int32_t ownedCockpit{};
};

// IC_UpdateMenu, IC_UpdateMessage and IC_UpdateNavMap share the first four phases.
struct PanelPhase {
    enum : std::int32_t { Hidden, Opening, Open, Closing, ReopenAfterClosing };
};

struct MenuInstruments {
    std::int32_t state{};
    std::int32_t phaseStartedAt{};
    bool flag{};
    std::array<InstrumentBody, 6> bodies{};
};

struct MessageInstruments {
    std::int32_t phaseStartedAt{};
    std::int32_t duration{};
    std::int32_t state{};
    std::array<InstrumentBody, 3> bodies{};
};

struct NavMapInstruments {
    std::int32_t phaseStartedAt{};
    std::int32_t state{};
    std::array<InstrumentBody, 3> bodies{};
};

struct ScannerContact {
    ObjectRef object;
    std::int32_t distance{};
};

struct MissionOffer {
    ObjectRef object;
    std::int32_t icon{};
};

struct Tooltip {
    SceneRef scene;
    CameraRef camera;
    InstanceRef display;
    bool active{};
    system::GameString<0> text;
    int x{};
    int y{};
    int width{};
    int id{};
    int visibleAt{};
};

struct OverlayMarker {
    ObjectRef object;
    std::array<InstrumentBody, 4> bodies;
    std::array<InstrumentBody, 8> decorations;
    float angle{};
    int distance{};
    int x{};
    int y{};
    bool draw{};
    float projectedX{};
    float projectedY{};
};

struct OverlayScene {
    SceneRef scene;
    CameraRef camera;
    std::vector<OverlayMarker> markers;
    std::size_t visible{};
};

struct CockpitCutsceneInstrument {
    std::vector<std::optional<InstrumentBody>> bodies;
    bool cockpitBodyEnabled{};
    bool radarBodyEnabled{};
    bool displayBodyEnabled{};
    std::int32_t field14{};
    Vec3 rotation{};
    Vec3 offset{};
    Vec3 lastRotationSpeed{};
    std::int32_t lastSpeed{};
    std::int32_t acceleration{};
    std::int32_t bodyOverride{-1};
    std::int32_t shading{};

    // IC_SetCockpitMovementMode. Linux 0x081422d0 | Windows 0x00428770
    void setMovementMode(int mode) {
        const bool enabled = mode != 1;
        displayBodyEnabled = enabled;
        radarBodyEnabled = enabled;
        cockpitBodyEnabled = enabled;
    }
};

struct CockpitTargetOverlay {
    std::array<InstrumentBody, 48> bodies{};

    // IC_InitTargetOverlay (TC 0x42af60, AP 0x4297d0, FL 0x42b930). The same count is saved.
    std::size_t bodyCount() const {
        return gameEdition() == GameEdition::FL ? bodies.size() : 40;
    }

    std::span<InstrumentBody> activeBodies() {
        return std::span(bodies).first(bodyCount());
    }

    std::span<const InstrumentBody> activeBodies() const {
        return std::span(bodies).first(bodyCount());
    }

    bool enabled{};
    std::int32_t field3c8{};
    std::int32_t leadFlashPhase{};
    std::int32_t field3d0{};
    std::int32_t lastDisabledTime{};
    std::int32_t landingWarningTime{};
    std::int32_t lockAnimationTime{};
    std::int32_t aimScreenX{-1};
    std::int32_t aimScreenY{-1};
    std::optional<OverlayScene> scene;
};
enum class TrackingMode : std::int16_t {
    Off = 0,
    SearchCursor = 1,
    Acquiring = 2,
    Locked = 3,
    SearchEnemy = 4
};

struct Cockpit {
    std::int32_t id{};
    SceneRef scene;
    CameraRef camera;
    ObjectRef reference;
    ObjectRef cockpitReference;
    ObjectRef space;
    std::array<InstanceRef, 16> sceneLights{};
    CameraRef sectorCamera;
    CameraRef galaxyCamera;
    CameraRef dustCamera;
    Vec3 viewRotation{};
    Vec3 viewAngularVelocity{};
    Vec3 targetViewRotation{};
    bool noDecay{};
    Matrix3 viewRotationMatrix{};
    bool viewLocked{};
    Vec3 viewPosition{};
    std::int32_t viewMode{};
    Vec3 viewCameraOffset{};
    std::int32_t viewConnectMode{};
    std::int32_t viewStartedAt{};
    std::int32_t orbitAngle{};
    std::int32_t viewConnectFlags{};
    std::int32_t cockpitNumber{};
    std::int32_t monitorNumber{-1};

    ObjectRef trackedObject;
    TrackingMode trackingMode{TrackingMode::Off};
    bool trackingFlag{};
    std::int32_t trackingStartedAt{};

    ObjectRef radarTrackedObject;
    std::int16_t radarBlinksRemaining{};
    std::int32_t nextRadarBlink{};

    std::int32_t damageFeedbackUntil{};
    std::int32_t damageFeedbackIntensity{};
    std::int32_t extraShakeUntil{};

    std::int32_t radarMode{};
    std::int32_t radarRange{};
    std::int32_t desiredRadarRange{};
    bool targetInLaserRange{};
    bool radarFlag208{};
    bool laserLow{};

    std::int16_t currentMissile{};
    std::int16_t missileField212{};
    std::int32_t missileValue2{};
    std::int32_t missileValue1{};
    std::int32_t cameraFocus{};
    bool enable2DDraw{};

    std::int32_t zoomScale{};
    std::int32_t zoomFrom{};
    std::int32_t zoomTo{};
    std::int32_t zoomStartedAt{};
    std::uint32_t zoomFlags{};

    bool gridEnabled{};
    InstrumentBody grid;

    CockpitCutsceneInstrument cutscene;
    MenuInstruments menu;
    bool cameraDisplayEnabled{};
    InstrumentBody cameraDisplay;

    CockpitTargetOverlay targetOverlay;

    bool locatorActive{};
    std::int32_t locatorTime{};
    std::int32_t locatorAngle{};
    std::int32_t locatorVelocity{};

    bool distanceLinesEnabled{};
    std::array<InstrumentBody, 4> distanceLines{};

    MessageInstruments messages;
    NavMapInstruments navMap;

    std::vector<ScannerContact> contacts;
    std::vector<MissionOffer> missionOffers;
    ObjectRef scanTarget;
    ObjectRef referenceView;

    Vec3 referenceViewPosition{};
    Vec3 referencePosition{};
    Vec3 viewPointPosition{};
    Vec3 viewCameraOffset2{};
    Vec3 viewPointOffset{};
    Vec3 viewPointOffset2{};
    Vec3 positionAngle1{};
    Vec3 positionAngle2{};
    Vec3 viewAngle1{};
    Vec3 viewAngle2{};

    std::int32_t positionStartedAt{};
    std::int32_t viewDuration{};
    std::int32_t positionDuration{};
    std::int32_t cinematicLoopTime{15000};

    std::uint32_t flags{};

    Tooltip tooltip;
    std::int32_t scannerRange{};
};

struct InstrumentManager {
    std::int32_t alertLevel{};
    std::int32_t requestedAlertLevel{};
    std::int32_t timeWarpFactor{};
    bool unitDisplay{};
    std::int32_t activeCockpitId{};
    std::int32_t font{};
    bool drawRadar{};
    bool displayFlag{};
    InstanceRef displayInstance;
    std::uint32_t alertSoundFlags{};
    std::int32_t focus{};
    system::HashTable<Cockpit> cockpits;

    // ID_FindCockpitById. Linux 0x08135520 | Windows in INS_SysCall 0x00430540
    Cockpit* find(int id) {
        return cockpits.find(id);
    }

    // ID_FindCockpitByRefObjectAndMonitor. Linux 0x08135570 | Windows 0x0041e460
    const Cockpit* findByReference(int objectId, bool useCockpitReference, int monitor) const {
        for (auto key = cockpits.nextKey(); key; key = cockpits.nextKey(key)) {
            const auto* cockpit = cockpits.find(key);
            const auto& ref = useCockpitReference ? cockpit->cockpitReference : cockpit->reference;
            if ((monitor < 0 || cockpit->monitorNumber == monitor) && ref.id == objectId) {
                return cockpit;
            }
        }
        return nullptr;
    }
};

} // namespace x3fl::presentation

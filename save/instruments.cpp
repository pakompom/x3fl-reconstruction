#include "instruments.hpp"

#include "field_codec.hpp"

namespace x3fl::save {
namespace {
constexpr std::uint32_t kInstrumentsSectionVersion = 1;
constexpr std::uint32_t kCockpitRecordVersion = 1;

using detail::Fields;
using detail::ObjectIndex;

// Linux in IC_LoadSaveCockpitFields 0x0814e660 | Windows 0x0041a1c0
void IC_LoadSaveInstrumentBody(Fields& io, InstrumentBody& body) {
    io.fields(body.visible, body.instance, body.bodyId, body.parameter);
}

// Linux 0x0814e660 | Windows 0x0041a400 (IC_LoadSaveCockpitFields)
void IC_LoadSaveCockpitFields(Fields& io, Cockpit& cockpit, std::int32_t& cutBodyCount,
                              const SectorState* sectors) {
    io.fields(cockpit.id, cockpit.scene, cockpit.camera, cockpit.reference, cockpit.cockpitReference,
              cockpit.sceneLights, cockpit.space);
    if (sectors && cockpit.space.id &&
        sectors->objects[io.ids.at(cockpit.space.id)].type != ObjectType::Space) {
        cockpit.space = {};
    }
    auto trackingMode = static_cast<std::int16_t>(cockpit.trackingMode);
    io.fields(cockpit.sectorCamera, cockpit.galaxyCamera, cockpit.dustCamera, cockpit.viewRotation,
              cockpit.viewAngularVelocity, cockpit.targetViewRotation, cockpit.noDecay,
              cockpit.viewRotationMatrix, cockpit.viewLocked, cockpit.viewPosition, cockpit.viewMode,
              cockpit.viewCameraOffset, cockpit.viewConnectMode, cockpit.viewStartedAt, cockpit.orbitAngle,
              cockpit.viewConnectFlags, cockpit.cockpitNumber, cockpit.monitorNumber, cockpit.trackedObject,
              trackingMode, cockpit.trackingFlag, cockpit.trackingStartedAt, cockpit.radarTrackedObject,
              cockpit.radarBlinksRemaining, cockpit.nextRadarBlink, cockpit.damageFeedbackUntil,
              cockpit.damageFeedbackIntensity, cockpit.extraShakeUntil);
    if (io.in) {
        cockpit.trackingMode = static_cast<presentation::TrackingMode>(trackingMode);
    }
    // ORIGINAL_BEHAVIOR: The live radar mode accepts an integer. Saving collapses it to a boolean.
    bool radarEnabled = cockpit.radarMode != 0;
    io.field(radarEnabled);
    if (io.in) {
        cockpit.radarMode = radarEnabled;
    }
    io.fields(cockpit.radarRange, cockpit.desiredRadarRange, cockpit.targetInLaserRange, cockpit.radarFlag208,
              cockpit.laserLow, cockpit.currentMissile, cockpit.missileField212, cockpit.missileValue2,
              cockpit.missileValue1, cockpit.cameraFocus, cockpit.enable2DDraw, cockpit.zoomScale,
              cockpit.zoomFrom, cockpit.zoomTo, cockpit.zoomStartedAt, cockpit.zoomFlags,
              cockpit.gridEnabled);
    IC_LoadSaveInstrumentBody(io, cockpit.grid);
    io.fields(cutBodyCount, cockpit.cutscene.cockpitBodyEnabled, cockpit.cutscene.radarBodyEnabled,
              cockpit.cutscene.displayBodyEnabled, cockpit.cutscene.field14, cockpit.cutscene.rotation,
              cockpit.cutscene.offset, cockpit.cutscene.lastRotationSpeed, cockpit.cutscene.lastSpeed,
              cockpit.cutscene.acceleration, cockpit.cutscene.bodyOverride, cockpit.menu.state,
              cockpit.menu.flag);
    for (auto& body : cockpit.menu.bodies) {
        IC_LoadSaveInstrumentBody(io, body);
    }
    io.field(cockpit.cameraDisplayEnabled);
    IC_LoadSaveInstrumentBody(io, cockpit.cameraDisplay);
    io.fields(cockpit.targetOverlay.enabled, cockpit.targetOverlay.field3c8,
              cockpit.targetOverlay.leadFlashPhase, cockpit.targetOverlay.field3d0,
              cockpit.targetOverlay.lastDisabledTime, cockpit.targetOverlay.landingWarningTime);
    // ICOC version 1 has no count. TC 0x0041ac20 and AP 0x00419430 transfer 40 bodies, FL 48.
    for (auto& body : cockpit.targetOverlay.activeBodies()) {
        IC_LoadSaveInstrumentBody(io, body);
    }
    io.field(cockpit.distanceLinesEnabled);
    for (auto& body : cockpit.distanceLines) {
        IC_LoadSaveInstrumentBody(io, body);
    }
    io.fields(cockpit.messages.phaseStartedAt, cockpit.messages.duration, cockpit.messages.state);
    for (auto& body : cockpit.messages.bodies) {
        IC_LoadSaveInstrumentBody(io, body);
    }
    io.fields(cockpit.navMap.phaseStartedAt, cockpit.navMap.state);
    for (auto& body : cockpit.navMap.bodies) {
        IC_LoadSaveInstrumentBody(io, body);
    }
}

// Linux 0x08140ec0 | Windows 0x00427700 (IC_Save)
bool IC_Save(Fields& io, Cockpit& cockpit) {
    io.out->cookie("ICOC");
    io.out->u32(kCockpitRecordVersion);
    auto count = io.out->checkedCount(cockpit.cutscene.bodies.size());
    IC_LoadSaveCockpitFields(io, cockpit, count, nullptr);
    for (auto& body : cockpit.cutscene.bodies) {
        io.out->u32(body ? 1 : 0);
        if (body) {
            IC_LoadSaveInstrumentBody(io, *body);
        }
    }
    io.out->cookie("/ICO");
    return io.good();
}

// Linux 0x08141010 | Windows 0x00427800 (IC_Load)
bool IC_Load(Fields& io, Cockpit& cockpit, const SectorState& sectors, InstrumentSaveHost& host) {
    if (!io.in->cookie("ICOC") || io.in->u32() != kCockpitRecordVersion) {
        return false;
    }
    std::int32_t count{};
    IC_LoadSaveCockpitFields(io, cockpit, count, &sectors);
    host.resetTargetOverlay(cockpit);
    for (int i = 0; i < count && io.good(); ++i) {
        auto& body = cockpit.cutscene.bodies.emplace_back();
        if (io.in->u32()) {
            IC_LoadSaveInstrumentBody(io, body.emplace());
        }
    }
    return io.in->cookie("/ICO");
}

// Linux in ID_Save 0x081388f0 and ID_Load 0x08138aa0 | Windows 0x0041d9a0
void ID_LoadSaveManagerFields(Fields& io, InstrumentState& instruments) {
    io.fields(instruments.alertLevel, instruments.requestedAlertLevel, instruments.timeWarpFactor,
              instruments.unitDisplay, instruments.activeCockpitId, instruments.font, instruments.drawRadar,
              instruments.displayFlag, instruments.displayInstance, instruments.alertSoundFlags,
              instruments.focus);
}
}

// Linux 0x081388f0 | Windows 0x00420c40 (ID_Save)
bool writeInstruments(Writer& out, InstrumentState& instruments, InstrumentSaveHost& host) {
    ObjectIndex ids;
    Fields io{nullptr, &out, host, ids};
    out.cookie("INS ");
    out.u32(kInstrumentsSectionVersion);
    ID_LoadSaveManagerFields(io, instruments);
    out.u32(out.checkedSize(instruments.cockpits.count()));
    for (auto key = instruments.cockpits.nextKey(); key; key = instruments.cockpits.nextKey(key)) {
        auto* cockpit = instruments.find(key);
        if (!cockpit || !IC_Save(io, *cockpit)) {
            return false;
        }
    }
    out.cookie("/INS");
    return out.good();
}

// Linux 0x08138aa0 | Windows 0x00420d30 (ID_Load)
bool readInstruments(Reader& in, InstrumentState& instruments, const SectorState& sectors, SceneState& scene,
                     InstrumentSaveHost& host) {
    if (!in.cookie("INS ") || in.u32() != kInstrumentsSectionVersion) {
        return false;
    }
    ObjectIndex ids;
    for (std::size_t i = 0; i < sectors.objects.size(); ++i) {
        ids[sectors.objects[i].id] = i;
    }
    Fields io{&in, nullptr, host, ids, &scene};
    ID_LoadSaveManagerFields(io, instruments);
    // ORIGINAL_BEHAVIOR: The saved font is consumed and immediately replaced.
    instruments.font = host.openFont("Tahoma", 16, 13, 0x21, true);
    auto count = in.u32();
    for (std::uint32_t i = 0; i < count; ++i) {
        Cockpit cockpit;
        // ORIGINAL_BUG: IC_ConstructCockpit allocates the overlay and eight grid, menu and display
        // instances. Loading replaces their handles and leaves the new instances detached.
        host.constructForLoad(cockpit);
        if (!IC_Load(io, cockpit, sectors, host)) {
            return false;
        }
        const auto id = cockpit.id;
        instruments.cockpits.add(id, std::move(cockpit));
    }
    return in.cookie("/INS");
}
} // namespace x3fl::save

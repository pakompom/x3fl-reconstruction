#include "game/data.hpp"
#include "game/profile.hpp"
#include "sector/sector_world.hpp"

#include <algorithm>
#include <cmath>

namespace x3::sector {
using namespace engine3d;

namespace {
Vec3 tractorDelta(const SectorObject& source) {
    const auto& body = *source.instance;
    return body.position + transformByColumns(source.tractorLocalPosition, body.rotation) -
           source.tractorTarget->instance->position;
}

}

// Linux 0x080c7290, 0x080c7200 | Windows 0x0050dce0 (fixed-point wrapper inlined)
Basis axisRotation(Vec3 axis, int angle) {
    double x = float(axis.x) / kFixedOne;
    double y = float(axis.y) / kFixedOne;
    double z = float(axis.z) / kFixedOne;
    // TC 0x004efe3c and AP 0x004f051c retain the x87 product. FL 0x00455519
    // rounds it to a float before promoting the angle to double.
    double radians = (double(angle) / kFixedOne) * 6.2831855f;
    if (gameEdition() == GameEdition::FL) {
        radians = float(radians);
    }
    double c = std::cos(radians);
    double s = std::sin(radians);
    double k = 1 - c;
    auto word = [](double value) { return truncateToWord(value * kFixedOne); };
    Basis b{};
    b.rows[0] = {word((1 - x * x) * c + x * x), word(s * z + x * y * k), word(x * z * k - s * y), 0};
    b.rows[1] = {word(x * y * k - s * z), word(c * (1 - y * y) + y * y), word(y * z * k + x * s), 0};
    b.rows[2] = {word(s * y + x * z * k), word(y * z * k - x * s), word((1 - z * z) * c + z * z), 0};
    return b;
}

// Linux 0x08107510 | Windows 0x00453950
void SectorWorld::connectTractor(SectorObject& source, SectorObject& target, Vec3 local) {
    weapons.disconnectTractor(source);
    weapons.disconnectTractor(target);
    if (!source.instance || !target.instance || &source == &target) {
        return;
    }
    source.tractorTarget = &target;
    target.tractorSource = &source;
    target.flight.speedLimit = tractorSpeed_;
    source.tractorLocalPosition = local;
    source.tractorLinkDistance = length(tractorDelta(source));
    source.tractorBeam = data.graph.createInstance();
    source.hasTractorBeam = source.tractorBeam != nullptr;
    if (source.tractorBeam) {
        // ORIGINAL_BEHAVIOR: A failed mesh load leaves the beam instance attached and the tow active.
        data.graph.setBody(*source.tractorBeam, 10680);
        if (source.instance->scene) {
            data.graph.attach(*source.tractorBeam, *source.instance->scene);
        }
        updateTractorLink(source);
    }
}

// Linux 0x08107780 | Windows 0x00453b40
void SectorWorld::updateTractorLink(SectorObject& source) {
    auto* target = source.tractorTarget;
    auto* beam = source.tractorBeam;
    if (!beam || !target || !target->instance || !source.instance) {
        return;
    }
    if (target->flight.speed > tractorSpeed_) {
        target->flight.speedLimit = target->flight.speed = target->flight.desiredSpeed = tractorSpeed_;
    }
    auto separation = tractorDelta(source);
    int dist = length(separation);
    beam->position = target->instance->position + scale(separation, kFixedOne / 2);
    auto direction = normalize(separation);
    beam->rotation.rows[2] = {direction.x, direction.y, direction.z, 0};
    beam->rotation.rows[0] = std::abs(direction.z) <= kFixedOne / 2 ? std::array<int, 4>{0, 0, kFixedOne, 0}
                                                                    : std::array<int, 4>{0, kFixedOne, 0, 0};
    orthonormalizeRows(beam->rotation);
    data.graph.setScale(
        *beam, {beam->size / 2, beam->size / 2, beam->size > 0 ? fixedDiv(dist / 2, beam->size) : kFixedOne});
    int error = int(
        std::min<std::int64_t>(std::abs(std::int64_t(sub(dist, source.tractorLinkDistance))), tractorBreak_));
    int hue = error >= tractorSpring_
                  ? add(270, mulDiv(sub(error, tractorSpring_), 89, sub(tractorBreak_, tractorSpring_)))
                  : add(250, mulDiv(error, 20, tractorSpring_));
    visitInstanceTree(*beam, [hue](SceneInstance& instance) { instance.colorModifier.x = hue; });
}

// Linux 0x08112400 | Windows 0x0045c810 (tractor spring and torque)
void SectorWorld::applyTractorForce(SectorObject& source, int dt) {
    auto* target = source.tractorTarget;
    if (!target || !source.instance || !target->instance || !source.parent ||
        target->parent != source.parent || !(target->flags & SectorObject::PlayerObject)) {
        weapons.disconnectTractor(source);
        return;
    }
    Vec3 delta = tractorDelta(source);
    int error = sub(source.tractorLinkDistance, length(delta));
    if (std::abs(std::int64_t(error)) > tractorBreak_) {
        weapons.disconnectTractor(source);
        return;
    }
    int extension = std::max(sub(0, tractorSpring_), std::min(error, tractorSpring_));
    int spring = fixedMul(extension, tractorStiffness_) / 2;
    auto toward = normalize(delta);
    Vec3 anchor = normalize(source.tractorLocalPosition);
    Vec3 localDirection = transformByRows(toward, source.instance->rotation);
    int alignment = dot(anchor, localDirection);
    int torque = mulDiv(sine(Angle(acosFromTable(alignment))), spring, cachedTotalSize(source)) / 2;
    auto rotation = axisRotation(normalize(cross(anchor, localDirection)), torque);
    orthonormalizeRows(rotation);
    auto angles = toEuler(rotation);
    Vec3 rates{static_cast<std::int16_t>(angles.alpha), static_cast<std::int16_t>(angles.beta),
               static_cast<std::int16_t>(angles.gamma)};
    source.flight.rotationSpeed =
        scaleRatio(source.flight.rotationSpeed, sub(2000, dt), 2000) + scaleRatio(rates, dt, 1000);
    Vec3 force = scale(toward, spring) +
                 scale(transformByColumns(anchor, source.instance->rotation), fixedMul(alignment, spring));
    source.flight.glide = source.flight.glide + scaleRatio(force, dt, 1000);
}
} // namespace x3::sector

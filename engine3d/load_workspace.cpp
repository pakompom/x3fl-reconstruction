#include "load_workspace.hpp"

#include "../client/client_state.hpp"

namespace x3fl::engine3d {

// B3DB_Shutdown. Linux 0x08067f80 | Windows 0x0048ae70
LoadRegion::~LoadRegion() {
    if (data_) {
        system::freeMemory(data_, limit_, flags_);
    }
}

void LoadRegion::reserve() {
    if (data_) {
        return;
    }
    data_ = static_cast<std::byte*>(system::allocateMemory(limit_, flags_ | system::kReserveMemory));
    if (!data_) {
        client::P_Leave(3);
    }
}

void LoadRegion::resize(std::size_t bytes) {
    reserve();
    if (bytes > limit_ || !system::reallocateMemory(data_, bytes, committed_, flags_)) {
        client::P_Leave(3);
    }
    committed_ = bytes;
}

void LoadRegion::decommit() {
    if (committed_) {
        system::freeMemory(data_, committed_, flags_ | system::kReserveMemory);
    }
    committed_ = 0;
}

PackedRotationInput packKey(const RotationKey& k) {
    PackedRotationInput p{k.time, k.flags, k.spline, {}, k.quaternion};
    if (k.flags & 2) {
        p.input = {k.axisAngle.angle, k.axisAngle.axis.x, k.axisAngle.axis.y, k.axisAngle.axis.z};
    } else {
        p.input = {k.euler.alpha, k.euler.beta, k.euler.gamma, 0};
    }
    return p;
}

RotationKey unpackKey(PackedRotationInput p) {
    RotationKey k{p.time, p.flags, p.spline};
    if (k.flags & 2) {
        k.axisAngle = {p.input[0], {p.input[1], p.input[2], p.input[3]}};
    } else {
        k.euler = {p.input[0], p.input[1], p.input[2]};
    }
    k.quaternion = p.quaternion;
    return k;
}

// B3DB_InitCatalogs. Linux 0x08067ba0 | Windows 0x0048aac0
void CutLoadWorkspace::reserve() {
    position.reserve();
    rotation.reserve();
    target.reserve();
    roll.reserve();
    color.reserve();
    focus.reserve();
}

// J3D_AllocKeys. Linux 0x0808dbf0 | Windows 0x004ac4a0
void CutLoadWorkspace::begin() {
    position.begin();
    rotation.begin();
    target.begin();
    roll.begin();
    color.begin();
    focus.begin();
}

// J3D_FinalizeLoadedKeys. Linux 0x0808dec0 | Windows 0x004ac6b0
void CutLoadWorkspace::finish(MotionPath& path) {
    position.finalize(path.position);
    rotation.finalize(path.rotation);
    target.finalize(path.target);
    // ORIGINAL_DEVIATION: Retail clears target capacity again after freeing roll; finalize clears
    // roll's own capacity here. Retail's next AllocKeys resets it before the arena is used again.
    roll.finalize(path.roll);
    color.finalize(path.color);
    focus.finalize(path.focus);
}
} // namespace x3fl::engine3d

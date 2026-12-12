#pragma once

#include "scene_state.hpp"
#include "sector_state.hpp"

#include <unordered_map>

namespace x3fl::save::detail {
using ObjectIndex = std::unordered_map<std::int32_t, std::size_t>;

// The same field order is used by both directions of the original serializers.
// Width comes from the save representation, independent of native pointer size.
struct Fields {
    Reader* in;
    Writer* out;
    SectorSaveHost& host;
    ObjectIndex& ids;
    SceneState* scene{}; // supplied on load, after B3D records are installed

    bool good() const {
        return in ? in->good() : out->good();
    }

    void field(std::uint32_t& v) {
        if (in) {
            v = in->u32();
        } else {
            out->u32(v);
        }
    }

    void field(std::int32_t& v) {
        if (in) {
            v = static_cast<std::int32_t>(in->u32());
        } else {
            out->u32(v);
        }
    }

    void field(std::int16_t& v) {
        if (in) {
            v = static_cast<std::int16_t>(in->u16());
        } else {
            out->u16(v);
        }
    }

    void field(bool& v) {
        if (in) {
            v = in->u16() != 0;
        } else {
            out->u16(v);
        }
    }

    void field(ObjectRef& v) {
        field(v.id);
        if (in && v.id && !ids.contains(v.id)) {
            v.id = 0;
        }
    }

    void field(InstanceRef& v) {
        if (in) {
            v = scene->restoreInstance(static_cast<std::int32_t>(in->u32()));
        } else {
            out->u32(host.savedInstanceId(v));
        }
    }

    void field(CameraRef& v) {
        // ORIGINAL_BEHAVIOR: Camera references retain their IDs even when the target is excluded from saving.
        if (in) {
            v = scene->restoreCamera(static_cast<std::int32_t>(in->u32()));
        } else {
            out->u32(v.id);
        }
    }

    void field(SceneRef& v) {
        if (in) {
            v = scene->restoreScene(static_cast<std::int32_t>(in->u32()));
        } else {
            out->u32(v.id);
        }
    }

    template <class T, std::size_t N> void field(std::array<T, N>& a) {
        for (auto& v : a) {
            field(v);
        }
    }

    template <class... T> void fields(T&... value) {
        (field(value), ...);
    }

    bool objectVersion() {
        constexpr std::uint32_t kSectorObjectVersion = 2;
        if (in) {
            return in->u32() == kSectorObjectVersion;
        }
        out->u32(kSectorObjectVersion);
        return out->good();
    }

    template <class... T> bool versionedFields(T&... value) {
        if (!objectVersion()) {
            return false;
        }
        fields(value...);
        return good();
    }

    bool text(std::string& s) {
        // ORIGINAL_DEVIATION: Enforce O_Load's 1000-byte limit when saving too.
        // Retail O_Save writes the whole object name even when it makes the slot unloadable.
        // Sector names retain the available prefix on a short read.
        return in ? in->text(s, 1000, true) : out->text(s, 1000);
    }
};

} // namespace x3fl::save::detail

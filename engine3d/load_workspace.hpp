#pragma once
#include "../system/native_memory.hpp"
#include "cut_scene.hpp"

#include <cstring>
#include <type_traits>

namespace x3fl::engine3d {

// The body and cut loaders reserve stable virtual addresses when B3DB initializes.
// Linux 0x08067ba0 | Windows 0x0048aac0 (B3DB_InitCatalogs)
class LoadRegion {
public:
    LoadRegion(std::size_t byteLimit, unsigned cls)
        : limit_(byteLimit), flags_(system::memoryClass(cls) | system::kVirtualMemory) {}

    LoadRegion(const LoadRegion&) = delete;
    LoadRegion& operator=(const LoadRegion&) = delete;
    ~LoadRegion();
    void reserve();
    void resize(std::size_t bytes);
    void decommit();

    std::byte* data() const {
        return data_;
    }

private:
    std::size_t limit_;
    std::size_t committed_{};
    std::uint32_t flags_;
    std::byte* data_{};
};

struct PackedRotationInput {
    Word time{};
    std::uint32_t flags{};
    SplineParameters spline;
    std::array<Word, 4> input{};
    Quaternion quaternion{};
};

PackedRotationInput packKey(const RotationKey&);
RotationKey unpackKey(PackedRotationInput);

template <class Key, std::size_t Stride, class Packed = Key> class CutTrackBuffer {
    static_assert(std::is_trivially_copyable_v<Packed> && sizeof(Packed) <= Stride);
    LoadRegion region_{20000 * Stride, 4};
    std::size_t count_{};
    std::size_t capacity_{};

    void grow() {
        region_.resize((capacity_ + 100) * Stride);
        capacity_ += 100;
    }

public:
    void reserve() {
        region_.reserve();
    }

    void begin() {
        discard();
        grow();
    }

    void discard() {
        region_.decommit();
        capacity_ = count_ = 0;
    }

    std::size_t size() const {
        return count_;
    }

    void push_back(const Key& key) {
        if (count_ >= 20000) {
            return;
        }
        if constexpr (std::is_same_v<Key, Packed>) {
            std::memcpy(region_.data() + Stride * count_, &key, sizeof(key));
        } else {
            auto packed = packKey(key);
            std::memcpy(region_.data() + Stride * count_, &packed, sizeof(packed));
        }
        if (++count_ == capacity_ && count_ < 20000) {
            grow();
        }
    }

    void finalize(system::NativeVector<Key, 4>& output) {
        output.resize(count_);
        for (std::size_t i = 0; i < count_; ++i) {
            Packed packed;
            std::memcpy(&packed, region_.data() + Stride * i, sizeof(packed));
            if constexpr (std::is_same_v<Key, Packed>) {
                output[i] = packed;
            } else {
                output[i] = unpackKey(packed);
            }
        }
        discard();
    }
};

class CutLoadWorkspace {
public:
#ifdef _WIN32
    static constexpr unsigned kPositionStride = 80;
    static constexpr unsigned kRotationStride = 80;
#else
    static constexpr unsigned kPositionStride = 76;
    static constexpr unsigned kRotationStride = 64;
#endif
    CutTrackBuffer<PositionKey, kPositionStride> position;
    CutTrackBuffer<PositionKey, kPositionStride> target;
    CutTrackBuffer<RotationKey, kRotationStride, PackedRotationInput> rotation;
    CutTrackBuffer<ScalarKey, 12> roll;
    CutTrackBuffer<ScalarKey, 12> focus;
    CutTrackBuffer<ColorKey, 20> color;
    void reserve();
    void begin();
    void finish(MotionPath& path);
};

bool readPathState(types::EgoReader&, std::uint32_t flags, Word& time, CutLoadWorkspace&, Diagnostic);
} // namespace x3fl::engine3d

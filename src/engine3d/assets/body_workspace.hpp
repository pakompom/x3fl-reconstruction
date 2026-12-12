#pragma once
#include "load_workspace.hpp"
#include "model.hpp"

namespace x3fl::engine3d {

struct BodyLoadPoint {
    Vec3 position;
    Word unused{};
};

struct BodyLoadVertex {
    Vec3 p{};
    Word unused{};
    TexCoord uv{};
    TexCoord uv2{};
    Vec3 normal{};
    Word normalW{};
    Word smoothing{};
#ifdef _WIN32
    std::array<Word, 3> alignment{};
#endif
};

struct BodyLoadWeights {
    Word count{};
    std::array<BoneWeight, 10> weights{};
};

struct BodyLoadPolygon {
    Word count{};
    std::array<Word, 4> point{};
    std::array<TexCoord, 4> uv{};
    std::array<TexCoord, 4> uv2{};
    Word material{};
    Word flags{};
    Word smoothing{};
};

static_assert(sizeof(BodyLoadPoint) == 16 && sizeof(BodyLoadWeights) == 84 && sizeof(BodyLoadPolygon) == 96);
#ifdef _WIN32
static_assert(sizeof(BodyLoadVertex) == 64);
#else
static_assert(sizeof(BodyLoadVertex) == 52);
#endif

// B3D_LoadBody2 and B3D_AddPolyToBody. Linux 0x0807ee20 / 0x0807a490 | Windows 0x0049e000 / 0x00499dd0
template <class T, unsigned Limit> class BodyWorkArray {
    static_assert(std::is_trivially_destructible_v<T>);
    LoadRegion region_{Limit * sizeof(T), 3};
    std::size_t count_{};
    std::size_t capacity_{};

    T* data() const {
        return reinterpret_cast<T*>(region_.data());
    }

public:
    void reserve() {
        region_.reserve();
    }

    void resizeCapacity(std::size_t n) {
        region_.resize(n * sizeof(T));
        if (n > capacity_) {
            std::uninitialized_value_construct_n(data() + capacity_, n - capacity_);
        }
        capacity_ = n;
    }

    void start(std::size_t capacity = 1000) {
        discard();
        resizeCapacity(capacity);
    }

    void allocateRows(std::size_t n) {
        start(n);
        count_ = n;
    }

    void clearCount() {
        count_ = 0;
    }

    void discard() {
        region_.decommit();
        count_ = capacity_ = 0;
    }

    T& append() {
        if (count_ >= capacity_) {
            resizeCapacity(capacity_ + 1000);
        }
        auto& result = data()[count_++];
        if (count_ == capacity_ && count_ < Limit) {
            resizeCapacity(capacity_ + 1000);
        }
        return result;
    }

    T& operator[](std::size_t i) {
        return data()[i];
    }

    T* begin() {
        return data();
    }

    T* end() {
        return count_ ? data() + count_ : data();
    }

    std::size_t size() const {
        return count_;
    }

    bool empty() const {
        return !count_;
    }
};

struct BodyLoadWorkspace {
    BodyWorkArray<BodyLoadPoint, 600000> points;
    BodyWorkArray<BodyLoadVertex, 600000> output;
    BodyWorkArray<BodyLoadWeights, 600000> pointWeights;
    BodyWorkArray<BodyLoadWeights, 600000> vertexWeights;
    BodyWorkArray<BodyLoadPolygon, 200000> polygons;

    // B3DB_InitCatalogs. Linux 0x08067ba0 | Windows 0x0048aac0
    void reserve() {
        points.reserve();
        output.reserve();
        pointWeights.reserve();
        vertexWeights.reserve();
        polygons.reserve();
    }

    void discard() {
        vertexWeights.discard();
        pointWeights.discard();
        output.discard();
        points.discard();
        polygons.discard();
    }
};

} // namespace x3fl::engine3d

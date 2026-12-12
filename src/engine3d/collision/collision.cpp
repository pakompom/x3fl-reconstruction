#include "collision.hpp"

#include "engine3d/assets/body_store.hpp"
#include "engine3d/scene/scene_graph.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace x3fl::engine3d {
namespace {
FloatTriangle vertices(const ModelCollision& mesh, Word id) {
    auto& t = mesh.triangles[id].vertices;
    FloatTriangle result;
    for (int n = 0; n < 3; ++n) {
        result[n] = {t[n][0], t[n][1], t[n][2]};
    }
    return result;
}

Float3 mean(const FloatTriangle& tri) {
    auto v = tri[0] + tri[1] + tri[2];
#ifdef _WIN32
    return v * (1.f / 3.f);
#else
    return {v.x / 3.f, v.y / 3.f, v.z / 3.f};
#endif
}

// Linux 0x08158360 | Windows 0x0051c400
bool overlapsOn(const Float3& axis, const FloatTriangle& a, const FloatTriangle& b) {
    auto bounds = [&](const FloatTriangle& triangle, float p0) {
        float p1 = dot(axis, triangle[1]);
        float p2 = dot(axis, triangle[2]);
        // MINSS and MAXSS select their second input on unordered comparisons.
        auto low = [](float x, float y) { return x < y ? x : y; };
        auto high = [](float x, float y) { return x > y ? x : y; };
#ifdef _WIN32
        return std::pair{low(low(p1, p0), p2), high(high(p1, p0), p2)};
#else
        return std::pair{low(p2, low(p1, p0)), high(p2, high(p1, p0))};
#endif
    };
    auto [amin, amax] = bounds(a, dot(axis, {}));
    auto [bmin, bmax] = bounds(b, dot(axis, b[0]));
    // ORIGINAL_BEHAVIOR: An unordered projection cannot separate the triangles.
    return !(amin > bmax || bmin > amax);
}

using Triple = std::array<float, 3>;

Triple components(Float3 p) {
    return {p.x, p.y, p.z};
}

BoxAxes relative(const BoxAxes& left, const BoxAxes& right) {
    BoxAxes x;
    for (int i = 0; i < 3; ++i) {
        x.axis[i] = left.inverseRotate(right.axis[i]);
    }
    return x;
}

BoxAxes product(const BoxAxes& left, const BoxAxes& right) {
    BoxAxes x;
    for (int i = 0; i < 3; ++i) {
        x.axis[i] = left.rotate(right.axis[i]);
    }
    return x;
}

// Linux 0x08097220 | Windows 0x004987f0
CollisionPlacement placement(const SceneInstance& node) {
    auto& m = node.worldRotation.rows;
    auto axis = [&](int i) { return Float3{m[i][1] / 65536.f, m[i][0] / 65536.f, m[i][2] / 65536.f}; };
    return {BoxAxes{{axis(1), axis(0), axis(2)}},
            {float(node.worldPosition.y), float(node.worldPosition.x), float(node.worldPosition.z)},
            float(node.size)};
}

struct CollisionQuery {
    const ModelCollision& a;
    const ModelCollision& b;
    BoxAxes toRight;
    Float3 rightOffset;
    float toRightScale{};
    const CollisionOptions& options;
    Word zRange{};
    CollisionContact hit{};

    // Linux 0x081598c0 | Windows 0x0051b500
    void pair(Word left, Word right) {
        ++hit.triangleTests;
        auto p = vertices(a, left);
        auto q = vertices(b, right);
        auto local = p;
        for (auto& point : p) {
            point = toRight.rotate(point) * toRightScale + rightOffset;
        }
        Float3 normal;
        if (!triangleOverlap(p, q, normal)) {
            return;
        }
        if (options.keepNearestZ || options.restrictZ) {
            float z;
            if (std::abs(normal.z) > 1.e-8) {
                z = dot(p[0], normal) / normal.z;
                const auto upper = std::fmax(p[2].z, std::fmax(p[1].z, p[0].z));
                z = z <= upper ? std::fmax(std::fmin(p[2].z, std::fmin(p[1].z, p[0].z)), z) : upper;
            } else {
                z = mean(p).z;
            }
#ifdef _WIN32
            if (options.restrictZ && !(std::abs(z) <= static_cast<float>(zRange))) {
                return;
            }
#else
            if (options.restrictZ && !(std::abs(z) <= static_cast<double>(zRange))) {
                return;
            }
#endif
            if (options.keepNearestZ && options.nearestZ) {
#ifdef _WIN32
                if (!(z < *options.nearestZ)) {
                    return;
                }
#else
                if (z >= *options.nearestZ) {
                    return;
                }
#endif
                *options.nearestZ = z;
            }
            hit.second = {0, 0, z};
        } else {
            hit.second = mean(q);
        }
        hit.first = mean(local);
        ++hit.count;
    }

    // Linux 0x08159d30 | Windows 0x0051b960
    void walk(Word li, Word ri, const BoxAxes& axes, Float3 offset, float scale) {
        if (options.firstContact && hit.count) {
            return;
        }
        if (options.keepNearestZ && hit.count >= options.contactLimit) {
            return;
        }
        ++hit.boxTests;
        auto& l = a.tree->boxes[li];
        auto& r = b.tree->boxes[ri];
        if (separatingBoxAxis(axes, offset, l.half, r.half * scale)) {
            return;
        }
        if (l.triangle >= 0 && r.triangle >= 0) {
            pair(l.triangle, r.triangle);
            return;
        }
        // ORIGINAL_BEHAVIOR: Split the larger first-axis extent in unscaled model space,
        // visiting the negative half before the positive half.
        if (r.triangle >= 0 || (l.triangle < 0 && l.half.x > r.half.x)) {
            for (auto index : {l.negative, l.positive}) {
                auto& sub = a.tree->boxes[index];
                walk(index, ri, relative(sub.axes, axes), sub.axes.inverseRotate(offset - sub.center), scale);
            }
        } else {
            for (auto index : {r.negative, r.positive}) {
                auto& sub = b.tree->boxes[index];
                walk(li, index, product(axes, sub.axes), axes.rotate(sub.center) * scale + offset, scale);
            }
        }
    }
};

Word extentBetween(const SceneInstance& a, const SceneInstance& b) {
    auto v = a.worldPosition - b.worldPosition;
    auto absolute = [](Word x) { return x < 0 ? sub(0, x) : x; };
    return std::max({absolute(v.x), absolute(v.y), absolute(v.z)});
}

Vec3 contactPoint(Float3 v, Word size) {
    return {truncateToWord(v.y * float(size)), truncateToWord(v.x * float(size)),
            truncateToWord(v.z * float(size))};
}

void inheritContact(SceneInstance& parent, const SceneInstance& child) {
    auto offset = child.flags & InstanceFlag::RelativeToParentSize ? scale(child.position, parent.size)
                                                                   : child.position;
    parent.collisionCenter = transformByColumns(child.collisionCenter, child.rotation) + offset;
}

struct InstanceQuery {
    SceneGraph& graph;
    BodyStore& bodies;

    // Linux 0x08086a80 | Windows 0x004a6770
    Word intersect(SceneInstance& a, SceneInstance& b, Word firstRadius, Word secondRadius,
                   SceneInstance*& firstHit, SceneInstance*& secondHit) {
        auto ar = firstRadius > 0 ? firstRadius : graph.totalSize(a);
        auto br = secondRadius > 0 ? secondRadius : graph.totalSize(b);
        if (add(ar, br) <= extentBetween(a, b)) {
            return 0;
        }
        if ((a.flags & (InstanceFlag::CollisionBox | InstanceFlag::DisableMeshCollision)) ==
                InstanceFlag::CollisionBox &&
            (b.flags & (InstanceFlag::CollisionBox | InstanceFlag::DisableMeshCollision)) ==
                InstanceFlag::CollisionBox) {
            auto* ma = bodies.load(a.bodyId);
            if (!ma) {
                return 0;
            }
            auto* mb = bodies.load(b.bodyId);
            if (!mb) {
                return 0;
            }
            if (ma->collision && mb->collision) {
                auto pair = collide(a, *ma->collision, b, *mb->collision);
                if (pair.count) {
                    a.collisionCenter = contactPoint(pair.first, a.size);
                    b.collisionCenter = contactPoint(pair.second, b.size);
                    firstHit = &a;
                    secondHit = &b;
                    return 1;
                }
            }
        }
        for (auto* child : b.children) {
            if (intersect(a, *child, firstRadius, 0, firstHit, secondHit)) {
                inheritContact(b, *child);
                return 1;
            }
        }
        for (auto* child : a.children) {
            if (intersect(*child, b, 0, secondRadius, firstHit, secondHit)) {
                inheritContact(a, *child);
                return 1;
            }
        }
        return 0;
    }

    // Linux 0x080866d0 | Windows 0x004a63f0
    SceneInstance* cast(SceneInstance& a, ModelCollision* first, SceneInstance& b, Word ar, Word br) {
        if (add(ar, br > 0 ? br : graph.totalSize(b)) <= extentBetween(a, b)) {
            return nullptr;
        }
        SceneInstance* result = nullptr;
        if ((b.flags & (InstanceFlag::CollisionBox | InstanceFlag::DisableMeshCollision)) ==
            InstanceFlag::CollisionBox) {
            auto* mesh = bodies.load(b.bodyId);
            if (!mesh) {
                return nullptr;
            }
            if (first && mesh->collision) {
                float nearest = float(a.collisionCenter.z) / float(a.size);
                CollisionOptions options{false, true, true, 8, float(ar) / float(a.size), &nearest};
                auto pair = collide(b, *mesh->collision, a, *first, options);
                if (pair.count) {
                    a.collisionCenter.z = truncateToWord(float(a.size) * nearest);
                    b.collisionCenter = contactPoint(pair.first, b.size);
                    result = &b;
                }
            }
        }
        for (auto* child : b.children) {
            if (auto* hit = cast(a, first, *child, ar, br)) {
                inheritContact(b, *child);
                result = hit;
            }
        }
        return result;
    }
};
}

// RAPID_TestBoxOverlap. Linux 0x08159160 | Windows 0x0051d970
Word separatingBoxAxis(const BoxAxes& orientation, const Float3& center, const Float3& left,
                       const Float3& right) {
    auto magnitudes = std::bit_cast<std::array<float, 9>>(orientation.axis);
    for (float& x : magnitudes) {
        x = std::abs(x) + 0.000001f;
    }
    auto absR = [&](int column, int row) { return magnitudes[3 * column + row]; };
    auto a = components(left);
    auto b = components(right);
    auto t = components(center);
    auto alongLeft = [&](int i) {
        return b[0] * absR(0, i) + a[i] + b[1] * absR(1, i) + b[2] * absR(2, i) >= std::abs(t[i]);
    };
    auto alongRight = [&](int j) {
        return a[0] * absR(j, 0) + b[j] + a[1] * absR(j, 1) + a[2] * absR(j, 2) >=
               std::abs(dot(center, orientation.axis[j]));
    };
    if (!alongLeft(0)) {
        return 1;
    }
    if (!alongRight(0)) {
        return 2;
    }
    if (!alongLeft(1)) {
        return 3;
    }
    if (!alongLeft(2)) {
        return 4;
    }
    if (!alongRight(1)) {
        return 5;
    }
    if (!alongRight(2)) {
        return 6;
    }
    constexpr int kRemaining[3][2] = {{1, 2}, {0, 2}, {0, 1}};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            const auto& [u, v] = kRemaining[i];
            const auto& [p, q] = kRemaining[j];
            auto axis = components(orientation.axis[j]);
            float distance = std::abs(t[v] * axis[u] - t[u] * axis[v]);
            float radius = a[u] * absR(j, v) + a[v] * absR(j, u) + b[p] * absR(q, i) + b[q] * absR(p, i);
            if (!(radius >= distance)) {
                return 7 + 3 * i + j;
            }
        }
    }
    return 0;
}

// RAPID_TrianglesOverlap. Linux 0x081584b0 | Windows 0x0051c540
bool triangleOverlap(const FloatTriangle& left, const FloatTriangle& right, Float3& normal) {
    const auto origin = left[0];
    FloatTriangle p{Float3{}, left[1] - origin, left[2] - origin};
    FloatTriangle q{right[0] - origin, right[1] - origin, right[2] - origin};
    FloatTriangle pe{p[1] - p[0], p[2] - p[1], p[0] - p[2]};
    FloatTriangle qe{q[1] - q[0], q[2] - q[1], q[0] - q[2]};
    auto pNormal = cross(pe[0], pe[1]);
    if (!overlapsOn(pNormal, p, q)) {
        return false;
    }
    normal = pNormal;
    auto qNormal = cross(qe[0], qe[1]);
    if (!overlapsOn(qNormal, p, q)) {
        return false;
    }
    for (auto l : pe) {
        for (auto r : qe) {
            if (!overlapsOn(cross(l, r), p, q)) {
                return false;
            }
        }
    }
    for (auto e : pe) {
        if (!overlapsOn(cross(e, normal), p, q)) {
            return false;
        }
    }
    for (auto e : qe) {
        if (!overlapsOn(cross(e, qNormal), p, q)) {
            return false;
        }
    }
    return true;
}

// RAPID_CollideScaled. Linux 0x0815a850 | Windows 0x0051bd80
CollisionStatus CollisionState::collideScaled(const CollisionPlacement& left, const ModelCollision& a,
                                              const CollisionPlacement& right, const ModelCollision& b,
                                              const CollisionOptions& options) {
    // ORIGINAL_BUG: An unprocessed model returns before the counters and contact points
    // are reset. B3D subsequently reads the count from the preceding successful query.
    if (a.state != ModelCollision::State::Processed || b.state != ModelCollision::State::Processed ||
        !a.tree || !b.tree || a.tree->boxes.empty() || b.tree->boxes.empty()) {
        return CollisionStatus::UnprocessedModel;
    }
    auto& l = a.tree->boxes[0];
    auto& r = b.tree->boxes[0];
    auto lr = product(left.axes, l.axes);
    auto rr = product(right.axes, r.axes);
    auto lc = left.axes.rotate(l.center) * left.size + left.center;
    auto rc = right.axes.rotate(r.center) * right.size + right.center;
    // ORIGINAL_BEHAVIOR: The Z range is passed as float but the RAPID wrapper stores it in an int.
#ifdef _WIN32
    const float scaleToLeft = right.size * (1.f / left.size);
    const float scaleToRight = left.size * (1.f / right.size);
#else
    const float scaleToLeft = right.size / left.size;
    const float scaleToRight = left.size / right.size;
#endif
    CollisionQuery query{a,
                         b,
                         relative(right.axes, left.axes),
                         right.axes.inverseRotate(left.center - right.center) * (1.f / right.size),
                         scaleToRight,
                         options,
                         truncateToWord(options.range)};
    query.hit.first = contact.first;
    query.hit.second = contact.second;
    query.walk(0, 0, relative(lr, rr), lr.inverseRotate(rc - lc) * (1.f / left.size), scaleToLeft);
    contact = query.hit;
    return CollisionStatus::Success;
}

// OBBTC_DetectCollision, B3D_RapidCollisionCheck. Linux 0x08157a60, 0x08097220 | Windows 0x004987f0
CollisionContact collide(const SceneInstance& first, ModelCollision& a, const SceneInstance& second,
                         ModelCollision& b, const CollisionOptions& options) {
    static thread_local CollisionState rapid;
    // Meshes supplied directly by a caller can also use the B3D query entry point.
    if (a.state == ModelCollision::State::Empty && !a.tree && !a.triangles.empty()) {
        a.endModel();
    }
    if (b.state == ModelCollision::State::Empty && !b.tree && !b.triangles.empty()) {
        b.endModel();
    }
    rapid.collideScaled(placement(first), a, placement(second), b, options);
    return rapid.contact;
}

// Linux 0x080869a0 | Windows 0x004a66a0
Word SceneGraph::checkPairAndStoreContacts(SceneInstance& a, SceneInstance& b, Word ar, Word br) {
    b.collisionPartner = nullptr;
    a.collisionPartner = nullptr;
    a.collisionCenter = b.collisionCenter = {};
    if (!(a.flags & InstanceFlag::CollisionBox)) {
        return 0;
    }
    auto* body = bodies_.load(a.bodyId);
    if (!body) {
        return 0;
    }
    a.collisionCenter.z = std::numeric_limits<Word>::max();
    InstanceQuery query{*this, bodies_};
    auto* hit = query.cast(a, body->collision ? &*body->collision : nullptr, b, ar, br);
    if (!hit) {
        return 0;
    }
    a.collisionPartner = &a;
    b.collisionPartner = hit;
    return 1;
}

// B3D_CalculateTriangleNormal. Linux 0x08087060 | Windows 0x004a6b50
Word distanceToLine(Vec3 start, Vec3 end, Vec3 point, Diagnostic report) {
    Vec3 direction = normalize(end - start, report);
    return distance(start + scale(direction, dot(direction, point - start)), point);
}

// B3D_TestCollisionRelativeToCamera. Linux 0x08087260 | Windows 0x004a6d20
bool SceneGraph::testCollisionRelativeToCamera(SceneInstance& probe, const SceneInstance& endpoint,
                                               SceneInstance& target, bool includeInside) {
    if ((target.flags & InstanceFlag::DisableMeshCollision) && !includeInside) {
        return false;
    }
    const Word radius = totalSize(target);
    if (!includeInside && distance(probe.worldPosition, target.position) < radius) {
        return false;
    }
    if (distanceToLine(endpoint.worldPosition, probe.worldPosition, target.position, bodies_.report) >=
        radius) {
        return false;
    }
    if (probe.size <= 0) {
        probe.size = 1;
    }
    const Word halfLength = distance(endpoint.worldPosition, probe.worldPosition) / 2;
    buildProjectileCollisionModel(bodies_, probe, {1, 1, halfLength}, 0, false);
    return testInstanceCollision(target, probe) != 0;
}

// B3D_TestInstanceCollision. Linux 0x08086f10 | Windows inlined in 0x004a48d0
Word SceneGraph::testInstanceCollision(SceneInstance& a, SceneInstance& b) {
    // ORIGINAL_BEHAVIOR: A miss clears the contact positions and retains both old partner pointers.
    a.collisionCenter = b.collisionCenter = {};
    InstanceQuery query{*this, bodies_};
    return query.intersect(a, b, 0, 0, a.collisionPartner, b.collisionPartner);
}

// Linux 0x08086fa0 | Windows in the object collision path of 0x00466de0
Word SceneGraph::testFilteredCollision(SceneInstance& a, SceneInstance& b, Word ar, Word br) {
    b.collisionPartner = nullptr;
    a.collisionPartner = nullptr;
    a.collisionCenter = b.collisionCenter = {};
    InstanceQuery query{*this, bodies_};
    return query.intersect(a, b, ar, br, a.collisionPartner, b.collisionPartner);
}
} // namespace x3fl::engine3d

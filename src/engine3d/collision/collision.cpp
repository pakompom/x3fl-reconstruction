#include "collision.hpp"

#include "engine3d/assets/body_store.hpp"
#include "engine3d/scene/scene_graph.hpp"
#include "game/profile.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <type_traits>

namespace x3::engine3d {
template <typename Real>
static Word separatingBoxAxisImpl(const BoxAxes& orientation, const Float3& center, const Float3& left,
                                  const Float3& right);
template <typename Real>
static bool triangleOverlapImpl(const FloatTriangle& left, const FloatTriangle& right, Float3& normal);

namespace {
FloatTriangle vertices(const ModelCollision& mesh, Word id) {
    auto& t = mesh.triangles[id].vertices;
    FloatTriangle result;
    for (int n = 0; n < 3; ++n) {
        result[n] = {t[n][0], t[n][1], t[n][2]};
    }
    return result;
}

template <typename Real> Real average(float a, float b, float c) {
    if constexpr (std::is_same_v<Real, double>) {
        return (double(c) + b + a) * (1.f / 3.f);
    }
    return (a + b + c) * (1.f / 3.f);
}

template <typename Real> Float3 mean(const FloatTriangle& tri) {
    const auto& [a, b, c] = tri;
    return {float(average<Real>(a.x, b.x, c.x)), float(average<Real>(a.y, b.y, c.y)),
            float(average<Real>(a.z, b.z, c.z))};
}

// TC 0x004e23d0 and AP 0x004e2a50 keep all six projections in x87.
// FL 0x0051c400 rounds each product and sum to single precision.
template <typename Real> bool overlapsOn(const Float3& axis, const FloatTriangle& a, const FloatTriangle& b) {
    auto projection = [&](Float3 p) -> Real {
        if constexpr (std::is_same_v<Real, float>) {
            return dot(axis, p);
        }
        return double(axis.y) * p.y + double(axis.z) * p.z + double(axis.x) * p.x;
    };
    auto bounds = [&](const FloatTriangle& triangle) {
        const Real p0 = projection(triangle[0]);
        const Real p1 = projection(triangle[1]);
        const Real p2 = projection(triangle[2]);
        // MINSS and MAXSS select their second input on unordered comparisons.
        auto low = [](Real x, Real y) { return x < y ? x : y; };
        auto high = [](Real x, Real y) { return x > y ? x : y; };
        return std::pair{low(low(p1, p0), p2), high(high(p1, p0), p2)};
    };
    auto [amin, amax] = bounds(a);
    auto [bmin, bmax] = bounds(b);
    // ORIGINAL_BEHAVIOR: An unordered projection cannot separate the triangles.
    return !(amin > bmax || bmin > amax);
}

using Triple = std::array<float, 3>;

Triple components(Float3 p) {
    return {p.x, p.y, p.z};
}

BoxAxes transposed(const BoxAxes& axes) {
    const auto& [x, y, z] = axes.axis;
    return BoxAxes{{Float3{x.x, y.x, z.x}, Float3{x.y, y.y, z.y}, Float3{x.z, y.z, z.z}}};
}

// RAPID_MultiplyTransposeMatrix3. TC 0x004df700, AP 0x004dfd80, FL 0x00517e20
template <typename Real> BoxAxes relative(const BoxAxes& left, const BoxAxes& right) {
    BoxAxes x;
    if constexpr (std::is_same_v<Real, double>) {
        const auto& [a, b, c] = left.axis;
        const auto& [p, q, r] = right.axis;
        auto xy = [](Float3 u, Float3 v) {
            return float(double(u.x) * v.x + double(u.y) * v.y + double(u.z) * v.z);
        };
        auto yz = [](Float3 u, Float3 v) {
            return float(double(u.y) * v.y + double(u.z) * v.z + double(u.x) * v.x);
        };
        auto zx = [](Float3 u, Float3 v) {
            return float(double(u.z) * v.z + double(u.x) * v.x + double(u.y) * v.y);
        };
        x.axis = {Float3{xy(a, p), yz(b, p), zx(c, p)}, Float3{yz(a, q), zx(b, q), yz(c, q)},
                  Float3{yz(a, r), yz(b, r), yz(c, r)}};
        return x;
    }
    for (int i = 0; i < 3; ++i) {
        x.axis[i] = left.inverseRotate(right.axis[i]);
    }
    return x;
}

template <typename Real> BoxAxes product(const BoxAxes& left, const BoxAxes& right) {
    return relative<Real>(transposed(left), right);
}

// TC 0x004e1a50/0x004e1ab0 and AP 0x004e20d0/0x004e2130 apply the scale and
// translation before rounding the box centers and relative positions to float.
template <typename Real>
Float3 transformRows(const BoxAxes& rows, Float3 point, float scale, Float3 offset = {}) {
    if constexpr (std::is_same_v<Real, float>) {
        return rows.inverseRotate(point) * scale + offset;
    }
    const auto& [a, b, c] = rows.axis;
    const double x = point.x, y = point.y, z = point.z;
    return {float((a.z * z + a.y * y + a.x * x) * scale + offset.x),
            float((b.z * z + b.x * x + b.y * y) * scale + offset.y),
            float((c.z * z + c.x * x + c.y * y) * scale + offset.z)};
}

// Linux 0x08097220 | Windows 0x004987f0
CollisionPlacement placement(const SceneInstance& node) {
    auto& m = node.worldRotation.rows;
    auto axis = [&](int i) { return Float3{m[i][1] / 65536.f, m[i][0] / 65536.f, m[i][2] / 65536.f}; };
    return {BoxAxes{{axis(1), axis(0), axis(2)}},
            {float(node.worldPosition.y), float(node.worldPosition.x), float(node.worldPosition.z)},
            float(node.size)};
}

template <typename Real> struct CollisionQuery {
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
            if constexpr (std::is_same_v<Real, float>) {
                point = toRight.rotate(point) * toRightScale + rightOffset;
            } else {
                // RAPID_TestTrianglePair (TC 0x004e1b10, AP 0x004e2190) stores each
                // coordinate as a float only after scaling and translating it.
                const auto& [x, y, z] = toRight.axis;
                auto transform = [&](float a, float b, float c, float offset) {
                    return float((double(a) * point.x + double(c) * point.z + double(b) * point.y) *
                                     toRightScale +
                                 offset);
                };
                point = {transform(x.x, y.x, z.x, rightOffset.x), transform(x.y, y.y, z.y, rightOffset.y),
                         transform(x.z, y.z, z.z, rightOffset.z)};
            }
        }
        Float3 normal;
        if (!triangleOverlapImpl<Real>(p, q, normal)) {
            return;
        }
        if (options.keepNearestZ || options.restrictZ) {
            Real z;
            if (std::abs(normal.z) > 1.e-8) {
                z = (Real(p[0].x) * normal.x + Real(p[0].y) * normal.y + Real(p[0].z) * normal.z) / normal.z;
                const auto upper = std::fmax(p[2].z, std::fmax(p[1].z, p[0].z));
                z = z <= upper ? std::fmax(std::fmin(p[2].z, std::fmin(p[1].z, p[0].z)), z) : upper;
            } else {
                z = average<Real>(p[0].z, p[1].z, p[2].z);
            }
            if (options.restrictZ) {
                // TC 0x004e1dc1 and AP 0x004e2441 spill depth to float for X_AbsoluteFloat.
                z = float(z);
                if (!(std::abs(z) <= Real(zRange))) {
                    return;
                }
            }
            if (options.keepNearestZ && options.nearestZ) {
                if (!(z < *options.nearestZ)) {
                    return;
                }
                *options.nearestZ = float(z);
            }
            hit.second = {0, 0, float(z)};
        } else {
            hit.second = mean<Real>(q);
        }
        hit.first = mean<Real>(local);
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
        if (separatingBoxAxisImpl<Real>(axes, offset, l.half, r.half * scale)) {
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
                walk(index, ri, relative<Real>(sub.axes, axes),
                     transformRows<Real>(sub.axes, offset - sub.center, 1.f), scale);
            }
        } else {
            for (auto index : {r.negative, r.positive}) {
                auto& sub = b.tree->boxes[index];
                walk(li, index, product<Real>(axes, sub.axes),
                     transformRows<Real>(transposed(axes), sub.center, scale, offset), scale);
            }
        }
    }
};

Word extentBetween(const SceneInstance& a, const SceneInstance& b) {
    auto v = a.worldPosition - b.worldPosition;
    auto absolute = [](Word x) { return x < 0 ? sub(0, x) : x; };
    return std::max({absolute(v.x), absolute(v.y), absolute(v.z)});
}

// B3D_CheckCollision. TC 0x0048b130, AP 0x0048a890, FL 0x004a6770
Word contactCoordinate(float component, Word size) {
    return truncateToWord(gameEdition() == GameEdition::FL ? component * float(size)
                                                           : component * double(size));
}

Vec3 contactPoint(Float3 v, Word size) {
    return {contactCoordinate(v.y, size), contactCoordinate(v.x, size), contactCoordinate(v.z, size)};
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
                // TC 0x0048af23 and AP 0x0048a683 divide each distance in x87.
                // FL 0x004a64cc reuses a single-precision reciprocal.
                const bool single = gameEdition() == GameEdition::FL;
                float nearest = single ? float(a.collisionCenter.z) * (1.f / float(a.size))
                                       : float(double(a.collisionCenter.z) / a.size);
                // ORIGINAL_DEVIATION: Keep direct division for FL's range. Multiplying
                // 41 by its rounded reciprocal would truncate a full cast to zero.
                const float range = single ? float(ar) / float(a.size) : float(double(ar) / a.size);
                CollisionOptions options{false, true, true, 8, range, &nearest};
                auto pair = collide(b, *mesh->collision, a, *first, options);
                if (pair.count) {
                    a.collisionCenter.z = contactCoordinate(nearest, a.size);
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

// RAPID_TestBoxOverlap. TC 0x004e2c00, AP 0x004e3280, FL 0x0051d970.
// TC/AP keep the radii in x87 but pass each projected distance to X_AbsoluteFloat as a float.
template <typename Real>
static Word separatingBoxAxisImpl(const BoxAxes& orientation, const Float3& center, const Float3& left,
                                  const Float3& right) {
    auto magnitudes = std::bit_cast<std::array<float, 9>>(orientation.axis);
    for (float& x : magnitudes) {
        x = std::abs(x) + 0.000001f;
    }
    auto absR = [&](int column, int row) -> Real { return magnitudes[3 * column + row]; };
    auto a = components(left);
    auto b = components(right);
    auto t = components(center);
    auto faceRadius = [](Real half, Real x, Real y, Real z) {
        if constexpr (std::is_same_v<Real, double>) {
            return z + y + x + half;
        }
        return x + half + y + z;
    };
    auto alongLeft = [&](int i) {
        return faceRadius(a[i], b[0] * absR(0, i), b[1] * absR(1, i), b[2] * absR(2, i)) >= std::abs(t[i]);
    };
    auto alongRight = [&](int j) {
        auto axis = orientation.axis[j];
        const Real x = Real(center.x) * axis.x;
        const Real y = Real(center.y) * axis.y;
        const Real z = Real(center.z) * axis.z;
        const float distance = float(std::is_same_v<Real, double> && j != 2 ? y + z + x : x + y + z);
        return faceRadius(b[j], a[0] * absR(j, 0), a[1] * absR(j, 1), a[2] * absR(j, 2)) >=
               std::abs(distance);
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
            float distance = std::abs(float(Real(t[v]) * axis[u] - Real(t[u]) * axis[v]));
            const Real au = a[u] * absR(j, v), av = a[v] * absR(j, u);
            const Real bp = b[p] * absR(q, i), bq = b[q] * absR(p, i);
            Real radius;
            if constexpr (std::is_same_v<Real, double>) {
                radius = j == 0 ? bp + bq + au + av : bq + au + av + bp;
            } else {
                radius = au + av + bp + bq;
            }
            if (!(radius >= distance)) {
                return 7 + 3 * i + j;
            }
        }
    }
    return 0;
}

Word separatingBoxAxis(const BoxAxes& orientation, const Float3& center, const Float3& left,
                       const Float3& right) {
    return gameEdition() == GameEdition::FL ? separatingBoxAxisImpl<float>(orientation, center, left, right)
                                            : separatingBoxAxisImpl<double>(orientation, center, left, right);
}

// RAPID_TrianglesOverlap. TC 0x004e2520, AP 0x004e2ba0, FL 0x0051c540
template <typename Real>
static bool triangleOverlapImpl(const FloatTriangle& left, const FloatTriangle& right, Float3& normal) {
    const auto origin = left[0];
    FloatTriangle p{Float3{}, left[1] - origin, left[2] - origin};
    FloatTriangle q{right[0] - origin, right[1] - origin, right[2] - origin};
    FloatTriangle pe{p[1] - p[0], p[2] - p[1], p[0] - p[2]};
    FloatTriangle qe{q[1] - q[0], q[2] - q[1], q[0] - q[2]};
    auto edgeCross = [](Float3 a, Float3 b) {
        return Float3{float(Real(a.y) * b.z - Real(a.z) * b.y), float(Real(a.z) * b.x - Real(a.x) * b.z),
                      float(Real(a.x) * b.y - Real(a.y) * b.x)};
    };
    Float3 pNormal;
    if constexpr (std::is_same_v<Real, double>) {
        // TC/AP form the second edge before the translated points leave x87.
        // Its first use in the normal still has full precision.
        const double x = double(left[2].x) - left[1].x;
        const double y = double(left[2].y) - left[1].y;
        const double z = double(left[2].z) - left[1].z;
        pe[1] = {float(x), float(y), float(z)};
        pNormal = {float(pe[0].y * z - pe[0].z * y), float(pe[0].z * x - pe[0].x * z),
                   float(pe[0].x * y - pe[0].y * x)};
        // Only the X component of the other triangle's first point remains in a register.
        const double qx = double(right[0].x) - origin.x;
        qe[0].x = float(q[1].x - qx);
        qe[2].x = float(qx - q[2].x);
    } else {
        pNormal = edgeCross(pe[0], pe[1]);
    }
    if (!overlapsOn<Real>(pNormal, p, q)) {
        return false;
    }
    normal = pNormal;
    auto qNormal = edgeCross(qe[0], qe[1]);
    if (!overlapsOn<Real>(qNormal, p, q)) {
        return false;
    }
    for (auto l : pe) {
        for (auto r : qe) {
            if (!overlapsOn<Real>(edgeCross(l, r), p, q)) {
                return false;
            }
        }
    }
    for (auto e : pe) {
        if (!overlapsOn<Real>(edgeCross(e, normal), p, q)) {
            return false;
        }
    }
    for (auto e : qe) {
        if (!overlapsOn<Real>(edgeCross(e, qNormal), p, q)) {
            return false;
        }
    }
    return true;
}

bool triangleOverlap(const FloatTriangle& left, const FloatTriangle& right, Float3& normal) {
    return gameEdition() == GameEdition::FL ? triangleOverlapImpl<float>(left, right, normal)
                                            : triangleOverlapImpl<double>(left, right, normal);
}

template <typename Real>
static CollisionContact collideProcessed(const CollisionPlacement& left, const ModelCollision& a,
                                         const CollisionPlacement& right, const ModelCollision& b,
                                         const CollisionOptions& options, const CollisionContact& previous) {
    auto& l = a.tree->boxes[0];
    auto& r = b.tree->boxes[0];
    auto lr = product<Real>(left.axes, l.axes);
    auto rr = product<Real>(right.axes, r.axes);
    auto lc = transformRows<Real>(transposed(left.axes), l.center, left.size, left.center);
    auto rc = transformRows<Real>(transposed(right.axes), r.center, right.size, right.center);
    // ORIGINAL_BEHAVIOR: The Z range is passed as float but the RAPID wrapper stores it in an int.
    const float scaleToLeft = right.size * (1.f / left.size);
    const float scaleToRight = left.size * (1.f / right.size);
    CollisionQuery<Real> query{a,
                               b,
                               relative<Real>(right.axes, left.axes),
                               transformRows<Real>(right.axes, left.center - right.center, 1.f / right.size),
                               scaleToRight,
                               options,
                               truncateToWord(options.range)};
    query.hit.first = previous.first;
    query.hit.second = previous.second;
    query.walk(0, 0, relative<Real>(lr, rr), transformRows<Real>(lr, rc - lc, 1.f / left.size), scaleToLeft);
    return query.hit;
}

// RAPID_CollideScaled. TC 0x004e2100, AP 0x004e2780, FL 0x0051bd80
CollisionStatus CollisionState::collideScaled(const CollisionPlacement& left, const ModelCollision& a,
                                              const CollisionPlacement& right, const ModelCollision& b,
                                              const CollisionOptions& options) {
    // ORIGINAL_BUG: An unprocessed model returns before the counters and contact points
    // are reset. B3D subsequently reads the count from the preceding successful query.
    if (a.state != ModelCollision::State::Processed || b.state != ModelCollision::State::Processed ||
        !a.tree || !b.tree || a.tree->boxes.empty() || b.tree->boxes.empty()) {
        return CollisionStatus::UnprocessedModel;
    }
    contact = gameEdition() == GameEdition::FL
                  ? collideProcessed<float>(left, a, right, b, options, contact)
                  : collideProcessed<double>(left, a, right, b, options, contact);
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
} // namespace x3::engine3d

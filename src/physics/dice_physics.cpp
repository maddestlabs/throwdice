#include "tabletop/physics/dice_physics.hpp"

#include <algorithm>
#include <cmath>

namespace tabletop::physics {

namespace {

constexpr float kRenderCamZ = 1450.0f;
constexpr float kPi = 3.14159265358979323846f;

struct FrustumWall {
    Vec3 normal;
    float planeDist;
};

struct SafeMargins {
    float left;
    float right;
    float top;
    float bottom;
};

SafeMargins computeSafeMargins(float boundsW, float boundsH) noexcept {
    return {
        std::min(22.0f, boundsW * 0.10f),
        std::min(22.0f, boundsW * 0.10f),
        std::min(58.0f, boundsH * 0.16f),
        std::min(68.0f, boundsH * 0.18f)
    };
}

std::array<FrustumWall, 4> computeFrustumWalls(float boundsW, float boundsH) noexcept {
    const auto m = computeSafeMargins(boundsW, boundsH);
    const float cx = boundsW * 0.5f;
    const float cy = boundsH * 0.5f;
    const float rightX = boundsW - m.right;
    const float botY = boundsH - m.bottom;

    const float dxL = std::max(0.0f, cx - m.left);
    const float dxR = std::max(0.0f, rightX - cx);
    const float dyT = std::max(0.0f, cy - m.top);
    const float dyB = std::max(0.0f, botY - cy);

    const float lenL = std::hypot(kRenderCamZ, dxL);
    const float lenR = std::hypot(kRenderCamZ, dxR);
    const float lenT = std::hypot(kRenderCamZ, dyT);
    const float lenB = std::hypot(kRenderCamZ, dyB);

    return {{
        // Left frustum wall: projected sx >= m.left at all heights z
        {{ kRenderCamZ / lenL, 0.0f, -dxL / lenL },  (kRenderCamZ * m.left) / lenL },
        // Right frustum wall: projected sx <= boundsW - m.right at all heights z
        {{-kRenderCamZ / lenR, 0.0f, -dxR / lenR }, -(kRenderCamZ * rightX) / lenR },
        // Top frustum wall: projected sy >= m.top (clears top HUD bar)
        {{ 0.0f,  kRenderCamZ / lenT, -dyT / lenT },  (kRenderCamZ * m.top) / lenT },
        // Bottom frustum wall: projected sy <= boundsH - m.bottom (clears bottom HUD buttons)
        {{ 0.0f, -kRenderCamZ / lenB, -dyB / lenB }, -(kRenderCamZ * botY) / lenB }
    }};
}

void clampPositionToFrustum(Vec3& pos, float padRadius, float boundsW, float boundsH) noexcept {
    const auto m = computeSafeMargins(boundsW, boundsH);
    const float cx = boundsW * 0.5f;
    const float cy = boundsH * 0.5f;
    const float zScale = std::clamp((kRenderCamZ - std::clamp(pos.z, 0.0f, kRenderCamZ * 0.8f)) / kRenderCamZ, 0.25f, 1.0f);
    const float minX = cx - std::max(0.0f, (cx - m.left) * zScale - padRadius);
    const float maxX = cx + std::max(0.0f, (boundsW - m.right - cx) * zScale - padRadius);
    const float minY = cy - std::max(0.0f, (cy - m.top) * zScale - padRadius);
    const float maxY = cy + std::max(0.0f, (boundsH - m.bottom - cy) * zScale - padRadius);
    pos.x = std::clamp(pos.x, minX, maxX);
    pos.y = std::clamp(pos.y, minY, maxY);
}

} // namespace

Vec3 cross(const Vec3& a, const Vec3& b) noexcept {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

float dot(const Vec3& a, const Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float length(const Vec3& v) noexcept {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

Vec3 normalize(const Vec3& v) noexcept {
    const float len = length(v);
    if (len < 1e-6f) return {0.0f, 0.0f, 1.0f};
    return v * (1.0f / len);
}

Quat normalize(const Quat& q) noexcept {
    const float len = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (len < 1e-6f) return {1.0f, 0.0f, 0.0f, 0.0f};
    const float inv = 1.0f / len;
    return {q.w * inv, q.x * inv, q.y * inv, q.z * inv};
}

Quat mul(const Quat& a, const Quat& b) noexcept {
    return {
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w
    };
}

Vec3 rotateVec(const Quat& q, const Vec3& v) noexcept {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}

const char* dieTypeLabel(DieType type) noexcept {
    switch (type) {
        case DieType::D4:  return "d4";
        case DieType::D6:  return "d6";
        case DieType::D8:  return "d8";
        case DieType::D10: return "d10";
        case DieType::D12: return "d12";
        case DieType::D20: return "d20";
        default:           return "d6";
    }
}

int dieTypeSides(DieType type) noexcept {
    switch (type) {
        case DieType::D4:  return 4;
        case DieType::D6:  return 6;
        case DieType::D8:  return 8;
        case DieType::D10: return 10;
        case DieType::D12: return 12;
        case DieType::D20: return 20;
        default:           return 6;
    }
}

namespace {

PolyhedronFace makeFaceFromNormal(const std::vector<Vec3>& verts,
                                  const Vec3& rawNormal,
                                  int value,
                                  float tol = 0.04f,
                                  const Vec3* preferredUpPt = nullptr) {
    PolyhedronFace f{};
    f.normal = normalize(rawNormal);
    f.value = value;

    float maxDot = -1e9f;
    for (const auto& v : verts) {
        maxDot = std::max(maxDot, dot(v, f.normal));
    }

    std::vector<uint8_t> idxs;
    Vec3 center{0.0f, 0.0f, 0.0f};
    for (size_t i = 0; i < verts.size(); ++i) {
        if (dot(verts[i], f.normal) >= maxDot - tol) {
            idxs.push_back(static_cast<uint8_t>(i));
            center += verts[i];
        }
    }
    if (!idxs.empty()) {
        center *= (1.0f / static_cast<float>(idxs.size()));
    }
    f.center = center;

    // Build orthonormal tangent basis (uAxis right, vAxis down, cross(u, v) == normal)
    Vec3 refUp{0.0f, 0.0f, 0.0f};
    if (preferredUpPt) {
        refUp = *preferredUpPt - center;
    } else if (!idxs.empty()) {
        refUp = verts[idxs[0]] - center;
    }
    // Project refUp onto face plane
    refUp = refUp - f.normal * dot(refUp, f.normal);
    if (length(refUp) < 1e-4f) {
        const Vec3 fallback = (std::abs(f.normal.y) < 0.9f) ? Vec3{0.0f, -1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        refUp = fallback - f.normal * dot(fallback, f.normal);
    }
    // -vAxis points toward refUp so digits stand upright toward that vertex/pole
    f.vAxis = normalize(-refUp);
    f.uAxis = normalize(cross(f.vAxis, f.normal));
    // Re-orthogonalize vAxis = cross(normal, uAxis) so cross(uAxis, vAxis) == normal
    f.vAxis = normalize(cross(f.normal, f.uAxis));

    std::sort(idxs.begin(), idxs.end(), [&](uint8_t a, uint8_t b) {
        const Vec3 da = verts[a] - center;
        const Vec3 db = verts[b] - center;
        const float angA = std::atan2(dot(da, f.vAxis), dot(da, f.uAxis));
        const float angB = std::atan2(dot(db, f.vAxis), dot(db, f.uAxis));
        return angA < angB;
    });
    f.vertexIndices = std::move(idxs);
    return f;
}

PolyhedronDef buildD4() {
    PolyhedronDef def{};
    def.type = DieType::D4;
    constexpr float s = 0.96f;
    def.vertices = {
        { s,  s,  s}, // 0 -> value 1
        { s, -s, -s}, // 1 -> value 2
        {-s,  s, -s}, // 2 -> value 3
        {-s, -s,  s}  // 3 -> value 4
    };
    def.restHeight = s / std::sqrt(3.0f);
    def.boundRadius = 1.05f;
    def.inertiaFactor = 0.74f;
    def.settleDotThreshold = 0.72f;
    def.readFromBottomFace = true;

    for (int opp = 0; opp < 4; ++opp) {
        const Vec3 n = normalize(-def.vertices[static_cast<size_t>(opp)]);
        PolyhedronFace f = makeFaceFromNormal(def.vertices, n, opp + 1, 0.05f);
        for (size_t i = 0; i < 3 && i < f.vertexIndices.size(); ++i) {
            f.cornerValues[i] = static_cast<int>(f.vertexIndices[i]) + 1;
        }
        def.faces.push_back(std::move(f));
    }
    return def;
}

PolyhedronDef buildD6() {
    PolyhedronDef def{};
    def.type = DieType::D6;
    def.vertices = {
        {-1, -1, -1}, {1, -1, -1}, {-1, 1, -1}, {1, 1, -1},
        {-1, -1,  1}, {1, -1,  1}, {-1, 1,  1}, {1, 1,  1}
    };
    def.restHeight = 1.0f;
    def.boundRadius = 1.18f;
    def.inertiaFactor = 2.0f / 3.0f;
    def.settleDotThreshold = 0.78f;
    def.readFromBottomFace = false;

    // Matches standard Western d6 layout (+Z=1, -Z=6, +Y=2, -Y=5, +X=3, -X=4)
    struct D6FaceSpec { Vec3 n; Vec3 u; Vec3 v; int val; };
    static constexpr D6FaceSpec kSpecs[6] = {
        {{ 0,  0,  1}, { 1,  0,  0}, { 0,  1,  0}, 1},
        {{ 0,  0, -1}, {-1,  0,  0}, { 0,  1,  0}, 6},
        {{ 0,  1,  0}, { 1,  0,  0}, { 0,  0, -1}, 2},
        {{ 0, -1,  0}, { 1,  0,  0}, { 0,  0,  1}, 5},
        {{ 1,  0,  0}, { 0,  1,  0}, { 0,  0,  1}, 3},
        {{-1,  0,  0}, { 0, -1,  0}, { 0,  0,  1}, 4}
    };
    for (const auto& sp : kSpecs) {
        PolyhedronFace f = makeFaceFromNormal(def.vertices, sp.n, sp.val, 0.05f);
        f.uAxis = sp.u;
        f.vAxis = sp.v;
        def.faces.push_back(std::move(f));
    }
    return def;
}

PolyhedronDef buildD8() {
    PolyhedronDef def{};
    def.type = DieType::D8;
    constexpr float s = 1.48f;
    def.vertices = {
        { s,  0,  0}, {-s,  0,  0},
        { 0,  s,  0}, { 0, -s,  0},
        { 0,  0,  s}, { 0,  0, -s}
    };
    def.restHeight = s / std::sqrt(3.0f);
    def.boundRadius = 1.12f;
    def.inertiaFactor = 0.62f;
    def.settleDotThreshold = 0.80f;
    def.readFromBottomFace = false;

    // 4 opposite pairs summing to 9
    static constexpr Vec3 kNormals[8] = {
        { 1,  1,  1}, {-1, -1, -1}, // 1, 8
        {-1,  1,  1}, { 1, -1, -1}, // 2, 7
        {-1, -1,  1}, { 1,  1, -1}, // 3, 6
        { 1, -1,  1}, {-1,  1, -1}  // 4, 5
    };
    static constexpr int kValues[8] = {1, 8, 2, 7, 3, 6, 4, 5};
    for (int i = 0; i < 8; ++i) {
        def.faces.push_back(makeFaceFromNormal(def.vertices, kNormals[i], kValues[i], 0.05f));
    }
    return def;
}

PolyhedronDef buildD10() {
    PolyhedronDef def{};
    def.type = DieType::D10;
    constexpr float r = 1.38f;
    constexpr float c = 1.32f;
    // Exact coplanarity ratio for pentagonal trapezohedron kites: tan^2(18 deg)
    const float cos36 = std::cos(kPi * 0.2f);
    const float zRing = c * (1.0f - cos36) / (1.0f + cos36);

    def.vertices.reserve(12);
    def.vertices.push_back({0.0f, 0.0f,  c}); // 0: top pole
    def.vertices.push_back({0.0f, 0.0f, -c}); // 1: bottom pole
    for (int k = 0; k < 5; ++k) {
        const float a = static_cast<float>(k) * (2.0f * kPi / 5.0f);
        def.vertices.push_back({r * std::cos(a), r * std::sin(a), zRing}); // 2..6: upper ring
    }
    for (int k = 0; k < 5; ++k) {
        const float a = static_cast<float>(k) * (2.0f * kPi / 5.0f) + (kPi / 5.0f);
        def.vertices.push_back({r * std::cos(a), r * std::sin(a), -zRing}); // 7..11: lower ring
    }

    const float nz = r / std::hypot(r, c + zRing);
    def.restHeight = c * nz;
    def.boundRadius = 1.15f;
    def.inertiaFactor = 0.68f;
    def.settleDotThreshold = 0.82f;
    def.readFromBottomFace = false;

    const Vec3 topPole = def.vertices[0];
    const Vec3 botPole = def.vertices[1];

    // Upper 5 kite faces (odd values: 1, 3, 5, 7, 9)
    for (int k = 0; k < 5; ++k) {
        const uint8_t u0 = static_cast<uint8_t>(2 + k);
        const uint8_t l0 = static_cast<uint8_t>(7 + k);
        const uint8_t u1 = static_cast<uint8_t>(2 + ((k + 1) % 5));
        const Vec3 e1 = def.vertices[u0] - topPole;
        const Vec3 e2 = def.vertices[u1] - topPole;
        Vec3 n = normalize(cross(e1, e2));
        if (dot(n, topPole) < 0.0f) n = -n;
        PolyhedronFace f = makeFaceFromNormal(def.vertices, n, 2 * k + 1, 0.04f, &topPole);
        // Ensure exact 4 kite vertices even with tight tolerance
        (void)l0;
        def.faces.push_back(std::move(f));
    }

    // Lower 5 kite faces (even values opposite upper faces so opposite sum == 11)
    static constexpr int kLowerVals[5] = {6, 4, 2, 10, 8};
    for (int k = 0; k < 5; ++k) {
        const uint8_t l0 = static_cast<uint8_t>(7 + k);
        const uint8_t l1 = static_cast<uint8_t>(7 + ((k + 1) % 5));
        const Vec3 e1 = def.vertices[l1] - botPole;
        const Vec3 e2 = def.vertices[l0] - botPole;
        Vec3 n = normalize(cross(e1, e2));
        if (dot(n, botPole) < 0.0f) n = -n;
        PolyhedronFace f = makeFaceFromNormal(def.vertices, n, kLowerVals[k], 0.04f, &botPole);
        def.faces.push_back(std::move(f));
    }
    return def;
}

PolyhedronDef buildD12() {
    PolyhedronDef def{};
    def.type = DieType::D12;
    const float phi = (1.0f + std::sqrt(5.0f)) * 0.5f;
    const float invPhi = 1.0f / phi;
    constexpr float s = 0.78f;

    // 20 vertices of regular dodecahedron
    for (int sx : {-1, 1}) {
        for (int sy : {-1, 1}) {
            for (int sz : {-1, 1}) {
                def.vertices.push_back(Vec3{static_cast<float>(sx), static_cast<float>(sy), static_cast<float>(sz)} * s);
            }
        }
    }
    for (int s1 : {-1, 1}) {
        for (int s2 : {-1, 1}) {
            const float f1 = static_cast<float>(s1);
            const float f2 = static_cast<float>(s2);
            def.vertices.push_back(Vec3{0.0f, f1 * invPhi, f2 * phi} * s);
            def.vertices.push_back(Vec3{f1 * invPhi, f2 * phi, 0.0f} * s);
            def.vertices.push_back(Vec3{f2 * phi, 0.0f, f1 * invPhi} * s);
        }
    }

    // 6 opposite pairs of pentagonal face normals (dual icosahedron vertices matching our cyclic vertex basis)
    const Vec3 halfNormals[6] = {
        {0.0f,  phi,  1.0f},
        {0.0f,  phi, -1.0f},
        { phi,  1.0f, 0.0f},
        { phi, -1.0f, 0.0f},
        { 1.0f, 0.0f,  phi},
        {-1.0f, 0.0f,  phi}
    };
    def.restHeight = s * (phi * phi) / std::sqrt(1.0f + phi * phi);
    def.boundRadius = 1.24f;
    def.inertiaFactor = 0.78f;
    def.settleDotThreshold = 0.88f;
    def.readFromBottomFace = false;

    for (int i = 0; i < 6; ++i) {
        const int vA = i + 1;
        const int vB = 13 - vA;
        def.faces.push_back(makeFaceFromNormal(def.vertices, halfNormals[i], vA, 0.05f));
        def.faces.push_back(makeFaceFromNormal(def.vertices, -halfNormals[i], vB, 0.05f));
    }
    return def;
}

PolyhedronDef buildD20() {
    PolyhedronDef def{};
    def.type = DieType::D20;
    const float phi = (1.0f + std::sqrt(5.0f)) * 0.5f;
    const float invPhi = 1.0f / phi;
    const float normScale = 1.44f / std::sqrt(1.0f + phi * phi);

    // 12 vertices of regular icosahedron
    for (int s1 : {-1, 1}) {
        for (int s2 : {-1, 1}) {
            const float f1 = static_cast<float>(s1);
            const float f2 = static_cast<float>(s2);
            def.vertices.push_back(Vec3{0.0f, f1, f2 * phi} * normScale);
            def.vertices.push_back(Vec3{f1, f2 * phi, 0.0f} * normScale);
            def.vertices.push_back(Vec3{f2 * phi, 0.0f, f1} * normScale);
        }
    }

    // 10 opposite pairs of triangular face normals (dual dodecahedron vertices matching our cyclic vertex basis)
    const Vec3 halfNormals[10] = {
        { 1.0f,   1.0f,  1.0f},
        { 1.0f,   1.0f, -1.0f},
        { 1.0f,  -1.0f,  1.0f},
        {-1.0f,   1.0f,  1.0f},
        { invPhi, 0.0f,  phi},
        {-invPhi, 0.0f,  phi},
        { 0.0f,   phi,   invPhi},
        { 0.0f,   phi,  -invPhi},
        { phi,    invPhi, 0.0f},
        { phi,   -invPhi, 0.0f}
    };
    def.restHeight = 1.44f * std::sqrt((5.0f + 2.0f * std::sqrt(5.0f)) / 15.0f);
    def.boundRadius = 1.30f;
    def.inertiaFactor = 0.84f;
    def.settleDotThreshold = 0.92f;
    def.readFromBottomFace = false;

    // Pair opposite faces to sum to 21
    static constexpr int kPairVals[10] = {20, 14, 8, 2, 18, 12, 6, 16, 10, 4};
    for (int i = 0; i < 10; ++i) {
        const int vA = kPairVals[i];
        const int vB = 21 - vA;
        def.faces.push_back(makeFaceFromNormal(def.vertices, halfNormals[i], vA, 0.05f));
        def.faces.push_back(makeFaceFromNormal(def.vertices, -halfNormals[i], vB, 0.05f));
    }
    return def;
}

} // namespace

const PolyhedronDef& getPolyhedronDef(DieType type) noexcept {
    static const std::array<PolyhedronDef, kDieTypeCount> kDefs = {
        buildD4(), buildD6(), buildD8(), buildD10(), buildD12(), buildD20()
    };
    const size_t idx = static_cast<size_t>(type);
    return kDefs[(idx < kDieTypeCount) ? idx : 1u];
}

DicePhysicsWorld::DicePhysicsWorld() = default;

void DicePhysicsWorld::setBounds(float width, float height) noexcept {
    boundsW_ = std::max(320.0f, width);
    boundsH_ = std::max(240.0f, height);
    for (auto& d : dice_) {
        const auto& poly = getPolyhedronDef(d.type);
        clampPositionToFrustum(d.pos, d.halfExtent * poly.boundRadius, boundsW_, boundsH_);
    }
}

int DicePhysicsWorld::spawnDie(float x, float y, float z, const DieStyle& style, float halfExtent, DieType type) {
    const auto& poly = getPolyhedronDef(type);
    DieBody d{};
    d.id = nextId_++;
    d.type = type;
    const float restZ = halfExtent * poly.restHeight;
    d.pos = {x, y, std::max(z, restZ)};
    d.halfExtent = halfExtent;
    d.mass = 1.0f;
    d.invMass = 1.0f;
    const float inertia = poly.inertiaFactor * d.mass * halfExtent * halfExtent;
    d.invInertia = 1.0f / std::max(1.0f, inertia);
    d.style = style;

    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    d.rot = normalize(Quat{dist(rng_), dist(rng_), dist(rng_), dist(rng_)});
    d.angVel = {dist(rng_) * 8.0f, dist(rng_) * 8.0f, dist(rng_) * 6.0f};
    d.vel = {dist(rng_) * 140.0f, dist(rng_) * 140.0f, 180.0f};
    updateTopValue(d);
    dice_.push_back(d);
    return d.id;
}

size_t DicePhysicsWorld::removeDiceByIds(const std::vector<int>& ids, size_t minRemaining) {
    if (ids.empty() || dice_.size() <= minRemaining) return 0;
    size_t removed = 0;
    for (int targetId : ids) {
        if (dice_.size() <= minRemaining) break;
        auto it = std::find_if(dice_.begin(), dice_.end(), [targetId](const DieBody& d) {
            return d.id == targetId && !d.grabbed;
        });
        if (it != dice_.end()) {
            dice_.erase(it);
            ++removed;
        }
    }
    return removed;
}

void DicePhysicsWorld::clear() {
    dice_.clear();
}

void DicePhysicsWorld::rollDie(int dieId, float vx, float vy) {
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    for (auto& d : dice_) {
        if (d.id != dieId || d.grabbed) continue;
        d.sleeping = false;
        d.sleepTimer = 0.0f;
        d.pos.z = std::max(d.pos.z, d.halfExtent + 6.0f);
        d.vel.x = (std::abs(vx) > 1.0f) ? vx : dist(rng_) * 420.0f;
        d.vel.y = (std::abs(vy) > 1.0f) ? vy : dist(rng_) * 420.0f;
        d.vel.z = 540.0f + std::abs(dist(rng_)) * 240.0f;
        d.angVel = {
            (dist(rng_) >= 0.0f ? 1.0f : -1.0f) * (10.0f + std::abs(dist(rng_)) * 14.0f),
            (dist(rng_) >= 0.0f ? 1.0f : -1.0f) * (10.0f + std::abs(dist(rng_)) * 14.0f),
            dist(rng_) * 12.0f
        };
    }
}

void DicePhysicsWorld::rollAll() {
    for (const auto& d : dice_) {
        rollDie(d.id);
    }
}

void DicePhysicsWorld::wakeAll() noexcept {
    for (auto& d : dice_) {
        if (!d.grabbed) {
            d.sleeping = false;
            d.sleepTimer = 0.0f;
        }
    }
}

void DicePhysicsWorld::setMotionEnabled(bool enabled) noexcept {
    motionEnabled_ = enabled;
    if (!motionEnabled_) {
        gravityDir_ = {0.0f, 0.0f, -1.0f};
        linAccel_ = {0.0f, 0.0f, 0.0f};
    }
}

void DicePhysicsWorld::setAccelerometer(float gx, float gy, float gz,
                                        float linAx, float linAy, float linAz) noexcept {
    if (!motionEnabled_) return;

    // Normalize incoming gravity direction (with safe fallback to flat table -Z)
    const Vec3 gRaw{gx, gy, gz};
    const float gLen = length(gRaw);
    if (gLen > 0.1f) {
        Vec3 gNorm = gRaw * (1.0f / gLen);
        // Apply a small XY deadzone (~0.09g) so resting nearly flat stays calm
        const float xyMag = std::hypot(gNorm.x, gNorm.y);
        if (xyMag < 0.09f) {
            gNorm.x = 0.0f;
            gNorm.y = 0.0f;
            gNorm.z = (gNorm.z <= 0.0f) ? -1.0f : 1.0f;
        }
        // Smooth slightly to filter MEMS high-frequency jitter
        gravityDir_.x = gravityDir_.x * 0.65f + gNorm.x * 0.35f;
        gravityDir_.y = gravityDir_.y * 0.65f + gNorm.y * 0.35f;
        gravityDir_.z = gravityDir_.z * 0.65f + gNorm.z * 0.35f;
    }

    // Store linear shake acceleration (clamped for numerical stability)
    const Vec3 aRaw{
        std::clamp(linAx, -45.0f, 45.0f),
        std::clamp(linAy, -45.0f, 45.0f),
        std::clamp(linAz, -45.0f, 45.0f)
    };
    const float aMag = length(aRaw);
    if (aMag > 1.15f) {
        linAccel_ = aRaw;
    }

    // Wake sleeping dice if the user tilts noticeably or shakes the device
    const float tiltXY = std::hypot(gravityDir_.x, gravityDir_.y);
    if (tiltXY > 0.22f || aMag > 2.0f || gravityDir_.z > 0.15f) {
        wakeAll();
    }
}

int DicePhysicsWorld::hitTest(float x, float y) const noexcept {
    int best = -1;
    float bestDistSq = 1e9f;
    for (int i = 0; i < static_cast<int>(dice_.size()); ++i) {
        const auto& d = dice_[static_cast<size_t>(i)];
        // Touch-friendly minimum grab radius even for realistically-sized dice
        const float r = std::max(d.halfExtent * 1.75f, 28.0f);
        const float dx = x - d.pos.x;
        const float dy = y - d.pos.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 <= r * r && d2 < bestDistSq) {
            bestDistSq = d2;
            best = i;
        }
    }
    return best;
}

void DicePhysicsWorld::grabDie(int index, uint32_t pointerId, float x, float y) {
    if (index < 0 || index >= static_cast<int>(dice_.size())) return;
    auto& d = dice_[static_cast<size_t>(index)];
    if (d.grabbed) return;
    const auto& poly = getPolyhedronDef(d.type);
    d.grabbed = true;
    d.sleeping = false;
    d.sleepTimer = 0.0f;
    d.ownerPointer = pointerId;
    d.grabOffset = {0.0f, 0.0f, 0.0f};
    d.grabTarget = {x, y, std::max(d.halfExtent * 4.0f, 58.0f)};
    clampPositionToFrustum(d.grabTarget, d.halfExtent * poly.boundRadius, boundsW_, boundsH_);
}

void DicePhysicsWorld::grabDiceGroup(const std::vector<int>& dieIds, uint32_t pointerId, float x, float y) {
    std::vector<DieBody*> group;
    group.reserve(dieIds.size());
    for (int id : dieIds) {
        for (auto& d : dice_) {
            if (d.id == id && !d.grabbed) {
                group.push_back(&d);
                break;
            }
        }
    }
    if (group.empty()) return;

    const size_t n = group.size();
    for (size_t i = 0; i < n; ++i) {
        DieBody& d = *group[i];
        const auto& poly = getPolyhedronDef(d.type);
        d.grabbed = true;
        d.sleeping = false;
        d.sleepTimer = 0.0f;
        d.ownerPointer = pointerId;

        if (n == 1) {
            d.grabOffset = {0.0f, 0.0f, 0.0f};
        } else {
            // Arrange grabbed dice into a snug "handful" cluster around the pointer
            const size_t ringSize = (n <= 6) ? n : ((i < 6) ? 6u : (n - 6u));
            const size_t ringIdx = (i < 6) ? i : (i - 6u);
            const float ringRadius = (i < 6) ? (d.halfExtent * (n == 2 ? 1.25f : 1.55f))
                                             : (d.halfExtent * 2.85f);
            const float ang = (static_cast<float>(ringIdx) / static_cast<float>(ringSize)) * (2.0f * kPi)
                            + ((i >= 6) ? (kPi / static_cast<float>(ringSize)) : 0.0f);
            d.grabOffset = {
                std::cos(ang) * ringRadius,
                std::sin(ang) * ringRadius,
                static_cast<float>(i % 2) * 10.0f
            };
        }

        d.grabTarget = {
            x + d.grabOffset.x,
            y + d.grabOffset.y,
            std::max(d.halfExtent * 4.0f, 58.0f) + d.grabOffset.z
        };
        clampPositionToFrustum(d.grabTarget, d.halfExtent * poly.boundRadius, boundsW_, boundsH_);
    }
}

void DicePhysicsWorld::moveGrabbedDie(uint32_t pointerId, float x, float y) {
    for (auto& d : dice_) {
        if (d.grabbed && d.ownerPointer == pointerId) {
            const auto& poly = getPolyhedronDef(d.type);
            d.grabTarget = {
                x + d.grabOffset.x,
                y + d.grabOffset.y,
                std::max(d.halfExtent * 4.0f, 58.0f) + d.grabOffset.z
            };
            clampPositionToFrustum(d.grabTarget, d.halfExtent * poly.boundRadius, boundsW_, boundsH_);
        }
    }
}

void DicePhysicsWorld::releaseGrabbedDie(uint32_t pointerId, float flickVx, float flickVy) {
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    int groupCount = 0;
    for (const auto& d : dice_) {
        if (d.grabbed && d.ownerPointer == pointerId) ++groupCount;
    }

    for (auto& d : dice_) {
        if (d.grabbed && d.ownerPointer == pointerId) {
            d.grabbed = false;
            d.ownerPointer = 0;
            d.grabOffset = {0.0f, 0.0f, 0.0f};
            d.sleeping = false;
            d.sleepTimer = 0.0f;
            const float speed = std::hypot(flickVx, flickVy);
            const float scatterXY = (groupCount > 1) ? 120.0f : 0.0f;
            const float scatterZ  = (groupCount > 1) ? 55.0f  : 0.0f;
            d.vel.x = std::clamp(flickVx * 0.72f + dist(rng_) * scatterXY, -1500.0f, 1500.0f);
            d.vel.y = std::clamp(flickVy * 0.72f + dist(rng_) * scatterXY, -1500.0f, 1500.0f);
            d.vel.z = std::clamp(180.0f + speed * 0.22f + dist(rng_) * scatterZ, 160.0f, 540.0f);
            // Natural spin coupled to throw direction + slight random tumble
            const float invR = 1.0f / std::max(10.0f, d.halfExtent);
            d.angVel.x = -d.vel.y * invR * 0.65f + dist(rng_) * 9.0f;
            d.angVel.y = d.vel.x * invR * 0.65f + dist(rng_) * 9.0f;
            d.angVel.z = dist(rng_) * 11.0f;
        }
    }
}

bool DicePhysicsWorld::allSettled() const noexcept {
    for (const auto& d : dice_) {
        if (d.grabbed || !d.sleeping) return false;
    }
    return !dice_.empty();
}

int DicePhysicsWorld::totalValue() const noexcept {
    int sum = 0;
    for (const auto& d : dice_) sum += d.topValue;
    return sum;
}

void DicePhysicsWorld::step(float dt) {
    constexpr float kFixedDt = 1.0f / 120.0f;
    accumulator_ = std::min(accumulator_ + dt, 0.06f);
    while (accumulator_ >= kFixedDt) {
        substep(kFixedDt);
        accumulator_ -= kFixedDt;
    }
}

void DicePhysicsWorld::substep(float dt) {
    constexpr float kGravityMag = 2350.0f; // Crisp tabletop scale (~14-26px halfExtent ≈ 1cm, 9.81 m/s^2)
    constexpr float kAccelPxPerMps2 = 240.0f; // 2350 / 9.81 ≈ 239.5 px/s^2 per m/s^2
    constexpr float kCeilingZ = 340.0f;
    const auto frustumWalls = computeFrustumWalls(boundsW_, boundsH_);

    const Vec3 effGravity = motionEnabled_
        ? Vec3{gravityDir_.x * kGravityMag, gravityDir_.y * kGravityMag, gravityDir_.z * kGravityMag}
        : Vec3{0.0f, 0.0f, -kGravityMag};
    const float shakeMag = motionEnabled_ ? length(linAccel_) : 0.0f;
    const Vec3 shakeForce = (motionEnabled_ && shakeMag > 1.15f)
        ? (linAccel_ * kAccelPxPerMps2)
        : Vec3{0.0f, 0.0f, 0.0f};
    std::uniform_real_distribution<float> jitterDist(-1.0f, 1.0f);

    for (auto& d : dice_) {
        if (d.grabbed) {
            // Spring-damped hand lift + gentle rattle spin while held
            const Vec3 diff = d.grabTarget - d.pos;
            d.vel = diff * 22.0f;
            d.pos += d.vel * dt;
            d.angVel.x += (-d.vel.y * 0.008f - d.angVel.x * 4.0f) * dt;
            d.angVel.y += (d.vel.x * 0.008f - d.angVel.y * 4.0f) * dt;
            d.angVel.z *= std::exp(-3.0f * dt);
            Quat spin{0.0f, d.angVel.x * 0.5f * dt, d.angVel.y * 0.5f * dt, d.angVel.z * 0.5f * dt};
            Quat dq = mul(spin, d.rot);
            d.rot = normalize({d.rot.w + dq.w, d.rot.x + dq.x, d.rot.y + dq.y, d.rot.z + dq.z});
            updateTopValue(d);
            continue;
        }

        if (d.sleeping) continue;

        // Gravity (tilt-aware when motion is enabled) + continuous shake acceleration + air drag
        d.vel += (effGravity + shakeForce) * dt;
        if (shakeMag > 2.2f) {
            // Impart natural tumble spin proportional to shake intensity so dice roll rather than slide flat
            const float spinGain = std::min(shakeMag - 2.0f, 22.0f) * 2.6f * dt;
            d.angVel.x += (-linAccel_.y * 0.22f + jitterDist(rng_)) * spinGain;
            d.angVel.y += (linAccel_.x * 0.22f + jitterDist(rng_)) * spinGain;
            d.angVel.z += jitterDist(rng_) * spinGain * 0.65f;
            // Small upward lift on strong lateral shakes so dice hop cleanly over felt friction
            if (d.pos.z <= d.halfExtent * 1.25f && shakeMag > 4.5f) {
                d.vel.z += std::min((shakeMag - 4.0f) * 55.0f, 420.0f) * dt;
            }
        }

        const float linDrag = std::exp(-0.45f * dt);
        const float angDrag = std::exp(-0.55f * dt);
        d.vel *= linDrag;
        d.angVel *= angDrag;

        // Integrate pose
        d.pos += d.vel * dt;
        Quat spin{0.0f, d.angVel.x * 0.5f * dt, d.angVel.y * 0.5f * dt, d.angVel.z * 0.5f * dt};
        Quat dq = mul(spin, d.rot);
        d.rot = normalize({d.rot.w + dq.w, d.rot.x + dq.x, d.rot.y + dq.y, d.rot.z + dq.z});

        // Floor (z = 0), virtual dice-tray ceiling, and 4 perspective-frustum screen-margin walls
        resolvePlaneContact(d, {0.0f, 0.0f, 1.0f}, 0.0f, floorRestitution_, floorFriction_);
        resolvePlaneContact(d, {0.0f, 0.0f, -1.0f}, -kCeilingZ, 0.45f, 0.25f);
        for (const auto& wall : frustumWalls) {
            resolvePlaneContact(d, wall.normal, wall.planeDist, 0.55f, 0.30f);
        }
    }

    // Decay transient shake acceleration smoothly between sensor events
    if (motionEnabled_) {
        linAccel_ *= std::exp(-12.0f * dt);
    }

    // Die-to-die 3D collisions
    for (size_t i = 0; i < dice_.size(); ++i) {
        for (size_t j = i + 1; j < dice_.size(); ++j) {
            resolveDieToDie(dice_[i], dice_[j]);
        }
    }

    // Re-clamp against floor and frustum walls so die-to-die separation cannot push a die off-screen
    for (auto& d : dice_) {
        if (d.grabbed || d.sleeping) continue;
        resolvePlaneContact(d, {0.0f, 0.0f, 1.0f}, 0.0f, 0.0f, floorFriction_);
        for (const auto& wall : frustumWalls) {
            resolvePlaneContact(d, wall.normal, wall.planeDist, 0.0f, 0.30f);
        }
    }

    // Sleep check, face-alignment settling torque, & settled face detection
    for (auto& d : dice_) {
        if (d.grabbed) continue;
        updateTopValue(d);
        if (d.sleeping) continue;

        const auto& poly = getPolyhedronDef(d.type);
        const float restZ = d.halfExtent * poly.restHeight;
        const float vSpeed = length(d.vel);
        const float wSpeed = length(d.angVel);
        const bool nearFloor = (d.pos.z <= restZ * 1.35f + 4.0f);

        // Find the face pointing most downward (-Z) — works uniformly for all polyhedra including D4
        auto findBottomFaceNormal = [&]() -> std::pair<Vec3, float> {
            Vec3 bestWorldN{0.0f, 0.0f, -1.0f};
            float bestDown = -2.0f; // dot(wn, {0, 0, -1}) == -wn.z
            for (const auto& f : poly.faces) {
                const Vec3 wn = rotateVec(d.rot, f.normal);
                const float down = -wn.z;
                if (down > bestDown) {
                    bestDown = down;
                    bestWorldN = wn;
                }
            }
            return {bestWorldN, bestDown};
        };

        // When low and slow on the table, apply gentle face-settling torque & damping
        // so the die lands solidly on its face instead of micro-rocking edge-to-edge.
        float bestDownForSleep = 0.0f;
        if (nearFloor && vSpeed < 190.0f && wSpeed < 7.5f) {
            const auto [bestWorldN, bestDown] = findBottomFaceNormal();
            bestDownForSleep = bestDown;
            if (bestDown > poly.settleDotThreshold) {
                const Vec3 tiltAxis = cross(bestWorldN, Vec3{0.0f, 0.0f, -1.0f});
                d.angVel += tiltAxis * (28.0f * dt);
                d.angVel *= std::exp(-8.5f * dt);
                d.vel.x *= std::exp(-5.5f * dt);
                d.vel.y *= std::exp(-5.5f * dt);
            }
        }

        const bool canSleep = !motionEnabled_ || (shakeMag < 1.8f && gravityDir_.z < -0.45f);
        const bool flatEnough = (bestDownForSleep > 0.985f && vSpeed < 48.0f && wSpeed < 2.2f);
        if (canSleep && d.pos.z <= restZ * 1.24f + 3.0f &&
            ((vSpeed < 36.0f && wSpeed < 1.35f) || flatEnough)) {
            d.sleepTimer += dt;
            if (d.sleepTimer > 0.12f) {
                // Snap bottom resting face cleanly to exact -Z while preserving natural yaw around Z
                const auto [bestWorldN, bestDown] = findBottomFaceNormal();
                const Vec3 axis = cross(bestWorldN, Vec3{0.0f, 0.0f, -1.0f});
                const float sinA = length(axis);
                if (sinA > 1e-4f) {
                    const float angle = std::atan2(sinA, std::clamp(bestDown, -1.0f, 1.0f));
                    const Vec3 u = axis * (1.0f / sinA);
                    const float half = angle * 0.5f;
                    const Quat alignQ{std::cos(half), u.x * std::sin(half), u.y * std::sin(half), u.z * std::sin(half)};
                    d.rot = normalize(mul(alignQ, d.rot));
                }
                d.pos.z = restZ;
                d.vel = {0.0f, 0.0f, 0.0f};
                d.angVel = {0.0f, 0.0f, 0.0f};
                d.sleeping = true;
                updateTopValue(d);
            }
        } else {
            d.sleepTimer = 0.0f;
        }
    }
}

void DicePhysicsWorld::resolvePlaneContact(DieBody& d, const Vec3& n, float planeDist,
                                           float restitution, float friction) {
    const float h = d.halfExtent;
    const auto& poly = getPolyhedronDef(d.type);

    float maxPen = 0.0f;
    Vec3 worldOffsets[24];
    float signedDists[24];
    const size_t vCount = std::min<size_t>(poly.vertices.size(), 24);

    for (size_t i = 0; i < vCount; ++i) {
        const Vec3 r = rotateVec(d.rot, poly.vertices[i] * h);
        const Vec3 worldPt = d.pos + r;
        const float sd = dot(worldPt, n) - planeDist;
        worldOffsets[i] = r;
        signedDists[i] = sd;
        if (sd < 0.0f && -sd > maxPen) {
            maxPen = -sd;
        }
    }

    if (maxPen <= 0.0f) return;

    // Include all vertices within a small manifold slop (0.9px) so resting 3-vertex faces (d4/d8/d20)
    // share the contact impulse instead of seesawing on a single penetrating vertex.
    Vec3 penCorners[24];
    int contactCount = 0;
    constexpr float kContactSlop = 0.9f;
    for (size_t i = 0; i < vCount; ++i) {
        if (signedDists[i] <= kContactSlop) {
            penCorners[contactCount++] = worldOffsets[i];
        }
    }
    if (contactCount == 0) return;

    // Positional correction
    d.pos += n * maxPen;

    // Sequential impulse across all penetrating corners (eliminates single-point edge-to-edge quivering)
    float peakImpactSpeed = 0.0f;
    const float invContacts = 1.0f / static_cast<float>(contactCount);
    for (int iter = 0; iter < 2; ++iter) {
        for (int c = 0; c < contactCount; ++c) {
            const Vec3& r = penCorners[c];
            const Vec3 vContact = d.vel + cross(d.angVel, r);
            const float vn = dot(vContact, n);
            if (vn >= 0.0f) continue;

            if (iter == 0 && std::abs(vn) > peakImpactSpeed) {
                peakImpactSpeed = std::abs(vn);
            }

            const float effRestitution = (std::abs(vn) < 95.0f) ? 0.0f : restitution;
            const Vec3 rCrossN = cross(r, n);
            const float denom = d.invMass + dot(rCrossN, rCrossN) * d.invInertia;
            const float jn = -(1.0f + effRestitution) * vn / std::max(1e-5f, denom) * invContacts;

            const Vec3 impulseN = n * jn;
            d.vel += impulseN * d.invMass;
            d.angVel += cross(r, impulseN) * d.invInertia;

            // Tangential Coulomb friction
            const Vec3 vPost = d.vel + cross(d.angVel, r);
            const Vec3 vTan = vPost - n * dot(vPost, n);
            const float tanSpeed = length(vTan);
            if (tanSpeed > 1e-3f) {
                const Vec3 tDir = vTan * (1.0f / tanSpeed);
                const Vec3 rCrossT = cross(r, tDir);
                const float denomT = d.invMass + dot(rCrossT, rCrossT) * d.invInertia;
                float jt = -tanSpeed / std::max(1e-5f, denomT) * invContacts;
                const float maxFriction = friction * jn;
                jt = std::clamp(jt, -maxFriction, maxFriction);

                const Vec3 impulseT = tDir * jt;
                d.vel += impulseT * d.invMass;
                d.angVel += cross(r, impulseT) * d.invInertia;
            }
        }
    }

    // Extra damping when multiple corners are resting on the table floor
    if (contactCount >= 2 && n.z > 0.9f) {
        const float damp = (contactCount >= 3) ? 0.74f : 0.90f;
        d.angVel *= damp;
        d.vel.x *= 0.93f;
        d.vel.y *= 0.93f;
    }

    const float soundThreshold = (contactCount >= 3 && n.z > 0.9f) ? 120.0f : 85.0f;
    if (onImpact_ && peakImpactSpeed > soundThreshold) {
        onImpact_(ImpactEvent{d.id, peakImpactSpeed, d.pos.x, d.pos.y, false});
    }
}

void DicePhysicsWorld::resolveDieToDie(DieBody& a, DieBody& b) {
    if (a.sleeping && b.sleeping) return;
    if (a.grabbed && b.grabbed) return;

    const auto& polyA = getPolyhedronDef(a.type);
    const auto& polyB = getPolyhedronDef(b.type);
    const Vec3 delta = b.pos - a.pos;
    const float minDist = a.halfExtent * polyA.boundRadius + b.halfExtent * polyB.boundRadius;
    const float distSq = dot(delta, delta);
    if (distSq >= minDist * minDist || distSq < 1e-5f) return;

    const float dist = std::sqrt(distSq);
    const Vec3 n = delta * (1.0f / dist);
    const float pen = minDist - dist;

    a.sleeping = false;
    b.sleeping = false;

    const float wA = a.grabbed ? 0.0f : a.invMass;
    const float wB = b.grabbed ? 0.0f : b.invMass;
    const float wSum = wA + wB;
    if (wSum <= 0.0f) return;

    a.pos -= n * (pen * (wA / wSum));
    b.pos += n * (pen * (wB / wSum));

    const Vec3 relVel = b.vel - a.vel;
    const float vn = dot(relVel, n);
    if (vn < 0.0f) {
        const float restitution = 0.45f;
        const float j = -(1.0f + restitution) * vn / wSum;
        const Vec3 imp = n * j;
        if (!a.grabbed) a.vel -= imp * a.invMass;
        if (!b.grabbed) b.vel += imp * b.invMass;

        // Add subtle spin transfer on die-to-die clack
        if (!a.grabbed) a.angVel += cross(n, relVel) * (0.002f);
        if (!b.grabbed) b.angVel -= cross(n, relVel) * (0.002f);

        if (onImpact_ && std::abs(vn) > 60.0f) {
            onImpact_(ImpactEvent{a.id, std::abs(vn), (a.pos.x + b.pos.x) * 0.5f, (a.pos.y + b.pos.y) * 0.5f, true});
        }
    }
}

void DicePhysicsWorld::updateTopValue(DieBody& d) noexcept {
    const auto& poly = getPolyhedronDef(d.type);
    float bestScore = -2.0f;
    int bestVal = 1;
    for (const auto& f : poly.faces) {
        const Vec3 wn = rotateVec(d.rot, f.normal);
        // D4 reads from the resting bottom face (-Z); all other dice read from the top face (+Z)
        const float score = poly.readFromBottomFace ? (-wn.z) : wn.z;
        if (score > bestScore) {
            bestScore = score;
            bestVal = f.value;
        }
    }
    d.topValue = bestVal;
}

} // namespace tabletop::physics

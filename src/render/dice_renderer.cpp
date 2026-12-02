#include "tabletop/render/dice_renderer.hpp"

#include "eatsbits/ui/batch_renderer_2d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <numeric>
#include <utility>

namespace tabletop::render {

namespace {

using tabletop::physics::DieBody;
using tabletop::physics::DieType;
using tabletop::physics::PolyhedronDef;
using tabletop::physics::PolyhedronFace;
using tabletop::physics::Vec3;
using tabletop::physics::cross;
using tabletop::physics::dot;
using tabletop::physics::getPolyhedronDef;
using tabletop::physics::normalize;
using tabletop::physics::rotateVec;
using eatsbits::ui::Point2D;

constexpr float kCamZ = 1450.0f;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kHalfPi = 1.57079632679489661923f;

inline Point2D project3D(const Vec3& p, float viewW, float viewH) noexcept {
    const float cx = viewW * 0.5f;
    const float cy = viewH * 0.5f;
    const float denom = std::max(120.0f, kCamZ - p.z);
    const float scale = kCamZ / denom;
    return {cx + (p.x - cx) * scale, cy + (p.y - cy) * scale};
}

inline void fillConvexPoly(eatsbits::ui::BatchRenderer2D& r,
                           const Point2D* pts, size_t count,
                           float red, float green, float blue, float alpha) {
    if (!pts || count < 3) return;
    for (size_t i = 1; i + 1 < count; ++i) {
        r.drawTriangle(pts[0].x, pts[0].y,
                       pts[i].x, pts[i].y,
                       pts[i + 1].x, pts[i + 1].y,
                       red, green, blue, alpha);
    }
}

// 2D Convex Hull (Andrew's monotone chain) for exact planar shadow silhouettes
std::vector<Point2D> convexHull2D(std::vector<Point2D> pts) {
    if (pts.size() <= 3) return pts;
    std::sort(pts.begin(), pts.end(), [](const Point2D& a, const Point2D& b) {
        return (a.x < b.x) || (a.x == b.x && a.y < b.y);
    });
    auto cross2 = [](const Point2D& O, const Point2D& A, const Point2D& B) {
        return (A.x - O.x) * (B.y - O.y) - (A.y - O.y) * (B.x - O.x);
    };
    std::vector<Point2D> h;
    h.reserve(pts.size() * 2);
    for (const auto& p : pts) {
        while (h.size() >= 2 && cross2(h[h.size() - 2], h.back(), p) <= 0.0f) h.pop_back();
        h.push_back(p);
    }
    const size_t lowerSize = h.size() + 1;
    for (size_t i = pts.size(); i-- > 0;) {
        const auto& p = pts[i];
        while (h.size() >= lowerSize && cross2(h[h.size() - 2], h.back(), p) <= 0.0f) h.pop_back();
        h.push_back(p);
    }
    if (!h.empty()) h.pop_back();
    return h;
}

std::vector<Point2D> expandHull(const std::vector<Point2D>& hull, float expandPx) {
    if (hull.size() < 3) return hull;
    float cx = 0.0f, cy = 0.0f;
    for (const auto& p : hull) { cx += p.x; cy += p.y; }
    cx /= static_cast<float>(hull.size());
    cy /= static_cast<float>(hull.size());
    std::vector<Point2D> out;
    out.reserve(hull.size());
    for (const auto& p : hull) {
        const float dx = p.x - cx;
        const float dy = p.y - cy;
        const float len = std::max(1e-4f, std::hypot(dx, dy));
        out.push_back({p.x + (dx / len) * expandPx, p.y + (dy / len) * expandPx});
    }
    return out;
}

struct FaceDef {
    Vec3 normal;
    Vec3 uAxis;
    Vec3 vAxis;
    int value;
};

// Matches DicePhysicsWorld::updateTopValue: +Z=1, -Z=6, +Y=2, -Y=5, +X=3, -X=4
constexpr FaceDef kMainFaces[6] = {
    {{ 0,  0,  1}, { 1,  0,  0}, { 0,  1,  0}, 1},
    {{ 0,  0, -1}, {-1,  0,  0}, { 0,  1,  0}, 6},
    {{ 0,  1,  0}, { 1,  0,  0}, { 0,  0, -1}, 2},
    {{ 0, -1,  0}, { 1,  0,  0}, { 0,  0,  1}, 5},
    {{ 1,  0,  0}, { 0,  1,  0}, { 0,  0,  1}, 3},
    {{-1,  0,  0}, { 0, -1,  0}, { 0,  0,  1}, 4}
};

struct PipCoord { float u; float v; };

void getPipsForValue(int val, std::vector<PipCoord>& out) {
    out.clear();
    constexpr float o = 0.46f;
    switch (val) {
        case 1:
            out.push_back({0.0f, 0.0f});
            break;
        case 2:
            out.push_back({-o, -o}); out.push_back({o, o});
            break;
        case 3:
            out.push_back({-o, -o}); out.push_back({0.0f, 0.0f}); out.push_back({o, o});
            break;
        case 4:
            out.push_back({-o, -o}); out.push_back({o, -o});
            out.push_back({-o,  o}); out.push_back({o,  o});
            break;
        case 5:
            out.push_back({-o, -o}); out.push_back({o, -o});
            out.push_back({0.0f, 0.0f});
            out.push_back({-o,  o}); out.push_back({o,  o});
            break;
        case 6:
            out.push_back({-o, -o}); out.push_back({o, -o});
            out.push_back({-o, 0.0f}); out.push_back({o, 0.0f});
            out.push_back({-o,  o}); out.push_back({o,  o});
            break;
        default:
            break;
    }
}

void shadeSurface(const Vec3& worldCenter, const Vec3& worldNormal,
                  const Vec3& camPos, const Vec3& lightPos,
                  float baseR, float baseG, float baseB,
                  float specStrength, float specPower,
                  float& outR, float& outG, float& outB) {
    const Vec3 L = normalize(lightPos - worldCenter);
    const Vec3 V = normalize(camPos - worldCenter);
    const Vec3 H = normalize(L + V);

    const float ndotl = std::max(0.0f, dot(worldNormal, L));
    const float ndotv = std::max(0.0f, dot(worldNormal, V));
    const float fresnel = std::pow(1.0f - ndotv, 3.0f) * 0.14f;
    const float spec = std::pow(std::max(0.0f, dot(worldNormal, H)), specPower) * specStrength;

    // Warm overhead lamp + subtle cool ambient + grazing Fresnel sheen
    const float diff = 0.36f + ndotl * 0.68f;
    outR = std::clamp(baseR * diff * 1.03f + spec + fresnel, 0.0f, 1.0f);
    outG = std::clamp(baseG * diff * 1.00f + spec + fresnel, 0.0f, 1.0f);
    outB = std::clamp(baseB * diff * 0.96f + spec + fresnel * 1.05f, 0.0f, 1.0f);
}

// Precomputed unit rounded-cube mesh (corner radius = 0.25, 4 curved segments per edge/corner)
struct RoundedPatch {
    std::array<Vec3, 4> pts;
    int count{4};
    Vec3 normal;
    int mainFaceIdx{-1}; // 0..5 for flat pip faces, -1 for smooth fillets/corners
};

const std::vector<RoundedPatch>& getRoundedCubeMesh() {
    static const std::vector<RoundedPatch> mesh = []() {
        std::vector<RoundedPatch> patches;
        constexpr float r = 0.25f;
        constexpr float b = 1.0f - r; // 0.75 flat face half-width
        constexpr int kSegs = 4;      // 4 smooth curved steps per edge & corner octant

        auto pushQuad = [&](Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 n, int faceIdx = -1) {
            patches.push_back(RoundedPatch{{p0, p1, p2, p3}, 4, normalize(n), faceIdx});
        };
        auto pushTri = [&](Vec3 p0, Vec3 p1, Vec3 p2, Vec3 n) {
            patches.push_back(RoundedPatch{{p0, p1, p2, p2}, 3, normalize(n), -1});
        };

        // 1. 6 Flat main faces
        for (int fIdx = 0; fIdx < 6; ++fIdx) {
            const auto& f = kMainFaces[fIdx];
            const Vec3 p0 = f.normal + f.uAxis * (-b) + f.vAxis * (-b);
            const Vec3 p1 = f.normal + f.uAxis * ( b) + f.vAxis * (-b);
            const Vec3 p2 = f.normal + f.uAxis * ( b) + f.vAxis * ( b);
            const Vec3 p3 = f.normal + f.uAxis * (-b) + f.vAxis * ( b);
            pushQuad(p0, p1, p2, p3, f.normal, fIdx);
        }

        // 2. 12 Smooth cylindrical edge fillets (4 strips each = 48 smooth edge quads)
        for (int s1 = -1; s1 <= 1; s1 += 2) {
            for (int s2 = -1; s2 <= 1; s2 += 2) {
                const float f1 = static_cast<float>(s1);
                const float f2 = static_cast<float>(s2);

                for (int k = 0; k < kSegs; ++k) {
                    const float a0 = (static_cast<float>(k) / static_cast<float>(kSegs)) * kHalfPi;
                    const float a1 = (static_cast<float>(k + 1) / static_cast<float>(kSegs)) * kHalfPi;
                    const float am = 0.5f * (a0 + a1);
                    const float c0 = std::cos(a0), sn0 = std::sin(a0);
                    const float c1 = std::cos(a1), sn1 = std::sin(a1);
                    const float cm = std::cos(am), snm = std::sin(am);

                    // Parallel to X (fillet between Y=f1 and Z=f2)
                    {
                        const Vec3 q0{-b, f1 * (b + r * c0), f2 * (b + r * sn0)};
                        const Vec3 q1{ b, f1 * (b + r * c0), f2 * (b + r * sn0)};
                        const Vec3 q2{ b, f1 * (b + r * c1), f2 * (b + r * sn1)};
                        const Vec3 q3{-b, f1 * (b + r * c1), f2 * (b + r * sn1)};
                        pushQuad(q0, q1, q2, q3, Vec3{0.0f, f1 * cm, f2 * snm});
                    }
                    // Parallel to Y (fillet between X=f1 and Z=f2)
                    {
                        const Vec3 q0{f1 * (b + r * c0), -b, f2 * (b + r * sn0)};
                        const Vec3 q1{f1 * (b + r * c0),  b, f2 * (b + r * sn0)};
                        const Vec3 q2{f1 * (b + r * c1),  b, f2 * (b + r * sn1)};
                        const Vec3 q3{f1 * (b + r * c1), -b, f2 * (b + r * sn1)};
                        pushQuad(q0, q1, q2, q3, Vec3{f1 * cm, 0.0f, f2 * snm});
                    }
                    // Parallel to Z (fillet between X=f1 and Y=f2)
                    {
                        const Vec3 q0{f1 * (b + r * c0), f2 * (b + r * sn0), -b};
                        const Vec3 q1{f1 * (b + r * c0), f2 * (b + r * sn0),  b};
                        const Vec3 q2{f1 * (b + r * c1), f2 * (b + r * sn1),  b};
                        const Vec3 q3{f1 * (b + r * c1), f2 * (b + r * sn1), -b};
                        pushQuad(q0, q1, q2, q3, Vec3{f1 * cm, f2 * snm, 0.0f});
                    }
                }
            }
        }

        // 3. 8 Smooth spherical corner octants (4x4 spherical grid per corner)
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int sy = -1; sy <= 1; sy += 2) {
                for (int sz = -1; sz <= 1; sz += 2) {
                    const float fx = static_cast<float>(sx);
                    const float fy = static_cast<float>(sy);
                    const float fz = static_cast<float>(sz);
                    const Vec3 cornerBase{fx * b, fy * b, fz * b};

                    auto spherePt = [&](float theta, float phi) -> Vec3 {
                        const float st = std::sin(theta), ct = std::cos(theta);
                        const float sp = std::sin(phi), cp = std::cos(phi);
                        return cornerBase + Vec3{fx * st * cp, fy * st * sp, fz * ct} * r;
                    };

                    for (int i = 0; i < kSegs; ++i) {
                        const float t0 = (static_cast<float>(i) / static_cast<float>(kSegs)) * kHalfPi;
                        const float t1 = (static_cast<float>(i + 1) / static_cast<float>(kSegs)) * kHalfPi;
                        const float tm = 0.5f * (t0 + t1);
                        for (int j = 0; j < kSegs; ++j) {
                            const float p0 = (static_cast<float>(j) / static_cast<float>(kSegs)) * kHalfPi;
                            const float p1 = (static_cast<float>(j + 1) / static_cast<float>(kSegs)) * kHalfPi;
                            const float pm = 0.5f * (p0 + p1);

                            const Vec3 nMid{
                                fx * std::sin(tm) * std::cos(pm),
                                fy * std::sin(tm) * std::sin(pm),
                                fz * std::cos(tm)
                            };
                            if (i == 0) {
                                // Pole triangle at Z apex
                                pushTri(spherePt(0.0f, 0.0f), spherePt(t1, p0), spherePt(t1, p1), nMid);
                            } else {
                                pushQuad(spherePt(t0, p0), spherePt(t1, p0), spherePt(t1, p1), spherePt(t0, p1), nMid);
                            }
                        }
                    }
                }
            }
        }

        return patches;
    }();
    return mesh;
}

// Crisp geometric stroke polylines for digits 0-9 in normalized cell [-0.5..0.5] x [-0.5..0.5] (+v is down)
struct StrokeSeg { float u0, v0, u1, v1; };

void appendDigitStrokes(int digit, float offsetU, float scaleU, float scaleV, std::vector<StrokeSeg>& out) {
    auto addPoly = [&](std::initializer_list<std::pair<float, float>> pts) {
        if (pts.size() < 2) return;
        auto it = pts.begin();
        auto prev = *it++;
        for (; it != pts.end(); ++it) {
            out.push_back({
                offsetU + prev.first * scaleU, prev.second * scaleV,
                offsetU + it->first * scaleU,  it->second * scaleV
            });
            prev = *it;
        }
    };
    switch (digit) {
        case 0:
            addPoly({{-0.32f, -0.46f}, {0.32f, -0.46f}, {0.42f, -0.28f}, {0.42f, 0.28f},
                     {0.32f, 0.46f}, {-0.32f, 0.46f}, {-0.42f, 0.28f}, {-0.42f, -0.28f}, {-0.32f, -0.46f}});
            break;
        case 1:
            addPoly({{-0.22f, -0.32f}, {0.04f, -0.48f}, {0.04f, 0.48f}});
            addPoly({{-0.26f, 0.48f}, {0.32f, 0.48f}});
            break;
        case 2:
            addPoly({{-0.38f, -0.28f}, {-0.22f, -0.46f}, {0.22f, -0.46f}, {0.38f, -0.28f},
                     {0.36f, -0.06f}, {-0.38f, 0.46f}, {0.40f, 0.46f}});
            break;
        case 3:
            addPoly({{-0.36f, -0.36f}, {-0.18f, -0.46f}, {0.22f, -0.46f}, {0.38f, -0.28f},
                     {0.34f, -0.08f}, {0.06f, -0.01f}, {0.36f, 0.10f}, {0.40f, 0.30f},
                     {0.22f, 0.46f}, {-0.20f, 0.46f}, {-0.38f, 0.34f}});
            break;
        case 4:
            addPoly({{0.22f, 0.48f}, {0.22f, -0.46f}, {-0.42f, 0.16f}, {0.42f, 0.16f}});
            break;
        case 5:
            addPoly({{0.36f, -0.46f}, {-0.34f, -0.46f}, {-0.36f, -0.04f}, {0.18f, -0.04f},
                     {0.38f, 0.12f}, {0.38f, 0.32f}, {0.20f, 0.46f}, {-0.22f, 0.46f}, {-0.38f, 0.34f}});
            break;
        case 6:
            addPoly({{0.32f, -0.38f}, {0.14f, -0.46f}, {-0.18f, -0.46f}, {-0.38f, -0.22f},
                     {-0.40f, 0.28f}, {-0.20f, 0.46f}, {0.20f, 0.46f}, {0.38f, 0.28f},
                     {0.38f, 0.08f}, {0.20f, -0.06f}, {-0.22f, -0.06f}, {-0.38f, 0.08f}});
            break;
        case 7:
            addPoly({{-0.38f, -0.46f}, {0.40f, -0.46f}, {-0.10f, 0.48f}});
            break;
        case 8:
            addPoly({{-0.22f, -0.46f}, {0.22f, -0.46f}, {0.36f, -0.28f}, {0.32f, -0.08f},
                     {-0.32f, -0.04f}, {-0.38f, 0.16f}, {-0.38f, 0.32f}, {-0.20f, 0.46f},
                     {0.20f, 0.46f}, {0.38f, 0.32f}, {0.38f, 0.16f}, {0.32f, -0.04f}});
            addPoly({{-0.22f, -0.46f}, {-0.36f, -0.28f}, {-0.32f, -0.06f}});
            break;
        case 9:
            addPoly({{-0.32f, 0.38f}, {-0.14f, 0.46f}, {0.18f, 0.46f}, {0.38f, 0.22f},
                     {0.40f, -0.28f}, {0.20f, -0.46f}, {-0.20f, -0.46f}, {-0.38f, -0.28f},
                     {-0.38f, -0.08f}, {-0.20f, 0.06f}, {0.22f, 0.06f}, {0.38f, -0.08f}});
            break;
        default:
            break;
    }
}

void drawFaceNumber3D(eatsbits::ui::BatchRenderer2D& renderer,
                      const Vec3& origin,
                      const Vec3& wu,
                      const Vec3& wv,
                      const Vec3& wn,
                      const Vec3& lightPos,
                      int value,
                      bool underline69,
                      float glyphScale,
                      float strokePx,
                      float r, float g, float b,
                      float rimR, float rimG, float rimB,
                      float viewW, float viewH) {
    std::vector<StrokeSeg> segs;
    segs.reserve(24);
    if (value >= 10) {
        const int tens = value / 10;
        const int ones = value % 10;
        appendDigitStrokes(tens, -0.46f, 0.72f, 0.88f, segs);
        appendDigitStrokes(ones,  0.46f, 0.72f, 0.88f, segs);
    } else {
        appendDigitStrokes(value, 0.0f, 0.86f, 0.94f, segs);
        if (underline69 && (value == 6 || value == 9)) {
            segs.push_back({-0.30f, 0.62f, 0.30f, 0.62f});
        }
    }

    const Vec3 L = normalize(lightPos - origin);
    const Vec3 rimShift = (wu * (-dot(wu, L)) + wv * (-dot(wv, L))) * (glyphScale * 0.055f);

    // Subtle engraved rim highlight pass
    for (const auto& s : segs) {
        const Vec3 p0 = origin + rimShift + wu * (s.u0 * glyphScale) + wv * (s.v0 * glyphScale);
        const Vec3 p1 = origin + rimShift + wu * (s.u1 * glyphScale) + wv * (s.v1 * glyphScale);
        const Point2D sp0 = project3D(p0, viewW, viewH);
        const Point2D sp1 = project3D(p1, viewW, viewH);
        renderer.drawLine(sp0.x, sp0.y, sp1.x, sp1.y, rimR, rimG, rimB, 0.42f, strokePx * 1.15f);
    }

    // Crisp inked numeral pass
    const float faceLift = 0.004f;
    const Vec3 lift = wn * faceLift;
    for (const auto& s : segs) {
        const Vec3 p0 = origin + lift + wu * (s.u0 * glyphScale) + wv * (s.v0 * glyphScale);
        const Vec3 p1 = origin + lift + wu * (s.u1 * glyphScale) + wv * (s.v1 * glyphScale);
        const Point2D sp0 = project3D(p0, viewW, viewH);
        const Point2D sp1 = project3D(p1, viewW, viewH);
        renderer.drawLine(sp0.x, sp0.y, sp1.x, sp1.y, r, g, b, 0.96f, strokePx);
    }
}

void drawPolyhedronMesh(eatsbits::ui::BatchRenderer2D& renderer,
                        const DieBody& die,
                        float viewW,
                        float viewH,
                        const eatsbits::ui::LightSource2D& light) {
    const auto& poly = getPolyhedronDef(die.type);
    const Vec3 camPos{viewW * 0.5f, viewH * 0.5f, kCamZ};
    const Vec3 lightPos{light.x, light.y, std::max(420.0f, light.z)};
    const float h = die.halfExtent;

    const float bevelRatio = (die.type == DieType::D20) ? 0.13f
                           : (die.type == DieType::D12) ? 0.11f
                           : (die.type == DieType::D4)  ? 0.09f
                                                        : 0.10f;
    const int maxFaceVal = tabletop::physics::dieTypeSides(die.type);
    const bool underline69 = (die.type == DieType::D10 || die.type == DieType::D12 || die.type == DieType::D20);

    // Pre-transform all vertices into world space once
    std::vector<Vec3> wVerts;
    wVerts.reserve(poly.vertices.size());
    for (const auto& lv : poly.vertices) {
        wVerts.push_back(die.pos + rotateVec(die.rot, lv * h));
    }

    Point2D screenPoly[8];
    Point2D bevelQuad[4];

    for (const auto& f : poly.faces) {
        const size_t nVerts = f.vertexIndices.size();
        if (nVerts < 3 || nVerts > 8) continue;

        const Vec3 wn = normalize(rotateVec(die.rot, f.normal));
        const Vec3 wCenter = die.pos + rotateVec(die.rot, f.center * h);
        if (dot(wn, camPos - wCenter) <= 0.0f) continue;

        Vec3 insetWorld[8];
        for (size_t i = 0; i < nVerts; ++i) {
            const Vec3& wv = wVerts[f.vertexIndices[i]];
            insetWorld[i] = wv + (wCenter - wv) * bevelRatio;
        }

        // 1. Draw beveled edge strips around the face perimeter for crisp specular highlights
        for (size_t i = 0; i < nVerts; ++i) {
            const size_t next = (i + 1) % nVerts;
            const Vec3& a = wVerts[f.vertexIndices[i]];
            const Vec3& b = wVerts[f.vertexIndices[next]];
            const Vec3& bi = insetWorld[next];
            const Vec3& ai = insetWorld[i];

            const Vec3 edgeMid = (a + b) * 0.5f;
            const Vec3 outDir = normalize(edgeMid - wCenter);
            const Vec3 bevelN = normalize(wn * 0.72f + outDir * 0.28f);
            const Vec3 patchCenter = (a + b + ai + bi) * 0.25f;

            float br, bg, bb;
            shadeSurface(patchCenter, bevelN, camPos, lightPos,
                         die.style.bodyR, die.style.bodyG, die.style.bodyB,
                         0.36f, 26.0f, br, bg, bb);

            bevelQuad[0] = project3D(a, viewW, viewH);
            bevelQuad[1] = project3D(b, viewW, viewH);
            bevelQuad[2] = project3D(bi, viewW, viewH);
            bevelQuad[3] = project3D(ai, viewW, viewH);
            fillConvexPoly(renderer, bevelQuad, 4, br, bg, bb, 1.0f);
        }

        // 2. Draw flat inset main face
        float fr, fg, fb;
        shadeSurface(wCenter, wn, camPos, lightPos,
                     die.style.bodyR, die.style.bodyG, die.style.bodyB,
                     0.20f, 44.0f, fr, fg, fb);
        for (size_t i = 0; i < nVerts; ++i) {
            screenPoly[i] = project3D(insetWorld[i], viewW, viewH);
        }
        fillConvexPoly(renderer, screenPoly, nVerts, fr, fg, fb, 1.0f);

        // 3. Draw 3D-projected face numerals
        const Vec3 L = normalize(lightPos - wCenter);
        const float faceShade = 0.48f + 0.52f * std::max(0.0f, dot(wn, L));
        const float rimR = std::min(1.0f, die.style.bodyR * faceShade * 1.18f);
        const float rimG = std::min(1.0f, die.style.bodyG * faceShade * 1.18f);
        const float rimB = std::min(1.0f, die.style.bodyB * faceShade * 1.18f);

        if (die.type == DieType::D4) {
            // Authentic top-reading D4: print each vertex's number near that corner, pointing toward the tip
            const float glyphScale = h * 0.42f;
            const float strokePx = std::clamp(h * 0.085f, 1.4f, 2.5f);
            for (size_t i = 0; i < 3 && i < nVerts; ++i) {
                const Vec3& cornerW = wVerts[f.vertexIndices[i]];
                const Vec3 numOrigin = wCenter + (cornerW - wCenter) * 0.52f;
                const Vec3 toCorner = normalize(cornerW - wCenter);
                const Vec3 localV = -toCorner;
                const Vec3 localU = normalize(cross(localV, wn));
                const int val = f.cornerValues[i];
                const bool isMax = (val == 4);
                const float nr = (isMax ? die.style.onePipR : die.style.pipR) * faceShade;
                const float ng = (isMax ? die.style.onePipG : die.style.pipG) * faceShade;
                const float nb = (isMax ? die.style.onePipB : die.style.pipB) * faceShade;
                drawFaceNumber3D(renderer, numOrigin, localU, localV, wn, lightPos,
                                 val, false, glyphScale, strokePx,
                                 nr, ng, nb, rimR, rimG, rimB, viewW, viewH);
            }
        } else {
            const Vec3 wu = normalize(rotateVec(die.rot, f.uAxis));
            const Vec3 wv = normalize(rotateVec(die.rot, f.vAxis));
            const float glyphScale = (die.type == DieType::D20) ? (h * 0.44f)
                                   : (die.type == DieType::D12) ? (h * 0.56f)
                                   : (die.type == DieType::D10) ? (h * 0.50f)
                                                                : (h * 0.58f); // D8
            const float strokePx = (die.type == DieType::D20)
                ? std::clamp(h * 0.075f, 1.3f, 2.2f)
                : std::clamp(h * 0.092f, 1.5f, 2.7f);

            // Slight optical shift for D10 kites toward the wider lower half of the kite
            const Vec3 numOrigin = (die.type == DieType::D10)
                ? (wCenter + wv * (h * 0.08f))
                : wCenter;

            const bool isAccent = (f.value == maxFaceVal);
            const float nr = (isAccent ? die.style.onePipR : die.style.pipR) * faceShade;
            const float ng = (isAccent ? die.style.onePipG : die.style.pipG) * faceShade;
            const float nb = (isAccent ? die.style.onePipB : die.style.pipB) * faceShade;

            drawFaceNumber3D(renderer, numOrigin, wu, wv, wn, lightPos,
                             f.value, underline69, glyphScale, strokePx,
                             nr, ng, nb, rimR, rimG, rimB, viewW, viewH);
        }
    }
}

} // namespace

void DiceRenderer::drawDice(eatsbits::ui::BatchRenderer2D& renderer,
                            const std::vector<DieBody>& dice,
                            float viewW,
                            float viewH,
                            const eatsbits::ui::LightSource2D& light) const {
    if (dice.empty()) return;

    std::vector<size_t> order(dice.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return dice[a].pos.z < dice[b].pos.z;
    });

    for (size_t idx : order) {
        drawDieShadow(renderer, dice[idx], viewW, viewH, light);
    }
    for (size_t idx : order) {
        drawDieMesh(renderer, dice[idx], viewW, viewH, light);
    }
}

void DiceRenderer::drawDieShadow(eatsbits::ui::BatchRenderer2D& renderer,
                                 const DieBody& die,
                                 float viewW,
                                 float viewH,
                                 const eatsbits::ui::LightSource2D& light) const {
    const float h = die.halfExtent;
    const Vec3 lightPos{light.x, light.y, std::max(380.0f, light.z)};
    const auto& poly = getPolyhedronDef(die.type);

    std::vector<Point2D> shadowPts;
    if (die.type == DieType::D6) {
        // Sample rounded corners so the projected d6 shadow has soft rounded corners too
        const float b = 0.78f;
        shadowPts.reserve(24);
        for (int sx = -1; sx <= 1; sx += 2) {
            for (int sy = -1; sy <= 1; sy += 2) {
                for (int sz = -1; sz <= 1; sz += 2) {
                    const float fx = static_cast<float>(sx);
                    const float fy = static_cast<float>(sy);
                    const float fz = static_cast<float>(sz);
                    const Vec3 localPts[3] = {
                        Vec3{fx, fy * b, fz * b} * h,
                        Vec3{fx * b, fy, fz * b} * h,
                        Vec3{fx * b, fy * b, fz} * h
                    };
                    for (const auto& lp : localPts) {
                        const Vec3 wp = die.pos + rotateVec(die.rot, lp);
                        const float dz = lightPos.z - wp.z;
                        const float t = (dz > 1.0f) ? (wp.z / dz) : 0.0f;
                        const Vec3 sp{
                            wp.x + (wp.x - lightPos.x) * t,
                            wp.y + (wp.y - lightPos.y) * t,
                            0.0f
                        };
                        shadowPts.push_back(project3D(sp, viewW, viewH));
                    }
                }
            }
        }
    } else {
        shadowPts.reserve(poly.vertices.size());
        for (const auto& lv : poly.vertices) {
            const Vec3 wp = die.pos + rotateVec(die.rot, lv * h);
            const float dz = lightPos.z - wp.z;
            const float t = (dz > 1.0f) ? (wp.z / dz) : 0.0f;
            const Vec3 sp{
                wp.x + (wp.x - lightPos.x) * t,
                wp.y + (wp.y - lightPos.y) * t,
                0.0f
            };
            shadowPts.push_back(project3D(sp, viewW, viewH));
        }
    }

    const auto hull = convexHull2D(std::move(shadowPts));
    if (hull.size() < 3) return;

    const float restZ = die.halfExtent * poly.restHeight;
    const float elev = std::max(0.0f, die.pos.z - restZ);
    const float softness = 2.8f + elev * 0.12f;
    const float alphaFade = std::clamp(1.0f - elev / 380.0f, 0.25f, 1.0f);

    const auto outer = expandHull(hull, softness);
    fillConvexPoly(renderer, outer.data(), outer.size(), 0.01f, 0.03f, 0.02f, 0.16f * alphaFade);
    const auto mid = expandHull(hull, softness * 0.32f);
    fillConvexPoly(renderer, mid.data(), mid.size(), 0.01f, 0.02f, 0.02f, 0.28f * alphaFade);
}

void DiceRenderer::drawDieMesh(eatsbits::ui::BatchRenderer2D& renderer,
                               const DieBody& die,
                               float viewW,
                               float viewH,
                               const eatsbits::ui::LightSource2D& light) const {
    if (die.type != DieType::D6) {
        drawPolyhedronMesh(renderer, die, viewW, viewH, light);
        return;
    }
    const Vec3 camPos{viewW * 0.5f, viewH * 0.5f, kCamZ};
    const Vec3 lightPos{light.x, light.y, std::max(420.0f, light.z)};
    const float h = die.halfExtent;
    const auto& mesh = getRoundedCubeMesh();

    // 1. Render all front-facing smooth patches of the rounded cube
    Point2D screenPts[4];
    for (const auto& patch : mesh) {
        const Vec3 wn = normalize(rotateVec(die.rot, patch.normal));

        Vec3 wPts[4];
        Vec3 center{0.0f, 0.0f, 0.0f};
        for (int i = 0; i < patch.count; ++i) {
            wPts[i] = die.pos + rotateVec(die.rot, patch.pts[static_cast<size_t>(i)] * h);
            center += wPts[i];
        }
        center *= (1.0f / static_cast<float>(patch.count));

        if (dot(wn, camPos - center) <= 0.0f) continue;

        const bool isFillet = (patch.mainFaceIdx < 0);
        const float specStrength = isFillet ? 0.36f : 0.22f;
        const float specPower = isFillet ? 28.0f : 42.0f;

        float cr, cg, cb;
        shadeSurface(center, wn, camPos, lightPos,
                     die.style.bodyR, die.style.bodyG, die.style.bodyB,
                     specStrength, specPower, cr, cg, cb);

        for (int i = 0; i < patch.count; ++i) {
            screenPts[i] = project3D(wPts[i], viewW, viewH);
        }
        fillConvexPoly(renderer, screenPts, static_cast<size_t>(patch.count), cr, cg, cb, 1.0f);
    }

    // 2. Render 3D projected recessed pips on visible main faces
    constexpr float b = 0.75f;
    std::vector<PipCoord> pips;
    pips.reserve(6);
    constexpr int kSegs = 14;
    Point2D rimDisc[kSegs];
    Point2D coreDisc[kSegs];

    for (int fIdx = 0; fIdx < 6; ++fIdx) {
        const auto& f = kMainFaces[fIdx];
        const Vec3 wn = normalize(rotateVec(die.rot, f.normal));
        const Vec3 wCenter = die.pos + rotateVec(die.rot, f.normal * h);

        if (dot(wn, camPos - wCenter) <= 0.0f) continue;

        getPipsForValue(f.value, pips);
        const Vec3 wu = rotateVec(die.rot, f.uAxis);
        const Vec3 wv = rotateVec(die.rot, f.vAxis);
        const float pipRadius = (f.value == 1 ? 0.225f : 0.155f) * h;

        const bool isOne = (f.value == 1);
        const float pr = isOne ? die.style.onePipR : die.style.pipR;
        const float pg = isOne ? die.style.onePipG : die.style.pipG;
        const float pb = isOne ? die.style.onePipB : die.style.pipB;

        const Vec3 L = normalize(lightPos - wCenter);
        const float faceShade = 0.44f + 0.56f * std::max(0.0f, dot(wn, L));

        // Subtle rim highlight offset opposite light direction to simulate a drilled concave dimple
        const Vec3 rimShift = (wu * (-dot(wu, L)) + wv * (-dot(wv, L))) * (pipRadius * 0.16f);

        for (const auto& pc : pips) {
            const Vec3 pCenter = wCenter + wu * (pc.u * h * b) + wv * (pc.v * h * b);
            const Vec3 rimCenter = pCenter + rimShift;
            for (int s = 0; s < kSegs; ++s) {
                const float ang = (static_cast<float>(s) / static_cast<float>(kSegs)) * (2.0f * kPi);
                const float ca = std::cos(ang);
                const float sa = std::sin(ang);
                const Vec3 offset = wu * (ca * pipRadius) + wv * (sa * pipRadius);
                rimDisc[s] = project3D(rimCenter + offset * 1.08f, viewW, viewH);
                coreDisc[s] = project3D(pCenter + offset * 0.94f, viewW, viewH);
            }
            // Soft beveled catchlight rim around the recessed pip
            fillConvexPoly(renderer, rimDisc, kSegs,
                           std::min(1.0f, die.style.bodyR * faceShade * 1.18f),
                           std::min(1.0f, die.style.bodyG * faceShade * 1.18f),
                           std::min(1.0f, die.style.bodyB * faceShade * 1.18f), 0.55f);
            // Recessed matte pip interior
            fillConvexPoly(renderer, coreDisc, kSegs, pr * faceShade, pg * faceShade, pb * faceShade, 0.98f);
        }
    }
}

} // namespace tabletop::render

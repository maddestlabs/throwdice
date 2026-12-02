#include "solengine/procedural_background.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#if defined(_OPENMP)
#include <omp.h>
#endif

namespace solengine {

namespace {

constexpr float kPi = 3.14159265358979323846f;

inline float clampf(float v, float lo, float hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float mixf(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

inline float smoothstepf(float edge0, float edge1, float x) noexcept {
    const float denom = edge1 - edge0;
    if (std::abs(denom) < 1e-7f) return x < edge0 ? 0.0f : 1.0f;
    const float t = clampf((x - edge0) / denom, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float fractf(float x) noexcept {
    return x - std::floor(x);
}

inline double fractd(double x) noexcept {
    return x - std::floor(x);
}

// Deterministic 2D integer hash matching Eatscript VM's hash2D
inline float hash2D(int ix, int iy) noexcept {
    uint32_t h = static_cast<uint32_t>(ix) * 374761393u + static_cast<uint32_t>(iy) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
}

inline float smoothValueNoise2D(float x, float y) noexcept {
    const int ix = static_cast<int>(std::floor(x));
    const int iy = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);

    const float n00 = hash2D(ix, iy);
    const float n10 = hash2D(ix + 1, iy);
    const float n01 = hash2D(ix, iy + 1);
    const float n11 = hash2D(ix + 1, iy + 1);

    const float nx0 = n00 + (n10 - n00) * ux;
    const float nx1 = n01 + (n11 - n01) * ux;
    return nx0 + (nx1 - nx0) * uy;
}

inline float fbm2D(float x, float y) noexcept {
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    for (int i = 0; i < 4; ++i) {
        sum += amp * smoothValueNoise2D(x * freq, y * freq);
        freq *= 2.02f;
        amp *= 0.5f;
    }
    return sum;
}

// Fast per-pixel deterministic grain (OpenMP-safe, zero shared state)
inline float pixelRand(int x, int y, uint32_t seed) noexcept {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u ^
                 static_cast<uint32_t>(y) * 668265263u ^
                 seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
}

struct SurfaceCanvasSpec {
    float fillR{0.0f}, fillG{0.0f}, fillB{0.0f};
    bool hasBorder{false};
    float inset{18.0f};
    float borderWidth{1.8f};
    float borderR{0.0f}, borderG{0.0f}, borderB{0.0f};
};

// Lightweight pre-pass canvas fill + perimeter border (replaces CardCanvas fill_rect/stroke_rect)
inline void sampleCanvasBase(
    int x, int y, int w, int h,
    const SurfaceCanvasSpec& spec,
    float& outR, float& outG, float& outB
) noexcept {
    outR = spec.fillR;
    outG = spec.fillG;
    outB = spec.fillB;

    if (!spec.hasBorder) return;

    const float fx = static_cast<float>(x) + 0.5f;
    const float fy = static_cast<float>(y) + 0.5f;
    const float x0 = spec.inset;
    const float y0 = spec.inset;
    const float x1 = static_cast<float>(w) - spec.inset;
    const float y1 = static_cast<float>(h) - spec.inset;
    const float halfW = spec.borderWidth * 0.5f;

    const bool inOuter = (fx >= x0 - halfW && fx <= x1 + halfW &&
                          fy >= y0 - halfW && fy <= y1 + halfW);
    const bool inInner = (fx > x0 + halfW && fx < x1 - halfW &&
                          fy > y0 + halfW && fy < y1 - halfW);
    if (inOuter && !inInner) {
        outR = spec.borderR;
        outG = spec.borderG;
        outB = spec.borderB;
    }
}

struct PixelIn {
    float u, v;
    float nx, ny;
    float px, py;
    float inR, inG, inB;
    float u0, u1, u2, u3;
    float rnd;
};

struct PixelOut {
    float r, g, b;
};

// -----------------------------------------------------------------------------
// Native C++ Exported Procedural Shaders (ported 1:1 from themes/*.eats)
// -----------------------------------------------------------------------------

// 1. Royal Velvet (shader_royal_velvet)
inline PixelOut evalRoyalVelvet(const PixelIn& p) noexcept {
    const float dist = std::hypot(p.nx * 0.88f, p.ny);

    const float weave1 = fbm2D(p.nx * 95.0f + p.ny * 50.0f, p.ny * 95.0f - p.nx * 50.0f);
    const float weave2 = fbm2D(p.nx * 160.0f, p.ny * 160.0f) * 0.5f;
    const float fuzz = (weave1 + weave2 - 0.75f) * 0.16f;

    const float brushDrift = (fbm2D(p.nx * 2.8f, p.ny * 2.8f) - 0.5f) * 0.14f;
    const float luma = 0.50f + fuzz + brushDrift;
    const float lumaNorm = luma * 2.0f;

    const float tintR = (p.u3 > 0.5f) ? p.u0 : 0.56f;
    const float tintG = (p.u3 > 0.5f) ? p.u1 : 0.08f;
    const float tintB = (p.u3 > 0.5f) ? p.u2 : 0.11f;

    const float bodyScale = 0.65f + 0.35f * lumaNorm;
    const float sheen = (1.0f - smoothstepf(0.38f, 0.85f, luma)) * 0.075f;
    const float vig = 0.92f + 0.08f * smoothstepf(1.42f, 0.42f, dist);
    const float speck = (p.rnd - 0.5f) * 0.008f;

    const float baseR = (tintR * bodyScale + sheen) * vig;
    const float baseG = (tintG * bodyScale + sheen) * vig;
    const float baseB = (tintB * bodyScale + sheen) * vig;

    return {
        clampf(mixf(baseR + speck, p.inR, p.inR * 0.30f), 0.0f, 1.0f),
        clampf(mixf(baseG + speck, p.inG, p.inG * 0.30f), 0.0f, 1.0f),
        clampf(mixf(baseB + speck, p.inB, p.inB * 0.30f), 0.0f, 1.0f)
    };
}

// 2. Velvet Noir (shader_velvet_noir)
inline PixelOut evalVelvetNoir(const PixelIn& p) noexcept {
    const float dist = std::hypot(p.nx * 0.95f, p.ny);
    const float nap = (fbm2D(p.nx * 22.0f, p.ny * 22.0f) - 0.5f) * 0.045f;
    const float sheen = std::exp(-dist * 1.75f) * 0.08f;
    const float vig = smoothstepf(1.35f, 0.45f, dist);
    const float grain = (p.rnd - 0.5f) * 0.02f;

    return {
        clampf((p.inR + sheen + nap) * vig + grain, 0.0f, 1.0f),
        clampf((p.inG + sheen + nap) * vig + grain, 0.0f, 1.0f),
        clampf((p.inB + sheen + nap) * vig + grain, 0.0f, 1.0f)
    };
}

// 3. Leather / Aniline Nubuck (leather)
inline PixelOut evalLeatherNubuck(const PixelIn& p) noexcept {
    const float dist = std::hypot(p.nx * 0.95f, p.ny);
    const float pullup = fbm2D(p.nx * 2.8f, p.ny * 2.8f) * 0.18f;
    const float nap = (fbm2D(p.nx * 32.0f, p.ny * 32.0f) - 0.5f) * 0.08f;
    const float fuzz = (fbm2D(p.nx * 64.0f, p.ny * 64.0f) - 0.5f) * 0.04f;

    const float t = pullup + nap + fuzz + 0.5f;
    const float ur = mixf(0.36f, p.u0, p.u3);
    const float ug = mixf(0.18f, p.u1, p.u3);
    const float ub = mixf(0.08f, p.u2, p.u3);

    const float baseR = mixf(ur * 0.45f, ur * 1.35f, t);
    const float baseG = mixf(ug * 0.45f, ug * 1.35f, t);
    const float baseB = mixf(ub * 0.45f, ub * 1.35f, t);

    const float vig = smoothstepf(3.0f, 0.25f, dist);
    const float grain = (p.rnd - 0.5f) * 0.01f;

    return {
        clampf(baseR * vig + grain, 0.0f, 1.0f),
        clampf(baseG * vig + grain, 0.0f, 1.0f),
        clampf(baseB * vig + grain, 0.0f, 1.0f)
    };
}

// 4. Painted Wood (paintedwood)
inline PixelOut evalPaintedWood(const PixelIn& p) noexcept {
    const float dist = std::hypot(p.nx * 0.95f, p.ny);

    const float plankAngle = p.ny * 2.5f * kPi;
    const float plankSin = std::sin(plankAngle);
    const float plankCos = std::cos(plankAngle);
    const float plankDist = std::abs(plankSin);

    const float bevelZone = smoothstepf(0.048f, 0.004f, plankDist);
    const float bevelLight = clampf(plankSin * plankCos * 10.0f, -1.0f, 1.0f) * bevelZone * 0.045f;
    const float seamShade = 1.0f - smoothstepf(0.020f, 0.002f, plankDist) * 0.44f;

    const float grainDensity = smoothstepf(0.30f, 0.70f, fbm2D(p.nx * 1.5f + 3.7f, p.ny * 1.4f + 6.2f));
    const float grainFlame = std::sin(p.nx * 4.5f + p.ny * 3.5f) * 0.10f;
    const float grainWarp = fbm2D(p.nx * 2.8f + 7.3f, p.ny * 1.8f + 2.1f) * 0.25f + grainFlame;

    const float smoothGrain = (fbm2D(p.nx * 2.0f + 11.7f, p.ny * 22.0f + grainWarp) - 0.5f) * 0.09f;
    const float ringRaw = std::abs(std::sin((p.ny * 11.0f + grainWarp * 1.8f) * kPi));
    const float crispRings = (1.0f - ringRaw * ringRaw) * 0.10f;
    const float grain = mixf(smoothGrain, crispRings + smoothGrain * 0.5f, grainDensity);

    const float poreNoise = fbm2D(p.nx * 6.0f + 4.9f, p.ny * 75.0f);
    const float microPores = (smoothstepf(0.38f, 0.62f, poreNoise) - 0.5f) * 0.03f * grainDensity;
    const float wear = fbm2D(p.nx * 2.6f + 1.2f, p.ny * 2.4f + 4.5f);

    const float paintBaseR = mixf(0.27f, p.u0, p.u3);
    const float paintBaseG = mixf(0.25f, p.u1, p.u3);
    const float paintBaseB = mixf(0.22f, p.u2, p.u3);

    const float woodBaseR = mixf(0.28f, p.u0 * 0.92f, p.u3);
    const float woodBaseG = mixf(0.15f, p.u1 * 0.58f, p.u3);
    const float woodBaseB = mixf(0.09f, p.u2 * 0.40f, p.u3);

    const float woodR = woodBaseR + grain * 0.75f + microPores;
    const float woodG = woodBaseG + grain * 0.48f + microPores * 0.8f;
    const float woodB = woodBaseB + grain * 0.28f + microPores * 0.4f;

    const float paintR = paintBaseR + microPores * 0.4f;
    const float paintG = paintBaseG + microPores * 0.4f;
    const float paintB = paintBaseB + microPores * 0.4f;

    const float baseR = (mixf(woodR, paintR, wear) + bevelLight) * seamShade;
    const float baseG = (mixf(woodG, paintG, wear) + bevelLight) * seamShade;
    const float baseB = (mixf(woodB, paintB, wear) + bevelLight) * seamShade;

    const float vig = smoothstepf(3.0f, 0.25f, dist);
    const float speck = (p.rnd - 0.5f) * 0.012f;

    return {
        clampf(baseR * vig + speck, 0.0f, 1.0f),
        clampf(baseG * vig + speck, 0.0f, 1.0f),
        clampf(baseB * vig + speck, 0.0f, 1.0f)
    };
}

// 6. Timber Grain (timber_grain)
inline PixelOut evalTimberGrain(const PixelIn& p) noexcept {
    const float dist = std::hypot(p.nx * 0.95f, p.ny);

    double ux = static_cast<double>(p.px) * 1e-9;
    const double vy = static_cast<double>(p.v);

    double noise = 0.0;
    double amp = 1.0;
    for (int octave = 1; octave <= 6; ++octave) {
        noise += fractd(std::sin((ux * 12.9898 + vy * 78.233) * static_cast<double>(octave)) * 43758.5453) * amp;
        ux *= 8.0;
        amp *= 0.5;
    }

    const double whiteNoise = fractd(std::sin(static_cast<double>(p.px) * 12.9898 + static_cast<double>(p.py) * 78.233) * 43758.5453);
    float blended = static_cast<float>(noise * 0.5 + (noise - 0.5 * whiteNoise) * 0.5);
    blended = blended * 0.15f + 0.25f;

    const float hue = mixf(0.0f, 0.2f, blended);
    const float hr = clampf(std::abs(fractf(hue + 1.0f) * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);
    const float hg = clampf(std::abs(fractf(hue + 0.6666667f) * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);
    const float hb = clampf(std::abs(fractf(hue + 0.3333333f) * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);

    const float lum = hr * 0.299f + hg * 0.587f + hb * 0.114f;
    const float satR = mixf(hr, lum, 0.5f);
    const float satG = mixf(hg, lum, 0.5f);
    const float satB = mixf(hb, lum, 0.5f);

    const float ur = mixf(0.78f, p.u0, p.u3);
    const float ug = mixf(0.72f, p.u1, p.u3);
    const float ub = mixf(0.66f, p.u2, p.u3);

    const float scale = blended * 1.35f * smoothstepf(3.0f, 0.25f, dist);
    return {
        clampf(satR * ur * scale, 0.0f, 1.0f),
        clampf(satG * ug * scale, 0.0f, 1.0f),
        clampf(satB * ub * scale, 0.0f, 1.0f)
    };
}

// 7a. Workbench — White Oak (crown_oak_shader)
inline PixelOut evalWorkbenchCrownOak(const PixelIn& p) noexcept {
    const float dist = std::hypot(p.nx * 0.85f, p.ny);
    const float warpY = fbm2D(p.nx * 2.2f + 5.7f, p.ny * 1.8f + 1.2f) * 0.30f + std::sin(p.nx * 3.1f) * 0.06f;

    const float c1 = (p.nx + 0.35f) * (p.nx + 0.35f) * 0.38f;
    const float c2 = (p.nx - 0.45f) * (p.nx - 0.45f) * 0.30f;
    const float ringCoord = p.ny * 12.0f + (c1 < c2 ? c1 : c2) + warpY * 2.2f;

    const float ringVal = 0.5f + 0.5f * std::sin(ringCoord * kPi);
    const float latewood = smoothstepf(0.35f, 0.88f, ringVal) * 0.32f;
    const float medullaryRays = smoothstepf(0.70f, 0.85f, fbm2D(p.nx * 32.0f, p.ny * 18.0f)) * 0.12f;
    const float vesselPores = smoothstepf(0.65f, 0.86f, fbm2D(p.nx * 18.0f, p.ny * 160.0f)) * 0.40f;
    const float fibers = (fbm2D(p.nx * 10.0f, p.ny * 85.0f) - 0.5f) * 0.11f;
    const float drift = (fbm2D(p.nx * 1.5f, p.ny * 1.5f) - 0.5f) * 0.12f;

    const float woodR = 0.86f - latewood * 0.22f + medullaryRays * 0.14f - vesselPores * 0.44f + fibers * 0.4f + drift * 0.12f;
    const float woodG = 0.70f - latewood * 0.21f + medullaryRays * 0.12f - vesselPores * 0.40f + fibers * 0.3f + drift * 0.10f;
    const float woodB = 0.51f - latewood * 0.18f + medullaryRays * 0.09f - vesselPores * 0.34f + fibers * 0.2f + drift * 0.08f;

    const float vig = 0.94f + 0.06f * smoothstepf(1.45f, 0.50f, dist);
    const float speck = (p.rnd - 0.5f) * 0.010f;

    return {
        clampf(mixf(woodR * vig + speck, p.inR, p.inR * 0.35f), 0.0f, 1.0f),
        clampf(mixf(woodG * vig + speck, p.inG, p.inG * 0.35f), 0.0f, 1.0f),
        clampf(mixf(woodB * vig + speck, p.inB, p.inB * 0.35f), 0.0f, 1.0f)
    };
}

// 7b. Workbench — Golden Birch (birch_shader)
inline PixelOut evalWorkbenchGoldenBirch(const PixelIn& p) noexcept {
    const float dist = std::hypot(p.nx * 0.95f, p.ny);
    const float warp1 = fbm2D(p.nx * 1.8f, p.ny * 0.9f) * 0.35f;
    const float warp2 = std::sin(p.ny * 2.6f + warp1 * 1.8f) * 0.08f;
    const float flowX = p.nx * 13.5f + warp1 * 2.4f + warp2;

    const float ringVal = std::abs(std::sin(flowX * kPi));
    const float latewood = (1.0f - ringVal * ringVal) * 0.16f;

    const float figMask = smoothstepf(0.32f, 0.68f, fbm2D(p.nx * 1.6f + 3.1f, p.ny * 1.8f + 5.2f));
    const float flame = std::sin(flowX * 1.2f + p.ny * 6.5f) * 0.08f * figMask;
    const float fibers = (fbm2D(p.nx * 75.0f + warp1 * 2.5f, p.ny * 2.2f) - 0.5f) * 0.14f;
    const float pores = (smoothstepf(0.60f, 0.80f, fbm2D(p.nx * 140.0f, p.ny * 14.0f)) - 0.5f) * 0.06f * figMask;

    const float baseR = 0.82f + fibers * 0.6f;
    const float baseG = 0.62f + fibers * 0.5f;
    const float baseB = 0.36f + fibers * 0.3f;

    const float woodR = baseR - latewood * (baseR - 0.52f) + flame * 0.5f + pores * 0.4f;
    const float woodG = baseG - latewood * (baseG - 0.34f) + flame * 0.4f + pores * 0.3f;
    const float woodB = baseB - latewood * (baseB - 0.16f) + flame * 0.25f + pores * 0.2f;

    const float vig = smoothstepf(1.42f, 0.40f, dist);
    const float speck = (p.rnd - 0.5f) * 0.012f;

    return {
        clampf(mixf(woodR * vig, p.inR, p.inR * 0.35f) + speck, 0.0f, 1.0f),
        clampf(mixf(woodG * vig, p.inG, p.inG * 0.35f) + speck, 0.0f, 1.0f),
        clampf(mixf(woodB * vig, p.inB, p.inB * 0.35f) + speck, 0.0f, 1.0f)
    };
}

// 7c. Workbench — Artisan Birch (artisan_shader)
inline PixelOut evalWorkbenchArtisanBirch(const PixelIn& p) noexcept {
    const float dist = std::hypot(p.nx * 0.95f, p.ny);
    const float warp = fbm2D(p.nx * 2.1f + 1.4f, p.ny * 1.1f + 2.7f) * 0.38f;
    const float flowX = p.nx * 15.5f + warp * 2.8f + std::sin(p.ny * 2.2f) * 0.07f;

    const float ringRaw = std::abs(std::sin(flowX * kPi));
    const float latewood = (1.0f - ringRaw * ringRaw) * 0.20f;
    const float fibers = (fbm2D(p.nx * 85.0f + warp * 2.5f, p.ny * 2.4f) - 0.5f) * 0.16f;
    const float pores = (smoothstepf(0.62f, 0.82f, fbm2D(p.nx * 160.0f, p.ny * 16.0f)) - 0.5f) * 0.07f;

    const float scX = (p.nx + 0.42f) * 0.848f - (p.ny + 0.05f) * 0.530f;
    const float scY = (p.nx + 0.42f) * 0.530f + (p.ny + 0.05f) * 0.848f;
    const float scratchGroove = (1.0f - smoothstepf(0.0008f, 0.0042f, std::abs(scY))) *
                                (1.0f - smoothstepf(0.18f, 0.32f, std::abs(scX))) * 0.35f;
    const float scratchHighlight = (1.0f - smoothstepf(0.0025f, 0.0065f, std::abs(scY - 0.003f))) *
                                   (1.0f - smoothstepf(0.16f, 0.28f, std::abs(scX))) * 0.08f;

    const float rightDrift = smoothstepf(-0.25f, 0.95f, p.nx);
    const float mineralGrain = (fbm2D(p.nx * 3.5f + 4.2f, p.ny * 1.5f + 1.8f) - 0.5f) * 0.08f * rightDrift;
    const float patina = 1.0f - rightDrift * 0.08f + mineralGrain;

    const float baseR = 0.80f + fibers * 0.6f;
    const float baseG = 0.59f + fibers * 0.5f;
    const float baseB = 0.33f + fibers * 0.3f;

    const float woodR = (baseR - latewood * (baseR - 0.48f) + pores * 0.4f - scratchGroove + scratchHighlight) * patina;
    const float woodG = (baseG - latewood * (baseG - 0.30f) + pores * 0.3f - scratchGroove * 0.8f + scratchHighlight) * patina;
    const float woodB = (baseB - latewood * (baseB - 0.13f) + pores * 0.2f - scratchGroove * 0.6f + scratchHighlight * 0.5f) * patina;

    const float vig = smoothstepf(1.40f, 0.42f, dist);
    const float speck = (p.rnd - 0.5f) * 0.015f;

    return {
        clampf(mixf(woodR * vig, p.inR, p.inR * 0.35f) + speck, 0.0f, 1.0f),
        clampf(mixf(woodG * vig, p.inG, p.inG * 0.35f) + speck, 0.0f, 1.0f),
        clampf(mixf(woodB * vig, p.inB, p.inB * 0.35f) + speck, 0.0f, 1.0f)
    };
}

// 7d. Workbench — Honey Oak (oak_shader)
inline PixelOut evalWorkbenchHoneyOak(const PixelIn& p) noexcept {
    const float dist = std::hypot(p.nx * 0.85f, p.ny);

    const float k1X = p.nx - 0.50f;
    const float k1Y = p.ny + 0.22f;
    const float k1Dist = std::hypot(k1X * 2.2f, k1Y);
    const float k1Swirl = 0.14f / (k1Dist * 12.0f + 1.0f);
    const float k1Core = (1.0f - smoothstepf(0.012f, 0.045f, k1Dist)) * 0.45f;

    const float warpY = fbm2D(p.nx * 1.8f + 2.3f, p.ny * 1.5f + 4.1f) * 0.35f + std::sin(p.nx * 2.2f) * 0.07f + k1Swirl;
    const float cathedral = (p.nx + 0.15f) * (p.nx + 0.15f) * 0.24f;
    const float ringCoord = p.ny * 9.5f + cathedral + warpY * 1.8f;

    const float ringVal = 0.5f + 0.5f * std::sin(ringCoord * kPi);
    const float latewood = smoothstepf(0.30f, 0.85f, ringVal) * 0.28f;
    const float timberShade = (fbm2D(p.nx * 1.2f + 7.1f, p.ny * 2.8f + 1.9f) - 0.5f) * 0.15f;
    const float vesselPores = smoothstepf(0.66f, 0.86f, fbm2D(p.nx * 15.0f, p.ny * 150.0f)) * 0.38f;
    const float fibers = (fbm2D(p.nx * 8.0f, p.ny * 70.0f) - 0.5f) * 0.10f;

    const float woodR = 0.87f - latewood * 0.20f + timberShade * 0.10f + fibers * 0.4f - vesselPores * 0.42f - k1Core * 0.50f;
    const float woodG = 0.71f - latewood * 0.20f + timberShade * 0.09f + fibers * 0.3f - vesselPores * 0.38f - k1Core * 0.46f;
    const float woodB = 0.52f - latewood * 0.18f + timberShade * 0.07f + fibers * 0.2f - vesselPores * 0.32f - k1Core * 0.40f;

    const float vig = 0.94f + 0.06f * smoothstepf(1.45f, 0.50f, dist);
    const float speck = (p.rnd - 0.5f) * 0.010f;

    return {
        clampf(mixf(woodR * vig + speck, p.inR, p.inR * 0.35f), 0.0f, 1.0f),
        clampf(mixf(woodG * vig + speck, p.inG, p.inG * 0.35f), 0.0f, 1.0f),
        clampf(mixf(woodB * vig + speck, p.inB, p.inB * 0.35f), 0.0f, 1.0f)
    };
}

enum class NativeShaderKind : uint8_t {
    RoyalVelvet,
    VelvetNoir,
    LeatherNubuck,
    PaintedWood,
    TimberGrain,
    WorkbenchCrownOak,
    WorkbenchGoldenBirch,
    WorkbenchArtisanBirch,
    WorkbenchHoneyOak,
};

template <typename EvalFn>
void bakeWithShader(
    int w, int h,
    const SurfaceCanvasSpec& canvasSpec,
    const float uReg[4],
    uint32_t seed,
    std::vector<uint8_t>& outRgba,
    EvalFn&& evalFn
) {
    outRgba.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    uint8_t* dst = outRgba.data();

    const float invWm1 = 1.0f / static_cast<float>(std::max(1, w - 1));
    const float invHm1 = 1.0f / static_cast<float>(std::max(1, h - 1));
    const float aspect = static_cast<float>(h) / static_cast<float>(std::max(1, w));

    #pragma omp parallel for schedule(static)
    for (int y = 0; y < h; ++y) {
        const float v = static_cast<float>(y) * invHm1;
        const float ny = (v * 2.0f - 1.0f) * aspect;
        const float py = static_cast<float>(y);

        for (int x = 0; x < w; ++x) {
            const float u = static_cast<float>(x) * invWm1;
            const float nx = u * 2.0f - 1.0f;

            float inR = 0.0f, inG = 0.0f, inB = 0.0f;
            sampleCanvasBase(x, y, w, h, canvasSpec, inR, inG, inB);

            const PixelIn pin{
                u, v, nx, ny, static_cast<float>(x), py,
                inR, inG, inB,
                uReg[0], uReg[1], uReg[2], uReg[3],
                pixelRand(x, y, seed)
            };
            const PixelOut pout = evalFn(pin);

            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
            dst[idx + 0] = static_cast<uint8_t>(pout.r * 255.0f);
            dst[idx + 1] = static_cast<uint8_t>(pout.g * 255.0f);
            dst[idx + 2] = static_cast<uint8_t>(pout.b * 255.0f);
            dst[idx + 3] = 255u;
        }
    }
}

bool bakeNativeSurface(
    const TableThemeDef& themeDef,
    const ThemeOptionChoice* optChoice,
    int bakeW, int bakeH,
    uint32_t seed,
    std::vector<uint8_t>& outRgba,
    float& outLacquer,
    float& outReliefBump
) {
    if (bakeW <= 2 || bakeH <= 2) return false;

    float uReg[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (optChoice) {
        uReg[0] = optChoice->u[0];
        uReg[1] = optChoice->u[1];
        uReg[2] = optChoice->u[2];
        uReg[3] = optChoice->u[3];
    }

    outLacquer = themeDef.lacquer;
    outReliefBump = themeDef.reliefBump;

    SurfaceCanvasSpec spec{};
    NativeShaderKind kind = NativeShaderKind::RoyalVelvet;

    if (themeDef.id == "shader_royal_velvet") {
        kind = NativeShaderKind::RoyalVelvet;
        spec = {0.118f, 0.024f, 0.031f, true, 16.0f, 1.8f, 0.200f, 0.051f, 0.067f};
    } else if (themeDef.id == "shader_velvet_noir") {
        kind = NativeShaderKind::VelvetNoir;
        spec = {0.0706f, 0.0784f, 0.0902f, false, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    } else if (themeDef.id == "leather") {
        kind = NativeShaderKind::LeatherNubuck;
        const float ur = mixf(0.15f, uReg[0] * 0.45f, uReg[3]);
        const float ug = mixf(0.09f, uReg[1] * 0.45f, uReg[3]);
        const float ub = mixf(0.05f, uReg[2] * 0.45f, uReg[3]);
        spec = {ur, ug, ub, true, 18.0f, 1.8f, ur * 1.4f, ug * 1.4f, ub * 1.4f};
    } else if (themeDef.id == "paintedwood") {
        kind = NativeShaderKind::PaintedWood;
        const float ur = mixf(0.14f, uReg[0] * 0.55f, uReg[3]);
        const float ug = mixf(0.10f, uReg[1] * 0.50f, uReg[3]);
        const float ub = mixf(0.08f, uReg[2] * 0.45f, uReg[3]);
        spec = {ur, ug, ub, true, 18.0f, 1.8f, ur * 1.5f, ug * 1.5f, ub * 1.5f};
    } else if (themeDef.id == "timber_grain") {
        kind = NativeShaderKind::TimberGrain;
        const float ur = mixf(0.24f, uReg[0] * 0.30f, uReg[3]);
        const float ug = mixf(0.16f, uReg[1] * 0.22f, uReg[3]);
        const float ub = mixf(0.10f, uReg[2] * 0.16f, uReg[3]);
        spec = {ur, ug, ub, true, 18.0f, 1.8f, ur * 1.5f, ug * 1.5f, ub * 1.5f};
    } else if (themeDef.id == "workbench") {
        const std::string optId = optChoice ? optChoice->id : std::string("white_oak");
        if (optId == "golden_birch") {
            kind = NativeShaderKind::WorkbenchGoldenBirch;
            outLacquer = 0.60f;
            outReliefBump = 2.2f;
            spec = {0.7843f, 0.5804f, 0.3294f, false, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        } else if (optId == "artisan_birch") {
            kind = NativeShaderKind::WorkbenchArtisanBirch;
            outLacquer = 0.65f;
            outReliefBump = 2.2f;
            spec = {0.7608f, 0.5569f, 0.2902f, false, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        } else if (optId == "honey_oak") {
            kind = NativeShaderKind::WorkbenchHoneyOak;
            outLacquer = 0.95f;
            outReliefBump = 2.0f;
            spec = {0.8235f, 0.6588f, 0.4745f, false, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        } else {
            kind = NativeShaderKind::WorkbenchCrownOak;
            outLacquer = 0.50f;
            outReliefBump = 2.2f;
            spec = {0.8157f, 0.6588f, 0.4706f, false, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        }
    } else {
        return false;
    }

    switch (kind) {
        case NativeShaderKind::RoyalVelvet:
            bakeWithShader(bakeW, bakeH, spec, uReg, seed, outRgba, evalRoyalVelvet);
            break;
        case NativeShaderKind::VelvetNoir:
            bakeWithShader(bakeW, bakeH, spec, uReg, seed, outRgba, evalVelvetNoir);
            break;
        case NativeShaderKind::LeatherNubuck:
            bakeWithShader(bakeW, bakeH, spec, uReg, seed, outRgba, evalLeatherNubuck);
            break;
        case NativeShaderKind::PaintedWood:
            bakeWithShader(bakeW, bakeH, spec, uReg, seed, outRgba, evalPaintedWood);
            break;
        case NativeShaderKind::TimberGrain:
            bakeWithShader(bakeW, bakeH, spec, uReg, seed, outRgba, evalTimberGrain);
            break;
        case NativeShaderKind::WorkbenchCrownOak:
            bakeWithShader(bakeW, bakeH, spec, uReg, seed, outRgba, evalWorkbenchCrownOak);
            break;
        case NativeShaderKind::WorkbenchGoldenBirch:
            bakeWithShader(bakeW, bakeH, spec, uReg, seed, outRgba, evalWorkbenchGoldenBirch);
            break;
        case NativeShaderKind::WorkbenchArtisanBirch:
            bakeWithShader(bakeW, bakeH, spec, uReg, seed, outRgba, evalWorkbenchArtisanBirch);
            break;
        case NativeShaderKind::WorkbenchHoneyOak:
            bakeWithShader(bakeW, bakeH, spec, uReg, seed, outRgba, evalWorkbenchHoneyOak);
            break;
    }

    return true;
}

std::vector<TableThemeDef> buildBuiltinThemes() {
    std::vector<TableThemeDef> list;
    list.reserve(8);

    // 1. Royal Velvet
    {
        TableThemeDef d;
        d.id = "shader_royal_velvet";
        d.name = "Royal Velvet";
        d.lacquer = 0.0f;
        d.reliefBump = 2.4f;
        list.push_back(std::move(d));
    }

    // 2. Velvet Noir
    {
        TableThemeDef d;
        d.id = "shader_velvet_noir";
        d.name = "Velvet Noir";
        d.lacquer = 2.0f;
        d.reliefBump = 2.0f;
        list.push_back(std::move(d));
    }

    // 3. Leather (Aniline Nubuck)
    {
        TableThemeDef d;
        d.id = "leather";
        d.name = "Leather";
        d.lacquer = 1.5f;
        d.reliefBump = 4.0f;
        d.optionLabel = "Leather";
        d.options = {
            {"cognac",  "Cognac",  {0.36f, 0.18f, 0.08f, 1.0f}},
            {"camel",   "Camel",   {0.48f, 0.33f, 0.16f, 1.0f}},
            {"muscade", "Muscade", {0.38f, 0.22f, 0.12f, 1.0f}},
            {"latte",   "Latte",   {0.55f, 0.46f, 0.36f, 1.0f}},
            {"marron",  "Marron",  {0.20f, 0.11f, 0.06f, 1.0f}},
            {"white",   "White",   {0.72f, 0.70f, 0.66f, 1.0f}}
        };
        list.push_back(std::move(d));
    }

    // 4. Workbench
    {
        TableThemeDef d;
        d.id = "workbench";
        d.name = "Workbench";
        d.lacquer = 0.65f;
        d.reliefBump = 2.2f;
        d.optionLabel = "Wood";
        d.options = {
            {"white_oak",     "White Oak",     {0.0f, 0.0f, 0.0f, 0.0f}},
            {"golden_birch",  "Golden Birch",  {0.0f, 0.0f, 0.0f, 0.0f}},
            {"artisan_birch", "Artisan Birch", {0.0f, 0.0f, 0.0f, 0.0f}},
            {"honey_oak",     "Honey Oak",     {0.0f, 0.0f, 0.0f, 0.0f}}
        };
        list.push_back(std::move(d));
    }

    // 5. Painted Wood
    {
        TableThemeDef d;
        d.id = "paintedwood";
        d.name = "Painted Wood";
        d.lacquer = 1.0f;
        d.reliefBump = 2.2f;
        d.optionLabel = "Finish";
        d.options = {
            {"red_cedar",     "Red Cedar",     {0.27f, 0.25f, 0.22f, 1.0f}},
            {"slate_sage",    "Slate Sage",    {0.24f, 0.28f, 0.27f, 1.0f}},
            {"coastal_white", "Coastal White", {0.38f, 0.37f, 0.35f, 1.0f}},
            {"vintage_navy",  "Vintage Navy",  {0.15f, 0.20f, 0.28f, 1.0f}},
            {"barn_charcoal", "Barn Charcoal", {0.16f, 0.16f, 0.17f, 1.0f}}
        };
        list.push_back(std::move(d));
    }

    // 6. Timber Grain
    {
        TableThemeDef d;
        d.id = "timber_grain";
        d.name = "Timber Grain";
        d.lacquer = 0.55f;
        d.reliefBump = 2.0f;
        d.optionLabel = "Finish";
        d.options = {
            {"amber_oak",       "Amber Oak",       {0.78f, 0.72f, 0.66f, 1.0f}},
            {"cherry_mahogany", "Cherry Mahogany", {0.74f, 0.44f, 0.36f, 1.0f}},
            {"smoked_walnut",   "Smoked Walnut",   {0.48f, 0.38f, 0.32f, 1.0f}},
            {"bleached_ash",    "Bleached Ash",    {0.96f, 0.94f, 0.88f, 1.0f}},
            {"ebony_charcoal",  "Ebony Charcoal",  {0.30f, 0.28f, 0.28f, 1.0f}}
        };
        list.push_back(std::move(d));
    }

    return list;
}

} // namespace

struct ProceduralBackgroundSystem::Impl {
    std::vector<TableThemeDef> themes;
    std::string currentOption;

    std::vector<uint8_t> cachedBakedRgba;
    std::string cachedSlug;
    std::string cachedOption;
    int cachedW{0};
    int cachedH{0};

    float activeLacquer{0.55f};
    float activeReliefBump{2.0f};

    void ensureInitialized() {
        if (themes.empty()) {
            themes = buildBuiltinThemes();
        }
    }

    void invalidate() noexcept {
        cachedBakedRgba.clear();
        cachedW = 0;
        cachedH = 0;
        cachedSlug.clear();
        cachedOption.clear();
    }
};

ProceduralBackgroundSystem& ProceduralBackgroundSystem::instance() {
    static ProceduralBackgroundSystem inst;
    return inst;
}

ProceduralBackgroundSystem::ProceduralBackgroundSystem()
    : impl_(std::make_unique<Impl>()) {
    impl_->ensureInitialized();
}

ProceduralBackgroundSystem::~ProceduralBackgroundSystem() = default;

void ProceduralBackgroundSystem::scanThemesFolder(const std::string& /*themesDir*/) {
    if (impl_) impl_->ensureInitialized();
}

const std::vector<TableThemeDef>& ProceduralBackgroundSystem::availableThemes() const noexcept {
    if (impl_) impl_->ensureInitialized();
    return impl_->themes;
}

size_t ProceduralBackgroundSystem::findThemeIndex(const std::string& idOrName) const noexcept {
    if (!impl_) return 0;
    impl_->ensureInitialized();
    for (size_t i = 0; i < impl_->themes.size(); ++i) {
        if (impl_->themes[i].id == idOrName || impl_->themes[i].name == idOrName) {
            return i;
        }
    }
    return 0;
}

const TableThemeDef* ProceduralBackgroundSystem::getThemeDef(size_t index) const noexcept {
    if (!impl_) return nullptr;
    impl_->ensureInitialized();
    return (index < impl_->themes.size()) ? &impl_->themes[index] : nullptr;
}

void ProceduralBackgroundSystem::setThemeOption(const std::string& optionId) noexcept {
    if (!impl_) return;
    if (impl_->currentOption != optionId) {
        impl_->currentOption = optionId;
        impl_->invalidate();
    }
}

const std::string& ProceduralBackgroundSystem::themeOption() const noexcept {
    static const std::string kEmpty;
    return impl_ ? impl_->currentOption : kEmpty;
}

const ThemeOptionChoice* ProceduralBackgroundSystem::getActiveOption(const TableThemeDef& def) const noexcept {
    if (def.options.empty()) return nullptr;
    if (impl_ && !impl_->currentOption.empty()) {
        for (const auto& opt : def.options) {
            if (opt.id == impl_->currentOption) return &opt;
        }
    }
    return &def.options[0];
}

void ProceduralBackgroundSystem::invalidateCache() noexcept {
    if (impl_) impl_->invalidate();
}

float ProceduralBackgroundSystem::activeLacquer() const noexcept {
    return impl_ ? impl_->activeLacquer : 0.0f;
}

float ProceduralBackgroundSystem::activeReliefBump() const noexcept {
    return impl_ ? impl_->activeReliefBump : 2.4f;
}

void ProceduralBackgroundSystem::setActiveLacquer(float lacquer, float reliefBump) noexcept {
    if (!impl_) return;
    impl_->activeLacquer = lacquer;
    impl_->activeReliefBump = reliefBump;
}

void ProceduralBackgroundSystem::renderBackground(
    eatsbits::ui::BatchRenderer2D& r,
    float x, float y, float w, float h,
    const std::string& themeSlug,
    const eatsbits::ui::LightSource2D& /*light*/,
    uint32_t seed
) {
    if (w <= 0.0f || h <= 0.0f || !impl_) return;
    impl_->ensureInitialized();

    const size_t idx = findThemeIndex(themeSlug);
    const TableThemeDef* themeDef = getThemeDef(idx);
    if (!themeDef) return;

    const int bakeW = static_cast<int>(std::ceil(w));
    const int bakeH = static_cast<int>(std::ceil(h));
    const ThemeOptionChoice* optChoice = getActiveOption(*themeDef);
    const std::string activeOptId = optChoice ? optChoice->id : std::string();

    if (impl_->cachedSlug != themeDef->id ||
        impl_->cachedOption != activeOptId ||
        impl_->cachedW != bakeW ||
        impl_->cachedH != bakeH ||
        impl_->cachedBakedRgba.empty()) {
        if (bakeNativeSurface(*themeDef, optChoice, bakeW, bakeH, seed,
                              impl_->cachedBakedRgba,
                              impl_->activeLacquer, impl_->activeReliefBump)) {
            r.invalidateBgTexture();
            impl_->cachedSlug = themeDef->id;
            impl_->cachedOption = activeOptId;
            impl_->cachedW = bakeW;
            impl_->cachedH = bakeH;
        }
    }

    if (!impl_->cachedBakedRgba.empty() && impl_->cachedW > 0 && impl_->cachedH > 0) {
        r.setTableSurfaceLighting(impl_->activeLacquer, impl_->activeReliefBump);
        r.drawRgbaBitmap(x, y, w, h, impl_->cachedBakedRgba.data(), impl_->cachedW, impl_->cachedH, 1.0f);
    }
}

} // namespace solengine

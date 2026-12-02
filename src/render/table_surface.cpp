#include "tabletop/render/table_surface.hpp"

#include "eatstextures/proctex_runtime.hpp"
#include "eatsbits/ui/batch_renderer_2d.hpp"

#include <cmath>
#include <filesystem>

namespace tabletop::render {

namespace {

constexpr const char* kFallbackFeltScript = R"eats(
fiber_macro = tex.fbm(scale_x=6.0, scale_y=6.0, octaves=4, persistence=0.55)
fiber_micro = tex.fbm(scale_x=48.0, scale_y=48.0, octaves=3, persistence=0.60, seed_offset=17)
weave_grain = tex.weave(scale_x=64.0, scale_y=64.0, thread_width=0.65)
felt_base = tex.blend(fiber_macro, fiber_micro, mode="lerp", opacity=0.42)
felt_height = tex.blend(felt_base, weave_grain, mode="lerp", opacity=0.18)
albedo = tex.gradient_map(felt_height, [
    [0.00, "#0d2b1d"],
    [0.35, "#14422c"],
    [0.68, "#1b563a"],
    [1.00, "#246b49"]
])
shaded = tex.shade_pbr(albedo, felt_height, light_angle=135.0, elevation=0.72, ambient=0.68, diffuse=0.38, bump_strength=1.4)
tex.output(shaded)
)eats";

} // namespace

bool TableSurface::loadFromScript(const std::string& scriptPath, uint32_t texSize, uint32_t seed) {
    eatstextures::ProcTexRuntime runtime(texSize, texSize, seed);

    bool ok = false;
    if (!scriptPath.empty() && std::filesystem::exists(scriptPath)) {
        ok = runtime.executeScriptFile(scriptPath);
    }
    if (!ok) {
        ok = runtime.executeScriptSource(kFallbackFeltScript);
    }

    if (!ok) {
        lastError_ = runtime.lastError();
        return false;
    }

    const auto& img = runtime.outputImage();
    width_ = img.width;
    height_ = img.height;
    rgbaPixels_.resize(img.pixels.size() * 4u);
    auto toByte = [](float v) -> uint8_t {
        const float c = std::clamp(v, 0.0f, 1.0f);
        return static_cast<uint8_t>(std::lround(c * 255.0f));
    };
    for (size_t i = 0; i < img.pixels.size(); ++i) {
        rgbaPixels_[i * 4u + 0u] = toByte(img.pixels[i].r);
        rgbaPixels_[i * 4u + 1u] = toByte(img.pixels[i].g);
        rgbaPixels_[i * 4u + 2u] = toByte(img.pixels[i].b);
        rgbaPixels_[i * 4u + 3u] = toByte(img.pixels[i].a);
    }
    lastError_.clear();
    return isReady();
}

void TableSurface::draw(eatsbits::ui::BatchRenderer2D& renderer, float viewW, float viewH) const {
    if (!isReady()) {
        renderer.drawRect(0.0f, 0.0f, viewW, viewH, 0.09f, 0.28f, 0.19f, 1.0f);
        return;
    }

    // Tile seamless procedural texture across the full table plane
    const float tileW = static_cast<float>(width_);
    const float tileH = static_cast<float>(height_);
    for (float y = 0.0f; y < viewH; y += tileH) {
        for (float x = 0.0f; x < viewW; x += tileW) {
            renderer.drawRgbaBitmap(x, y, tileW, tileH, rgbaPixels_.data(),
                                    static_cast<int>(width_), static_cast<int>(height_), 1.0f);
        }
    }

    // Soft overhead pool-of-light vignette
    renderer.drawRectVignette(0.0f, 0.0f, viewW, viewH, 0.0f, 0.42f, 0.02f, 0.06f, 0.04f);
}

} // namespace tabletop::render

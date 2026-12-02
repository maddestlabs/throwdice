#ifndef SOLENGINE_CARD_CANVAS_HPP
#define SOLENGINE_CARD_CANVAS_HPP

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace eatsbits::eatscript {
class Evaluator;
struct FunctionDef;
}

namespace solengine {

/**
 * Lightweight 2D RGBA canvas used to bake procedural Eatscript tabletop themes.
 * Supports solid fills, strokes, embedded mineral maps (base64), and Eatscript
 * bytecode pixel shaders.
 */
class CardCanvas {
public:
    CardCanvas(int width, int height);
    ~CardCanvas();

    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }
    [[nodiscard]] const std::vector<uint8_t>& rgba() const noexcept { return rgba_; }
    [[nodiscard]] std::vector<uint8_t>& rgba() noexcept { return rgba_; }

    void clear(uint32_t color = 0x00000000);
    void setCornerRadius(float r) noexcept { cornerRadius_ = std::max(0.0f, r); }
    [[nodiscard]] float cornerRadius() const noexcept { return cornerRadius_; }

    void setLightSource(float x, float y, float z, float intensity = 1.0f) noexcept {
        hasLightSource_ = true;
        lightX_ = x;
        lightY_ = y;
        lightZ_ = z;
        lightIntensity_ = intensity;
    }

    // Basic Drawing Primitives
    void fillRect(float x, float y, float w, float h, uint32_t color);
    void strokeRect(float x, float y, float w, float h, uint32_t color, float lineWidth = 1.0f);

    // Embedded Mineral Map (Base64 JPEG/PNG)
    void drawMineralB64(const std::string& b64Data, float noiseAmp = 0.02f, bool cover = true, float tileSizePx = 512.0f);

    // Custom Eatscript Bytecode Pixel Shader
    void applyShader(eatsbits::eatscript::FunctionDef* funcDef, const std::string& inlineSource = "",
                     float intensity = 1.0f,
                     float u0 = 0.0f, float u1 = 0.0f, float u2 = 0.0f, float u3 = 0.0f);

    static uint32_t parseColor(const std::string& colorStr);
    static void bindToEvaluator(eatsbits::eatscript::Evaluator& eval, CardCanvas* canvas);

private:
    void blendPixel(int px, int py, uint8_t sr, uint8_t sg, uint8_t sb, float sa) noexcept;
    void applyMineralBuffer(const uint8_t* mineral, int imgW, int imgH,
                            float noiseAmp, bool cover, float tileSizePx);

    int width_{360};
    int height_{504};
    float cornerRadius_{0.0f};
    std::vector<uint8_t> rgba_;

    bool hasLightSource_{false};
    float lightX_{0.0f};
    float lightY_{0.0f};
    float lightZ_{550.0f};
    float lightIntensity_{1.0f};
};

} // namespace solengine

#endif // SOLENGINE_CARD_CANVAS_HPP

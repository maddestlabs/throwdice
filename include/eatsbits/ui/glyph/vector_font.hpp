#pragma once

#include <cstdint>
#include <string_view>
#include "eatsbits/ui/batch_renderer_2d.hpp"

namespace eatsbits::ui::glyph {

/**
 * @brief Bundled pre-baked 4-bit anti-aliased Terminus monospace font renderer.
 * Renders printable ASCII characters (32..126) from dual-strike (8x18 + 6x12)
 * packed alpha atlases uploaded once into BatchRenderer2D's R8 font texture.
 *
 * Characteristics:
 * - Zero external font file or runtime font rasterizer dependencies.
 * - Single textured quad (6 vertices) per glyph in BatchRenderer2D.
 * - Physical-pixel snapping for crisp UI text across HiDPI and scaled modes.
 */

/// Renders a single printable ASCII character inside a cell of size (w, h).
/// Returns true if character was rendered (cp in 32..126), false otherwise.
bool renderVectorFontGlyph(BatchRenderer2D& r, uint32_t cp,
                           float x, float y, float w, float h,
                           float red, float green, float blue, float alpha = 1.0f);

/// High-level string drawing routine using the bundled Terminus font.
void drawVectorText(BatchRenderer2D& r, float x, float y, float size,
                    std::string_view text,
                    float red, float green, float blue, float alpha = 1.0f);

inline void drawVectorText(BatchRenderer2D& r, std::string_view text, float x, float y, float size,
                           float red, float green, float blue, float alpha = 1.0f) {
    drawVectorText(r, x, y, size, text, red, green, blue, alpha);
}

/// Returns the advance width of a string rendered with drawVectorText.
[[nodiscard]] float getVectorTextWidth(float size, std::string_view text) noexcept;

} // namespace eatsbits::ui::glyph

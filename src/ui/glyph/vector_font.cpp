#include "eatsbits/ui/glyph/vector_font.hpp"
#include "eatsbits/ui/glyph/terminus_aa_font.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace eatsbits::ui::glyph {

namespace {

constexpr uint32_t kTerminusAtlasVersion = 0x54455232u; // "TER2" (8x18 + 6x12 dual-strike)
constexpr float kFontTextureSize = 1024.0f;

void unpack4BitInto(uint8_t* dstBuf, int dstStride, int dstY,
                    int srcW, int srcH, const uint8_t* packed4Bit) {
    for (int row = 0; row < srcH; ++row) {
        uint8_t* dstRow = dstBuf + static_cast<size_t>((dstY + row) * dstStride);
        const int srcPixelBase = row * srcW;
        for (int col = 0; col < srcW; col += 2) {
            const uint8_t packed = packed4Bit[(srcPixelBase + col) / 2];
            dstRow[col + 0] = static_cast<uint8_t>((packed & 0x0Fu) * 17u);
            dstRow[col + 1] = static_cast<uint8_t>((packed >> 4) * 17u);
        }
    }
}

void ensureTerminusAtlasUploaded(BatchRenderer2D& r) {
    if (r.getFontAtlasVersion() == kTerminusAtlasVersion) return;

    // WebGPU requires bytesPerRow to be a multiple of 256 for multi-row texture writes,
    // and updateFontTexture expects (x, y) to index into both source and destination.
    // Pack both 8x18 (rows 0..119) and 6x12 (rows 128..211) into one 256-stride upload at (0,0).
    constexpr int kUploadStride = 256;
    constexpr int kUploadW = (kTerminusAtlasW > kTerminusSmallAtlasW) ? kTerminusAtlasW : kTerminusSmallAtlasW;
    constexpr int kUploadH = kTerminusSmallAtlasY + kTerminusSmallAtlasH;
    std::vector<uint8_t> unpacked(static_cast<size_t>(kUploadStride * kUploadH), 0);

    unpack4BitInto(unpacked.data(), kUploadStride, 0,
                   kTerminusAtlasW, kTerminusAtlasH, kTerminusAtlas4Bit);
    unpack4BitInto(unpacked.data(), kUploadStride, kTerminusSmallAtlasY,
                   kTerminusSmallAtlasW, kTerminusSmallAtlasH, kTerminusSmallAtlas4Bit);

    r.updateFontAtlas(0, 0, kUploadW, kUploadH,
                      unpacked.data(), kUploadStride, kUploadH);
    r.setFontAtlasVersion(kTerminusAtlasVersion);
}

} // anonymous namespace

bool renderVectorFontGlyph(BatchRenderer2D& r, uint32_t cp,
                           float x, float y, float w, float h,
                           float red, float green, float blue, float alpha) {
    if (cp < static_cast<uint32_t>(kTerminusFirstChar) ||
        cp > static_cast<uint32_t>(kTerminusLastChar)) {
        return false;
    }
    if (cp == 32) return true; // Space

    ensureTerminusAtlasUploaded(r);

    float physScaleX = 1.0f;
    float physScaleY = 1.0f;
    r.getActivePixelScale(physScaleX, physScaleY);
    const float physH = h * physScaleY;
    const bool useSmallStrike = (physH <= 9.0f);

    const int idx = static_cast<int>(cp) - kTerminusFirstChar;
    float u0, v0, u1, v1, gh;
    if (useSmallStrike) {
        const int col = idx % kTerminusSmallCols;
        const int row = idx / kTerminusSmallCols;
        const float px0 = static_cast<float>(col * kTerminusSmallCellW + kTerminusSmallPad);
        const float py0 = static_cast<float>(kTerminusSmallAtlasY + row * kTerminusSmallCellH + kTerminusSmallPad);
        u0 = px0 / kFontTextureSize;
        v0 = py0 / kFontTextureSize;
        u1 = (px0 + static_cast<float>(kTerminusSmallGlyphW)) / kFontTextureSize;
        v1 = (py0 + static_cast<float>(kTerminusSmallGlyphH)) / kFontTextureSize;
        // Match optical cap height (8px cap out of 12px cell -> 8/12 * 1.20 = 0.80 * h)
        gh = h * (12.0f / 10.0f);
    } else {
        const int col = idx % kTerminusCols;
        const int row = idx / kTerminusCols;
        const float px0 = static_cast<float>(col * kTerminusCellW + kTerminusPad);
        const float py0 = static_cast<float>(row * kTerminusCellH + kTerminusPad);
        u0 = px0 / kFontTextureSize;
        v0 = py0 / kFontTextureSize;
        u1 = (px0 + static_cast<float>(kTerminusGlyphW)) / kFontTextureSize;
        v1 = (py0 + static_cast<float>(kTerminusGlyphH)) / kFontTextureSize;
        // Match optical cap height of the previous vector cell (h * 11/16) using Terminus 8x18 metrics
        gh = h * (18.0f / 14.0f);
    }

    const float gw = w;
    const float oy = y - (gh - h) * 0.5f;

    // Snap glyph origin to physical render-target pixels (crucial in scaled scene modes)
    const float snapX = (physScaleX > 0.001f) ? (std::round(x * physScaleX) / physScaleX) : std::round(x);
    const float snapY = (physScaleY > 0.001f) ? (std::round(oy * physScaleY) / physScaleY) : std::round(oy);

    r.drawFontQuad(snapX, snapY, gw, gh, u0, v0, u1, v1, red, green, blue, alpha);
    return true;
}

void drawVectorText(BatchRenderer2D& r, float x, float y, float size,
                    std::string_view text,
                    float red, float green, float blue, float alpha) {
    if (text.empty() || alpha <= 0.0f) return;
    ensureTerminusAtlasUploaded(r);

    float curX = x;
    float curY = y;
    const float cellW = size * 0.588f;
    const float cellH = size;

    for (char c : text) {
        if (c == '\n') {
            curY += cellH * 1.25f;
            curX = x;
            continue;
        }
        if (c == '\r') {
            curX = x;
            continue;
        }
        if (c == '\t') {
            float col = (curX - x) / cellW;
            int nextCol = ((static_cast<int>(col) / 4) + 1) * 4;
            curX = x + static_cast<float>(nextCol) * cellW;
            continue;
        }
        renderVectorFontGlyph(r, static_cast<uint32_t>(static_cast<unsigned char>(c)),
                              curX, curY, cellW, cellH, red, green, blue, alpha);
        curX += cellW;
    }
}

float getVectorTextWidth(float size, std::string_view text) noexcept {
    float cellW = size * 0.588f;
    float maxW = 0.0f;
    float curW = 0.0f;
    for (char c : text) {
        if (c == '\n') {
            if (curW > maxW) maxW = curW;
            curW = 0.0f;
            continue;
        }
        curW += cellW;
    }
    return std::max(maxW, curW);
}

} // namespace eatsbits::ui::glyph

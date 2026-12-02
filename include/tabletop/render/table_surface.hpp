#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace eatsbits::ui {
class BatchRenderer2D;
}

namespace tabletop::render {

class TableSurface {
public:
    TableSurface() = default;

    /// Synthesizes the procedural table texture from an Eatscript .eats file (or embedded fallback).
    bool loadFromScript(const std::string& scriptPath, uint32_t texSize = 512, uint32_t seed = 42);

    /// Draws the tiled procedural table surface + subtle radial vignette onto the 2D batch renderer.
    void draw(eatsbits::ui::BatchRenderer2D& renderer, float viewW, float viewH) const;

    [[nodiscard]] bool isReady() const noexcept { return width_ > 0 && height_ > 0 && !rgbaPixels_.empty(); }
    [[nodiscard]] const std::string& lastError() const noexcept { return lastError_; }

private:
    uint32_t width_{0};
    uint32_t height_{0};
    std::vector<uint8_t> rgbaPixels_;
    std::string lastError_;
};

} // namespace tabletop::render

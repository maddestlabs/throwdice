#ifndef SOLENGINE_PROCEDURAL_BACKGROUND_HPP
#define SOLENGINE_PROCEDURAL_BACKGROUND_HPP

#include "eatsbits/ui/batch_renderer_2d.hpp"
#include "eatsbits/ui/geometry.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace solengine {

struct ThemeOptionChoice {
    std::string id;
    std::string name;
    float u[4]{0.0f, 0.0f, 0.0f, 0.0f};
};

struct TableThemeDef {
    std::string id;
    std::string name;
    float lacquer{0.0f};
    float reliefBump{2.4f};
    std::string optionLabel;
    std::vector<ThemeOptionChoice> options;
};

/**
 * Self-contained native C++ procedural table surface generator.
 * Bakes curated tabletop materials (velvet, leather, timber, painted wood,
 * pebbled cowhide, workbench) directly into RGBA textures with zero script
 * interpreter or image-decoder dependencies.
 */
class ProceduralBackgroundSystem {
public:
    static ProceduralBackgroundSystem& instance();

    ProceduralBackgroundSystem();
    ~ProceduralBackgroundSystem();

    ProceduralBackgroundSystem(const ProceduralBackgroundSystem&) = delete;
    ProceduralBackgroundSystem& operator=(const ProceduralBackgroundSystem&) = delete;

    void renderBackground(
        eatsbits::ui::BatchRenderer2D& r,
        float x, float y, float w, float h,
        const std::string& themeSlug,
        const eatsbits::ui::LightSource2D& light,
        uint32_t seed = 2026u
    );

    [[nodiscard]] float activeLacquer() const noexcept;
    [[nodiscard]] float activeReliefBump() const noexcept;
    void setActiveLacquer(float lacquer, float reliefBump = 2.4f) noexcept;

    void invalidateCache() noexcept;

    [[nodiscard]] const std::vector<TableThemeDef>& availableThemes() const noexcept;
    [[nodiscard]] size_t findThemeIndex(const std::string& idOrName) const noexcept;
    [[nodiscard]] const TableThemeDef* getThemeDef(size_t index) const noexcept;

    // Initializes built-in native themes (directory argument retained for API compatibility).
    void scanThemesFolder(const std::string& themesDir = "themes");

    void setThemeOption(const std::string& optionId) noexcept;
    [[nodiscard]] const std::string& themeOption() const noexcept;
    [[nodiscard]] const ThemeOptionChoice* getActiveOption(const TableThemeDef& def) const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace solengine

#endif // SOLENGINE_PROCEDURAL_BACKGROUND_HPP

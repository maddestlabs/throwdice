#include "tabletop/config/table_config.hpp"
#include "tabletop/input/multi_touch.hpp"
#include "tabletop/physics/dice_physics.hpp"
#include "tabletop/render/dice_renderer.hpp"

#include "eatsbits/ui/batch_renderer_2d.hpp"
#include "eatsbits/ui/glyph/vector_font.hpp"
#include "solengine/audio_foley.hpp"
#include "solengine/procedural_background.hpp"

#include <GLFW/glfw3.h>
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <shellapi.h>
#endif

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#include <emscripten/html5.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

static constexpr tabletop::physics::DieStyle kDieStyles[] = {
    // 0: Classic Ivory with Crimson Ace pip
    {0.96f, 0.93f, 0.85f,  0.12f, 0.11f, 0.13f,  0.76f, 0.14f, 0.14f},
    // 1: Deep Crimson Resin with Warm Ivory pips
    {0.62f, 0.11f, 0.14f,  0.96f, 0.91f, 0.78f,  0.98f, 0.82f, 0.36f},
    // 2: Obsidian Black with Brushed Gold pips
    {0.15f, 0.16f, 0.19f,  0.90f, 0.76f, 0.36f,  0.96f, 0.84f, 0.44f},
    // 3: Royal Cobalt with Silver-White pips
    {0.13f, 0.28f, 0.56f,  0.92f, 0.94f, 0.97f,  0.98f, 0.84f, 0.42f},
    // 4: Warm Walnut Wood with Cream pips
    {0.46f, 0.28f, 0.15f,  0.95f, 0.89f, 0.74f,  0.96f, 0.78f, 0.38f},
};

struct HudButton {
    float x{0.0f};
    float y{0.0f};
    float w{0.0f};
    float h{0.0f};
    std::string label;
    bool active{false};
    bool disabled{false};
    float fontSize{12.5f};
    int actionId{0};

    [[nodiscard]] bool hitTest(float px, float py) const noexcept {
        return !disabled && px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

enum HudAction : int {
    kActionToggleMotion  = 1,
    kActionRollAll       = 2,
    kActionAddDie        = 3,
    kActionRemoveDie     = 4,
    kActionNextTable     = 5,
    kActionToggleOverlay = 6,
    kActionTogglePicker  = 7,
    kActionOpenGithub    = 8,
    kActionPickDieBase   = 100, // + static_cast<int>(DieType)
};

static constexpr const char* kGithubRepoUrl = "https://github.com/maddestlabs/throwdice";

static void openExternalUrl(const char* url) {
    if (!url || !*url) return;
#if defined(__EMSCRIPTEN__)
    const std::string urlStr(url);
    EM_ASM({
        var target = '';
        for (var i = 0; i < $1; ++i) target += String.fromCharCode(HEAPU8[$0 + i]);
        var opened = window.open(target, '_blank', 'noopener,noreferrer');
        if (!opened) {
            window.location.href = target;
        }
    }, urlStr.data(), static_cast<int>(urlStr.size()));
#elif defined(_WIN32)
    ShellExecuteA(nullptr, "open", url, nullptr, nullptr, SW_SHOWNORMAL);
#elif defined(__APPLE__)
    const std::string cmd = std::string("open \"") + url + "\" &";
    [[maybe_unused]] int rc = std::system(cmd.c_str());
#else
    const std::string cmd = std::string("xdg-open \"") + url + "\" >/dev/null 2>&1 &";
    [[maybe_unused]] int rc = std::system(cmd.c_str());
#endif
}

// Lightweight batched vector GitHub Invertocat mark (zero textures, ~8 primitives)
static void drawGithubMark(eatsbits::ui::BatchRenderer2D& renderer,
                           float cx, float cy, float r) {
    // Outer light circle
    renderer.drawCircle(cx, cy, r, 0.90f, 0.94f, 0.91f, 0.92f, 28);

    // Dark silhouette cutout matching the glass pill base
    constexpr float kDr = 0.045f, kDg = 0.085f, kDb = 0.065f, kDa = 0.98f;

    // Cat head (horizontal pill)
    const float headW = r * 1.12f;
    const float headH = r * 0.84f;
    renderer.drawRoundedRect(cx - headW * 0.5f, cy - r * 0.48f, headW, headH,
                             headH * 0.48f, kDr, kDg, kDb, kDa, 6);

    // Left & right ears
    renderer.drawTriangle(cx - r * 0.48f, cy - r * 0.24f,
                          cx - r * 0.42f, cy - r * 0.70f,
                          cx - r * 0.10f, cy - r * 0.42f,
                          kDr, kDg, kDb, kDa);
    renderer.drawTriangle(cx + r * 0.48f, cy - r * 0.24f,
                          cx + r * 0.42f, cy - r * 0.70f,
                          cx + r * 0.10f, cy - r * 0.42f,
                          kDr, kDg, kDb, kDa);

    // Torso extending cleanly through bottom rim
    const float bodyW = r * 0.56f;
    const float bodyH = r * 0.76f;
    renderer.drawRoundedRect(cx - bodyW * 0.5f, cy + r * 0.26f, bodyW, bodyH,
                             bodyW * 0.42f, kDr, kDg, kDb, kDa, 5);

    // Curved tail on the left
    const float tailW = std::max(1.4f, r * 0.16f);
    renderer.drawLine(cx - r * 0.24f, cy + r * 0.68f,
                      cx - r * 0.48f, cy + r * 0.66f, kDr, kDg, kDb, kDa, tailW);
    renderer.drawLine(cx - r * 0.48f, cy + r * 0.66f,
                      cx - r * 0.58f, cy + r * 0.50f, kDr, kDg, kDb, kDa, tailW);
    renderer.drawLine(cx - r * 0.58f, cy + r * 0.50f,
                      cx - r * 0.72f, cy + r * 0.46f, kDr, kDg, kDb, kDa, tailW * 0.85f);
}

static std::string dieTypeUpperLabel(tabletop::physics::DieType type) {
    switch (type) {
        case tabletop::physics::DieType::D4:  return "D4";
        case tabletop::physics::DieType::D6:  return "D6";
        case tabletop::physics::DieType::D8:  return "D8";
        case tabletop::physics::DieType::D10: return "D10";
        case tabletop::physics::DieType::D12: return "D12";
        case tabletop::physics::DieType::D20: return "D20";
        default:                              return "D6";
    }
}

static bool segmentHitsCircle(float ax, float ay, float bx, float by,
                              float cx, float cy, float r) noexcept {
    const float dx = bx - ax;
    const float dy = by - ay;
    const float lenSq = dx * dx + dy * dy;
    float t = 0.0f;
    if (lenSq > 1e-5f) {
        t = std::clamp(((cx - ax) * dx + (cy - ay) * dy) / lenSq, 0.0f, 1.0f);
    }
    const float px = ax + t * dx;
    const float py = ay + t * dy;
    const float ex = cx - px;
    const float ey = cy - py;
    return (ex * ex + ey * ey) <= (r * r);
}

struct TableGesture {
    bool active{false};
    uint32_t pointerId{0};
    float startX{0.0f}, startY{0.0f};
    float curX{0.0f}, curY{0.0f};
    double startTime{0.0};
    float pathLength{0.0f};
    float peakSpeed{0.0f};
    bool isSlash{false};
    std::vector<eatsbits::ui::Point2D> trail;
    std::vector<int> slashedDieIds;
};

struct SlashTrailFade {
    std::vector<eatsbits::ui::Point2D> pts;
    float alpha{0.0f};
};

static void drawMiniPolyIcon(eatsbits::ui::BatchRenderer2D& renderer,
                             float x, float y, float size,
                             tabletop::physics::DieType type,
                             const tabletop::physics::DieStyle& style,
                             int value, float alpha) {
    const float cx = x + size * 0.5f;
    const float cy = y + size * 0.5f;
    const float r = size * 0.48f;

    std::vector<eatsbits::ui::Point2D> pts;
    constexpr float kPi = 3.14159265358979323846f;
    switch (type) {
        case tabletop::physics::DieType::D4:
            pts = {
                {cx, cy - r * 1.02f},
                {cx + r * 0.96f, cy + r * 0.80f},
                {cx - r * 0.96f, cy + r * 0.80f}
            };
            break;
        case tabletop::physics::DieType::D8:
            pts = {
                {cx, cy - r},
                {cx + r * 0.92f, cy},
                {cx, cy + r},
                {cx - r * 0.92f, cy}
            };
            break;
        case tabletop::physics::DieType::D10:
            pts = {
                {cx, cy - r},
                {cx + r * 0.92f, cy + r * 0.14f},
                {cx, cy + r},
                {cx - r * 0.92f, cy + r * 0.14f}
            };
            break;
        case tabletop::physics::DieType::D12:
            for (int i = 0; i < 5; ++i) {
                const float a = -kPi * 0.5f + static_cast<float>(i) * (2.0f * kPi / 5.0f);
                pts.push_back({cx + r * std::cos(a), cy + r * std::sin(a)});
            }
            break;
        case tabletop::physics::DieType::D20:
        default:
            for (int i = 0; i < 6; ++i) {
                const float a = -kPi * 0.5f + static_cast<float>(i) * (2.0f * kPi / 6.0f);
                pts.push_back({cx + r * std::cos(a), cy + r * std::sin(a)});
            }
            break;
    }

    for (size_t i = 1; i + 1 < pts.size(); ++i) {
        renderer.drawTriangle(pts[0].x, pts[0].y, pts[i].x, pts[i].y, pts[i + 1].x, pts[i + 1].y,
                              style.bodyR, style.bodyG, style.bodyB, 0.95f * alpha);
    }
    for (size_t i = 0; i < pts.size(); ++i) {
        const auto& a = pts[i];
        const auto& b = pts[(i + 1) % pts.size()];
        renderer.drawLine(a.x, a.y, b.x, b.y, 0.95f, 0.97f, 0.95f, 0.30f * alpha, 1.0f);
    }

    const std::string valStr = std::to_string(value);
    const float fontSize = (value >= 10) ? (size * 0.44f) : (size * 0.52f);
    const float tw = eatsbits::ui::glyph::getVectorTextWidth(fontSize, valStr);
    const bool isMax = (value == tabletop::physics::dieTypeSides(type));
    const float tr = isMax ? style.onePipR : style.pipR;
    const float tg = isMax ? style.onePipG : style.pipG;
    const float tb = isMax ? style.onePipB : style.pipB;
    const float yOff = (type == tabletop::physics::DieType::D4) ? (size * 0.08f) : 0.0f;
    eatsbits::ui::glyph::drawVectorText(renderer, cx - tw * 0.5f, cy - fontSize * 0.52f + yOff,
                                        fontSize, valStr, tr, tg, tb, 0.96f * alpha);
}

static void drawMiniDieIcon(eatsbits::ui::BatchRenderer2D& renderer,
                            float x, float y, float size,
                            const tabletop::physics::DieStyle& style,
                            int value, float alpha) {
    const float radius = std::max(3.0f, size * 0.2f);
    renderer.drawRoundedRect(x, y, size, size, radius,
                             style.bodyR, style.bodyG, style.bodyB, 0.95f * alpha);
    renderer.drawRoundedRectOutline(x, y, size, size, radius,
                                    0.95f, 0.97f, 0.95f, 0.28f * alpha, 1.0f);

    const float lo = x + size * 0.27f;
    const float mid = x + size * 0.50f;
    const float hi = x + size * 0.73f;
    const float top = y + size * 0.27f;
    const float ctr = y + size * 0.50f;
    const float bot = y + size * 0.73f;

    const float pipR = (value == 1) ? style.onePipR : style.pipR;
    const float pipG = (value == 1) ? style.onePipG : style.pipG;
    const float pipB = (value == 1) ? style.onePipB : style.pipB;
    const float r = (value == 1) ? (size * 0.135f) : (size * 0.095f);

    auto pip = [&](float px, float py) {
        renderer.drawCircle(px, py, r, pipR, pipG, pipB, 0.96f * alpha, 12);
    };

    switch (value) {
        case 1:
            pip(mid, ctr);
            break;
        case 2:
            pip(lo, top);
            pip(hi, bot);
            break;
        case 3:
            pip(lo, top);
            pip(mid, ctr);
            pip(hi, bot);
            break;
        case 4:
            pip(lo, top);
            pip(hi, top);
            pip(lo, bot);
            pip(hi, bot);
            break;
        case 5:
            pip(lo, top);
            pip(hi, top);
            pip(mid, ctr);
            pip(lo, bot);
            pip(hi, bot);
            break;
        case 6:
        default:
            pip(lo, top);
            pip(hi, top);
            pip(lo, ctr);
            pip(hi, ctr);
            pip(lo, bot);
            pip(hi, bot);
            break;
    }
}

static solengine::SurfaceAcousticMaterial classifySurfaceMaterial(const std::string& themeId, const std::string& themeName) {
    std::string s = themeId + " " + themeName;
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (s.find("marble") != std::string::npos || s.find("stone") != std::string::npos ||
        s.find("slate") != std::string::npos || s.find("onyx") != std::string::npos) {
        return solengine::SurfaceAcousticMaterial::Stone;
    }
    if (s.find("wood") != std::string::npos || s.find("timber") != std::string::npos ||
        s.find("workbench") != std::string::npos || s.find("oak") != std::string::npos ||
        s.find("walnut") != std::string::npos) {
        return solengine::SurfaceAcousticMaterial::Wood;
    }
    if (s.find("leather") != std::string::npos || s.find("cowhide") != std::string::npos) {
        return solengine::SurfaceAcousticMaterial::Leather;
    }
    if (s.find("chrome") != std::string::npos || s.find("metal") != std::string::npos) {
        return solengine::SurfaceAcousticMaterial::Metal;
    }
    return solengine::SurfaceAcousticMaterial::Felt;
}

static const char* surfaceMaterialLabel(solengine::SurfaceAcousticMaterial mat) {
    switch (mat) {
        case solengine::SurfaceAcousticMaterial::Wood:    return "Wood";
        case solengine::SurfaceAcousticMaterial::Stone:   return "Marble/Stone";
        case solengine::SurfaceAcousticMaterial::Leather: return "Leather";
        case solengine::SurfaceAcousticMaterial::Metal:   return "Metal";
        case solengine::SurfaceAcousticMaterial::Felt:
        default:                                          return "Felt";
    }
}

#if !defined(__EMSCRIPTEN__)
static GLFWmonitor* findCurrentMonitor(GLFWwindow* window) {
    int wx = 0, wy = 0, ww = 0, wh = 0;
    glfwGetWindowPos(window, &wx, &wy);
    glfwGetWindowSize(window, &ww, &wh);
    const int cx = wx + ww / 2;
    const int cy = wy + wh / 2;

    int count = 0;
    GLFWmonitor** monitors = glfwGetMonitors(&count);
    for (int i = 0; i < count; ++i) {
        int mx = 0, my = 0;
        glfwGetMonitorPos(monitors[i], &mx, &my);
        const GLFWvidmode* mode = glfwGetVideoMode(monitors[i]);
        if (mode && cx >= mx && cx < mx + mode->width && cy >= my && cy < my + mode->height) {
            return monitors[i];
        }
    }
    return glfwGetPrimaryMonitor();
}
#endif

struct AppState {
    GLFWwindow* window{nullptr};
    eatsbits::ui::BatchRenderer2D renderer;
    tabletop::input::MultiTouchManager touch;
    solengine::AudioFoleyEngine foley;
    tabletop::physics::DicePhysicsWorld diceWorld;
    tabletop::render::DiceRenderer diceRenderer;
    eatsbits::ui::LightSource2D tableLight{};

    uint32_t winW{1280};
    uint32_t winH{720};
    int fbW{1280};
    int fbH{720};
    float safeTop{0.0f};
    float safeRight{0.0f};
    float safeBottom{0.0f};
    float safeLeft{0.0f};

    size_t currentThemeIdx{0};
    size_t currentOptionIdx{0};
    std::string activeThemeSlug{"timber_grain"};
    std::string activeThemeLabel{"Timber Grain"};
    solengine::SurfaceAcousticMaterial activeSurfaceMat{solengine::SurfaceAcousticMaterial::Wood};

    double lastTime{0.0};
    double lastImpactSoundTime{-1.0};
    double lastResizeTime{-1.0};
    bool resizeBakePending{false};
    bool prevSpace{false}, prevN{false}, prevC{false}, prevM{false};
    bool prevT{false}, prevO{false}, prevF11{false};
    bool prevL{false}, prevTab{false}, prevBackspace{false}, prevMinus{false};
    std::array<bool, tabletop::physics::kDieTypeCount> prevNumKeys{};
    bool isFullscreen{false};
    bool showDiceOverlay{false};
    float overlayAlpha{0.0f};
    bool showDiePicker{false};
    float pickerAlpha{0.0f};
    tabletop::physics::DieType activeDieType{tabletop::physics::DieType::D6};
    int savedWinX{100}, savedWinY{100}, savedWinW{1280}, savedWinH{720};

    std::vector<HudButton> hudButtons;
    std::vector<HudButton> pickerButtons;
    float pickerPanelX{0.0f}, pickerPanelY{0.0f}, pickerPanelW{0.0f}, pickerPanelH{0.0f};
    HudButton surfaceBadgeBtn{};
    HudButton totalBadgeBtn{};
    HudButton githubBtn{};

    TableGesture tableGesture{};
    SlashTrailFade slashFade{};
    std::vector<int> selectedDieIds;
    bool groupGrabActive{false};
    uint32_t groupGrabPointer{0};

    std::string nativeConfigPath;
    bool suppressConfigSave{false};

    void pruneSelectedDice() {
        const auto& dice = diceWorld.dice();
        selectedDieIds.erase(
            std::remove_if(selectedDieIds.begin(), selectedDieIds.end(), [&](int id) {
                return std::none_of(dice.begin(), dice.end(), [id](const tabletop::physics::DieBody& d) {
                    return d.id == id;
                });
            }),
            selectedDieIds.end());
    }

    [[nodiscard]] bool isDieSelected(int id) const noexcept {
        return std::find(selectedDieIds.begin(), selectedDieIds.end(), id) != selectedDieIds.end();
    }

    [[nodiscard]] float dieHalfExtent() const noexcept {
        const float minDim = static_cast<float>(std::min(winW, winH));
        return std::clamp(minDim * 0.042f, 18.0f, 30.0f);
    }

    [[nodiscard]] float panForX(float x) const noexcept {
        return std::clamp((x / std::max(1.0f, static_cast<float>(winW))) * 2.0f - 1.0f, -1.0f, 1.0f);
    }

    void applyActiveTheme(size_t themeIdx, size_t optionIdx) {
        auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
        const auto& themes = bgSystem.availableThemes();
        if (themes.empty()) return;
        currentThemeIdx = themeIdx % themes.size();
        const auto& def = themes[currentThemeIdx];
        activeThemeSlug = def.id;
        activeThemeLabel = def.name;
        if (!def.options.empty()) {
            currentOptionIdx = optionIdx % def.options.size();
            bgSystem.setThemeOption(def.options[currentOptionIdx].id);
            if (def.id != "timber_grain") {
                activeThemeLabel = def.name + " - " + def.options[currentOptionIdx].name;
            }
        } else {
            currentOptionIdx = 0;
            bgSystem.setThemeOption("");
        }
        bgSystem.invalidateCache();
        renderer.invalidateBgTexture();

        activeSurfaceMat = classifySurfaceMaterial(def.id, def.name);
        foley.setSurfaceMaterial(activeSurfaceMat);
        solengine::PhysicalAcousticParams ac{};
        switch (activeSurfaceMat) {
            case solengine::SurfaceAcousticMaterial::Felt:
                diceWorld.setSurfaceProperties(0.20f, 0.78f);
                ac.feltDampingCutoff = 850.0f;
                ac.airBoostDb = -6.0f;
                ac.edgeSnapCrispness = 0.16f;
                ac.cardRigidityFreq = 1550.0f;
                ac.velvetDensity = 5400.0f;
                break;
            case solengine::SurfaceAcousticMaterial::Leather:
                diceWorld.setSurfaceProperties(0.28f, 0.64f);
                ac.feltDampingCutoff = 2600.0f;
                ac.airBoostDb = -1.0f;
                ac.edgeSnapCrispness = 0.45f;
                ac.cardRigidityFreq = 2400.0f;
                break;
            case solengine::SurfaceAcousticMaterial::Wood:
                diceWorld.setSurfaceProperties(0.42f, 0.48f);
                ac.feltDampingCutoff = 7800.0f;
                ac.airBoostDb = 4.0f;
                ac.edgeSnapCrispness = 0.80f;
                ac.cardRigidityFreq = 3200.0f;
                break;
            case solengine::SurfaceAcousticMaterial::Stone:
            case solengine::SurfaceAcousticMaterial::Metal:
                diceWorld.setSurfaceProperties(0.56f, 0.34f);
                ac.feltDampingCutoff = 13500.0f;
                ac.airBoostDb = 6.5f;
                ac.edgeSnapCrispness = 0.95f;
                ac.cardRigidityFreq = 4100.0f;
                break;
            default:
                diceWorld.setSurfaceProperties(0.26f, 0.68f);
                break;
        }
        foley.setPhysicalParams(ac);
    }

    static std::string normalizeSlug(const std::string& raw) {
        std::string out;
        out.reserve(raw.size());
        for (char ch : raw) {
            if (std::isalnum(static_cast<unsigned char>(ch))) {
                out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
            }
        }
        return out;
    }

    bool findThemeIndexByQuery(const std::string& query, size_t& outIdx) const {
        auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
        const auto& themes = bgSystem.availableThemes();
        if (themes.empty() || query.empty()) return false;
        const std::string normQ = normalizeSlug(query);
        if (normQ.empty()) return false;

        for (size_t i = 0; i < themes.size(); ++i) {
            if (normalizeSlug(themes[i].id) == normQ || normalizeSlug(themes[i].name) == normQ) {
                outIdx = i;
                return true;
            }
        }
        for (size_t i = 0; i < themes.size(); ++i) {
            const std::string normId = normalizeSlug(themes[i].id);
            const std::string normName = normalizeSlug(themes[i].name);
            if (normId.find(normQ) != std::string::npos || normName.find(normQ) != std::string::npos) {
                outIdx = i;
                return true;
            }
        }
        return false;
    }

    bool findOptionIndexByQuery(size_t themeIdx, const std::string& query, size_t& outOptIdx) const {
        auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
        const auto* def = bgSystem.getThemeDef(themeIdx);
        if (!def || def->options.empty() || query.empty()) return false;
        const std::string normQ = normalizeSlug(query);
        if (normQ.empty()) return false;

        for (size_t i = 0; i < def->options.size(); ++i) {
            if (normalizeSlug(def->options[i].id) == normQ || normalizeSlug(def->options[i].name) == normQ) {
                outOptIdx = i;
                return true;
            }
        }
        for (size_t i = 0; i < def->options.size(); ++i) {
            const std::string normId = normalizeSlug(def->options[i].id);
            const std::string normName = normalizeSlug(def->options[i].name);
            if (normId.find(normQ) != std::string::npos || normName.find(normQ) != std::string::npos) {
                outOptIdx = i;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] tabletop::config::TableConfig buildTableConfig() const {
        tabletop::config::TableConfig cfg;
        auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
        const auto* def = bgSystem.getThemeDef(currentThemeIdx);
        cfg.hasTable = true;
        cfg.table = def ? def->id : activeThemeSlug;
        if (def && !def->options.empty()) {
            const size_t optIdx = currentOptionIdx % def->options.size();
            cfg.hasVariant = true;
            cfg.variant = def->options[optIdx].id;
        }
        cfg.hasDice = true;
        cfg.dice.reserve(diceWorld.dice().size());
        for (const auto& d : diceWorld.dice()) {
            cfg.dice.push_back(d.type);
        }
        cfg.hasActiveDie = true;
        cfg.activeDie = activeDieType;
        cfg.hasMotion = true;
        cfg.motionEnabled = diceWorld.motionEnabled();
        return cfg;
    }

    void savePersistentConfig() {
        if (suppressConfigSave) return;
        const auto cfg = buildTableConfig();
#if defined(__EMSCRIPTEN__)
        const std::string ini = tabletop::config::serializeIniConfig(cfg);
        const std::string query = tabletop::config::serializeQueryConfig(cfg);
        EM_ASM({
            if (window.ThrowDiceStorage && typeof window.ThrowDiceStorage.save === 'function') {
                var iniStr = '';
                for (var i = 0; i < $1; ++i) iniStr += String.fromCharCode(HEAPU8[$0 + i]);
                var qStr = '';
                for (var j = 0; j < $3; ++j) qStr += String.fromCharCode(HEAPU8[$2 + j]);
                window.ThrowDiceStorage.save(iniStr, qStr);
            }
        }, ini.data(), static_cast<int>(ini.size()), query.data(), static_cast<int>(query.size()));
#else
        if (!nativeConfigPath.empty()) {
            tabletop::config::saveNativeConfigFile(nativeConfigPath, cfg);
        }
#endif
    }

    void spawnDicePool(const std::vector<tabletop::physics::DieType>& pool) {
        if (pool.empty()) {
            spawnStarterDice();
            return;
        }
        diceWorld.clear();
        selectedDieIds.clear();
        tableGesture.active = false;
        const float cx = static_cast<float>(winW) * 0.5f;
        const float cy = static_cast<float>(winH) * 0.48f;
        const float h = dieHalfExtent();
        const size_t count = std::min(pool.size(), tabletop::config::kMaxConfigDice);
        const size_t cols = (count <= 3) ? count : (count <= 6 ? 3 : 4);
        const size_t rows = (count + cols - 1) / cols;
        const float spacing = h * 2.75f;
        const float startX = cx - static_cast<float>(cols - 1) * spacing * 0.5f;
        const float startY = cy - static_cast<float>(rows - 1) * spacing * 0.5f;

        for (size_t i = 0; i < count; ++i) {
            const size_t r = i / cols;
            const size_t c = i % cols;
            const float jitterX = (r % 2 == 1) ? (h * 0.35f) : (-h * 0.2f);
            const float x = startX + static_cast<float>(c) * spacing + jitterX;
            const float y = startY + static_cast<float>(r) * spacing;
            const float z = 125.0f + static_cast<float>(i) * 18.0f;
            const size_t styleIdx = i % (sizeof(kDieStyles) / sizeof(kDieStyles[0]));
            diceWorld.spawnDie(x, y, z, kDieStyles[styleIdx], h, pool[i]);
        }
    }

    void applyTableConfig(const tabletop::config::TableConfig& cfg, bool saveAfter = false) {
        const bool prevSuppress = suppressConfigSave;
        suppressConfigSave = true;

        size_t themeIdx = currentThemeIdx;
        size_t optIdx = currentOptionIdx;
        bool themeChanged = false;

        if (cfg.hasTable) {
            size_t foundTheme = 0;
            if (findThemeIndexByQuery(cfg.table, foundTheme)) {
                themeIdx = foundTheme;
                optIdx = 0;
                themeChanged = true;
            }
        }
        if (cfg.hasVariant) {
            size_t foundOpt = 0;
            if (findOptionIndexByQuery(themeIdx, cfg.variant, foundOpt)) {
                optIdx = foundOpt;
                themeChanged = true;
            }
        }
        if (themeChanged) {
            applyActiveTheme(themeIdx, optIdx);
        }

        if (cfg.hasDice && !cfg.dice.empty()) {
            spawnDicePool(cfg.dice);
            activeDieType = cfg.hasActiveDie ? cfg.activeDie : cfg.dice.back();
        } else if (cfg.hasActiveDie) {
            activeDieType = cfg.activeDie;
        }

        if (cfg.hasMotion) {
            diceWorld.setMotionEnabled(cfg.motionEnabled);
        }

        suppressConfigSave = prevSuppress;
        if (saveAfter) {
            savePersistentConfig();
        }
    }

    void spawnStarterDice() {
        diceWorld.clear();
        selectedDieIds.clear();
        tableGesture.active = false;
        const float cx = static_cast<float>(winW) * 0.5f;
        const float cy = static_cast<float>(winH) * 0.5f;
        const float h = dieHalfExtent();
        diceWorld.spawnDie(cx - h * 2.4f, cy - h * 0.6f, 130.0f, kDieStyles[0], h, tabletop::physics::DieType::D6);
        diceWorld.spawnDie(cx,            cy + h * 1.4f, 165.0f, kDieStyles[1], h, tabletop::physics::DieType::D6);
        diceWorld.spawnDie(cx + h * 2.4f, cy - h * 0.8f, 195.0f, kDieStyles[2], h, tabletop::physics::DieType::D20);
        savePersistentConfig();
    }

    void addDieOfType(tabletop::physics::DieType type) {
        activeDieType = type;
        if (diceWorld.dice().size() >= 12) return;
        const size_t styleIdx = diceWorld.dice().size() % (sizeof(kDieStyles) / sizeof(kDieStyles[0]));
        diceWorld.spawnDie(static_cast<float>(winW) * 0.5f, static_cast<float>(winH) * 0.45f,
                           180.0f, kDieStyles[styleIdx], dieHalfExtent(), type);
        foley.triggerSound(solengine::FoleySound::Snap, 0.6f, 0.0f, 1.3f);
        savePersistentConfig();
    }

    void addDie() {
        addDieOfType(activeDieType);
    }

    void removeDie() {
        auto& dice = diceWorld.dice();
        if (dice.size() <= 1) return;
        // Prefer removing the most recently added die of the currently active type
        for (size_t i = dice.size(); i-- > 0;) {
            if (dice[i].type == activeDieType) {
                dice.erase(dice.begin() + static_cast<std::ptrdiff_t>(i));
                pruneSelectedDice();
                foley.triggerSound(solengine::FoleySound::Place, 0.45f, 0.0f, 0.9f);
                savePersistentConfig();
                return;
            }
        }
        dice.pop_back();
        pruneSelectedDice();
        foley.triggerSound(solengine::FoleySound::Place, 0.45f, 0.0f, 0.9f);
        savePersistentConfig();
    }

    void toggleMotion() {
        const bool nextState = !diceWorld.motionEnabled();
        diceWorld.setMotionEnabled(nextState);
        foley.triggerSound(solengine::FoleySound::Snap, 0.5f, 0.0f, nextState ? 1.25f : 0.85f);
        savePersistentConfig();
#if defined(__EMSCRIPTEN__)
        EM_ASM({
            if (window.ThrowDiceMotion && typeof window.ThrowDiceMotion.onCppMotionToggled === 'function') {
                window.ThrowDiceMotion.onCppMotionToggled($0 !== 0);
            }
        }, nextState ? 1 : 0);
#endif
    }

    void resizeViewport(uint32_t newWinW, uint32_t newWinH, int newFbW, int newFbH) {
        if (newWinW == 0 || newWinH == 0 || newFbW <= 0 || newFbH <= 0) return;
        winW = newWinW;
        winH = newWinH;
        fbW = newFbW;
        fbH = newFbH;
        renderer.resize(static_cast<uint32_t>(fbW), static_cast<uint32_t>(fbH));
        renderer.setRenderScale(static_cast<float>(fbW) / static_cast<float>(winW),
                                static_cast<float>(fbH) / static_cast<float>(winH));
        auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
        bgSystem.setDeferSynchronousBake(true);
        lastResizeTime = glfwGetTime();
        resizeBakePending = true;
        diceWorld.setBounds(static_cast<float>(winW), static_cast<float>(winH));
        tableLight.x = static_cast<float>(winW) * 0.5f;
        tableLight.y = static_cast<float>(winH) * 0.22f;
    }

    void setSafeAreaInsets(float top, float right, float bottom, float left) noexcept {
        safeTop = std::max(0.0f, top);
        safeRight = std::max(0.0f, right);
        safeBottom = std::max(0.0f, bottom);
        safeLeft = std::max(0.0f, left);
    }

    void layoutHudButtons() {
        hudButtons.clear();
        const bool compact = (winW < 540);
        const float btnH = 38.0f;
        const float gap = compact ? 6.0f : 8.0f;
        const float padX = compact ? 10.0f : 14.0f;
        const float fontSize = 12.5f;
        const float symbolFontSize = 17.0f;
        const float minTextBtnW = compact ? 50.0f : 62.0f;
        const float stepperBtnW = compact ? 38.0f : 42.0f;
        const float marginLeft = 14.0f + safeLeft;
        const float marginRight = 14.0f + safeRight;
        const float topY = 14.0f + safeTop;
        const float y = static_cast<float>(winH) - btnH - 18.0f - safeBottom;

        const size_t dieCount = diceWorld.dice().size();
        const std::string motionLabel = compact
            ? "MOTION"
            : (diceWorld.motionEnabled() ? "MOTION: ON" : "MOTION: OFF");

        struct Spec {
            std::string label;
            bool active;
            bool disabled;
            bool isStepper;
            int action;
        };
        const std::vector<Spec> specs = {
            { motionLabel, diceWorld.motionEnabled(), false, false, kActionToggleMotion },
            { "ROLL", false, false, false, kActionRollAll },
            { "-", false, dieCount <= 1, true, kActionRemoveDie },
            { dieTypeUpperLabel(activeDieType), showDiePicker, false, false, kActionTogglePicker },
            { "+", false, dieCount >= 12, true, kActionAddDie },
        };

        float totalW = 0.0f;
        std::vector<float> widths;
        widths.reserve(specs.size());
        for (const auto& s : specs) {
            float bw = stepperBtnW;
            if (!s.isStepper) {
                const float tw = eatsbits::ui::glyph::getVectorTextWidth(fontSize, s.label);
                bw = std::max(minTextBtnW, tw + padX * 2.0f);
            }
            widths.push_back(bw);
            totalW += bw;
        }
        totalW += gap * static_cast<float>(specs.size() - 1);

        // Bottom-right GitHub repo icon button aligned with the bottom HUD baseline
        const float ghSize = btnH;
        const float ghX = std::max(10.0f + safeLeft, static_cast<float>(winW) - ghSize - marginRight);
        githubBtn = HudButton{
            ghX, y, ghSize, ghSize,
            "", false, false, fontSize, kActionOpenGithub
        };

        const float maxHudRight = ghX - gap;
        float curX = (static_cast<float>(winW) - totalW) * 0.5f;
        if (curX + totalW > maxHudRight) {
            curX = maxHudRight - totalW;
        }
        curX = std::max(10.0f + safeLeft, curX);
        float pickerAnchorCx = static_cast<float>(winW) * 0.5f;
        for (size_t i = 0; i < specs.size(); ++i) {
            hudButtons.push_back(HudButton{
                curX, y, widths[i], btnH,
                specs[i].label, specs[i].active, specs[i].disabled,
                specs[i].isStepper ? symbolFontSize : fontSize,
                specs[i].action
            });
            if (specs[i].action == kActionTogglePicker) {
                pickerAnchorCx = curX + widths[i] * 0.5f;
            }
            curX += widths[i] + gap;
        }

        // Floating die-type popover strip anchored directly above the active-die pill
        pickerButtons.clear();
        const float pBtnW = compact ? 44.0f : 50.0f;
        const float pBtnH = 34.0f;
        const float pGap = compact ? 5.0f : 6.0f;
        const float pPadX = compact ? 8.0f : 10.0f;
        const float pPadY = 7.0f;
        const size_t nTypes = tabletop::physics::kDieTypeCount;
        pickerPanelW = pPadX * 2.0f + pBtnW * static_cast<float>(nTypes) + pGap * static_cast<float>(nTypes - 1);
        pickerPanelH = pPadY * 2.0f + pBtnH;
        pickerPanelX = std::clamp(pickerAnchorCx - pickerPanelW * 0.5f,
                                  10.0f + safeLeft,
                                  std::max(10.0f + safeLeft, static_cast<float>(winW) - pickerPanelW - 10.0f - safeRight));
        pickerPanelY = y - pickerPanelH - 10.0f;

        float px = pickerPanelX + pPadX;
        const float py = pickerPanelY + pPadY;
        for (size_t i = 0; i < nTypes; ++i) {
            const auto dt = tabletop::physics::kAllDieTypes[i];
            pickerButtons.push_back(HudButton{
                px, py, pBtnW, pBtnH,
                dieTypeUpperLabel(dt),
                dt == activeDieType,
                false,
                12.0f,
                kActionPickDieBase + static_cast<int>(dt)
            });
            px += pBtnW + pGap;
        }

        // Top-right TOTAL badge also acts as a quick toggle for the dice breakdown overlay
        const std::string diceStatus = diceWorld.allSettled()
            ? ("TOTAL: " + std::to_string(diceWorld.totalValue()))
            : "ROLLING...";
        const float badgeTextW = eatsbits::ui::glyph::getVectorTextWidth(fontSize, diceStatus);
        const float badgeW = std::max(128.0f, badgeTextW + 28.0f);
        const float badgeX = static_cast<float>(winW) - badgeW - marginRight;
        totalBadgeBtn = HudButton{
            badgeX, topY, badgeW, 32.0f,
            diceStatus, showDiceOverlay, false, fontSize, kActionToggleOverlay
        };

        // Top-left table theme pill acts as a tap/click target to cycle through tables
        const std::string surfaceText = activeThemeLabel + " (" + surfaceMaterialLabel(activeSurfaceMat) + ")";
        const float maxSurfW = std::max(0.0f, badgeX - marginLeft - 10.0f);
        const float surfW = std::min(maxSurfW,
                                     eatsbits::ui::glyph::getVectorTextWidth(fontSize, surfaceText) + 28.0f);
        const bool showSurfacePill = (surfW > 90.0f);
        surfaceBadgeBtn = HudButton{
            marginLeft, topY, showSurfacePill ? surfW : 0.0f, showSurfacePill ? 32.0f : 0.0f,
            surfaceText, false, !showSurfacePill, fontSize, kActionNextTable
        };
    }

    void drawDiceOverlay() {
        if (overlayAlpha <= 0.005f) return;

        const auto& dice = diceWorld.dice();
        const size_t count = dice.size();
        const bool allSettled = diceWorld.allSettled();
        const float a = overlayAlpha;
        const float slideY = (1.0f - a) * -8.0f;

        const int cols = (count > 6) ? 2 : 1;
        const int rows = std::max(1, static_cast<int>((count + static_cast<size_t>(cols) - 1) / static_cast<size_t>(cols)));
        const float cellW = (cols == 2) ? 114.0f : 194.0f;
        const float colGap = 10.0f;
        const float padX = 14.0f;
        const float padY = 11.0f;
        const float headerH = 22.0f;
        const float rowH = 28.0f;
        const float footerH = 30.0f;

        const float panelW = padX * 2.0f + cellW * static_cast<float>(cols) + (cols > 1 ? colGap : 0.0f);
        const float panelH = padY * 2.0f + headerH + static_cast<float>(rows) * rowH + footerH;
        const float panelX = std::max(14.0f + safeLeft, static_cast<float>(winW) - panelW - 14.0f - safeRight);
        const float panelY = totalBadgeBtn.y + totalBadgeBtn.h + 8.0f + slideY;

        // Semi-transparent glass panel
        renderer.drawRoundedRect(panelX, panelY, panelW, panelH, 12.0f, 0.04f, 0.08f, 0.06f, 0.76f * a);
        renderer.drawRoundedRectOutline(panelX, panelY, panelW, panelH, 12.0f, 0.42f, 0.92f, 0.70f, 0.34f * a, 1.25f);

        // Header (mixed-pool notation like "1d20 + 2d6")
        const float headerY = panelY + padY;
        std::array<int, tabletop::physics::kDieTypeCount> typeCounts{};
        for (const auto& d : dice) {
            const size_t idx = static_cast<size_t>(d.type);
            if (idx < typeCounts.size()) typeCounts[idx]++;
        }
        std::string poolSummary;
        for (size_t i = tabletop::physics::kDieTypeCount; i-- > 0;) {
            if (typeCounts[i] <= 0) continue;
            if (!poolSummary.empty()) poolSummary += "+";
            poolSummary += std::to_string(typeCounts[i]) + tabletop::physics::dieTypeLabel(tabletop::physics::kAllDieTypes[i]);
        }
        if (poolSummary.empty()) poolSummary = "DICE";
        const std::string headerLeft = (poolSummary.size() > 14) ? ("DICE (" + std::to_string(count) + ")") : poolSummary;
        eatsbits::ui::glyph::drawVectorText(renderer, panelX + padX, headerY + 2.0f, 11.0f, headerLeft,
                                            0.76f, 0.86f, 0.80f, 0.88f * a);

        const std::string statusRight = allSettled ? "SETTLED" : "ROLLING";
        const float statusW = eatsbits::ui::glyph::getVectorTextWidth(10.5f, statusRight);
        if (allSettled) {
            eatsbits::ui::glyph::drawVectorText(renderer, panelX + panelW - padX - statusW, headerY + 2.5f, 10.5f,
                                                statusRight, 0.45f, 0.94f, 0.72f, 0.90f * a);
        } else {
            eatsbits::ui::glyph::drawVectorText(renderer, panelX + panelW - padX - statusW, headerY + 2.5f, 10.5f,
                                                statusRight, 0.96f, 0.82f, 0.42f, 0.92f * a);
        }

        const float topDivY = headerY + headerH - 3.0f;
        renderer.drawLine(panelX + padX, topDivY, panelX + panelW - padX, topDivY,
                          0.78f, 0.88f, 0.82f, 0.16f * a, 1.0f);

        // Dice rows
        const float listTopY = headerY + headerH;
        const float iconSize = 20.0f;
        for (size_t i = 0; i < count; ++i) {
            const auto& d = dice[i];
            const int r = static_cast<int>(i) / cols;
            const int c = static_cast<int>(i) % cols;
            const float cx = panelX + padX + static_cast<float>(c) * (cellW + colGap);
            const float cy = listTopY + static_cast<float>(r) * rowH;

            if (d.type == tabletop::physics::DieType::D6) {
                drawMiniDieIcon(renderer, cx, cy + (rowH - iconSize) * 0.5f, iconSize, d.style, d.topValue, a);
            } else {
                drawMiniPolyIcon(renderer, cx, cy + (rowH - iconSize) * 0.5f, iconSize, d.type, d.style, d.topValue, a);
            }

            const std::string typeLabel = tabletop::physics::dieTypeLabel(d.type);
            eatsbits::ui::glyph::drawVectorText(renderer, cx + iconSize + 8.0f, cy + (rowH - 11.5f) * 0.5f,
                                                11.5f, typeLabel, 0.76f, 0.84f, 0.79f, 0.82f * a);

            const std::string valText = std::to_string(d.topValue);
            const float valFontSize = 14.0f;
            const float valW = eatsbits::ui::glyph::getVectorTextWidth(valFontSize, valText);
            const bool dieSettled = d.sleeping && !d.grabbed;
            if (dieSettled) {
                eatsbits::ui::glyph::drawVectorText(renderer, cx + cellW - valW - 2.0f, cy + (rowH - valFontSize) * 0.5f,
                                                    valFontSize, valText, 0.93f, 0.98f, 0.95f, 0.98f * a);
            } else {
                eatsbits::ui::glyph::drawVectorText(renderer, cx + cellW - valW - 2.0f, cy + (rowH - valFontSize) * 0.5f,
                                                    valFontSize, valText, 0.96f, 0.82f, 0.42f, 0.92f * a);
            }
        }

        // Footer divider & Total
        const float botDivY = listTopY + static_cast<float>(rows) * rowH + 3.0f;
        renderer.drawLine(panelX + padX, botDivY, panelX + panelW - padX, botDivY,
                          0.78f, 0.88f, 0.82f, 0.22f * a, 1.0f);

        const float footerY = botDivY + 7.0f;
        eatsbits::ui::glyph::drawVectorText(renderer, panelX + padX, footerY + 2.0f, 12.0f, "TOTAL",
                                            0.78f, 0.88f, 0.82f, 0.92f * a);

        const std::string totalStr = std::to_string(diceWorld.totalValue());
        const float totalFontSize = 15.5f;
        const float totalTextW = eatsbits::ui::glyph::getVectorTextWidth(totalFontSize, totalStr);
        if (allSettled) {
            eatsbits::ui::glyph::drawVectorText(renderer, panelX + panelW - padX - totalTextW, footerY,
                                                totalFontSize, totalStr, 0.45f, 0.94f, 0.72f, 0.98f * a);
        } else {
            eatsbits::ui::glyph::drawVectorText(renderer, panelX + panelW - padX - totalTextW, footerY,
                                                totalFontSize, totalStr, 0.96f, 0.82f, 0.42f, 0.95f * a);
        }
    }

    void drawDiePickerPopover() {
        if (pickerAlpha <= 0.005f) return;
        const float a = pickerAlpha;
        const float slideY = (1.0f - a) * 8.0f;

        renderer.drawRoundedRect(pickerPanelX, pickerPanelY + slideY, pickerPanelW, pickerPanelH, 12.0f,
                                 0.04f, 0.08f, 0.06f, 0.84f * a);
        renderer.drawRoundedRectOutline(pickerPanelX, pickerPanelY + slideY, pickerPanelW, pickerPanelH, 12.0f,
                                        0.42f, 0.92f, 0.70f, 0.36f * a, 1.25f);

        for (const auto& btn : pickerButtons) {
            const float by = btn.y + slideY;
            if (btn.active) {
                renderer.drawRoundedRect(btn.x, by, btn.w, btn.h, 8.0f, 0.10f, 0.30f, 0.22f, 0.90f * a);
                renderer.drawRoundedRectOutline(btn.x, by, btn.w, btn.h, 8.0f, 0.42f, 0.92f, 0.70f, 0.62f * a, 1.4f);
            } else {
                renderer.drawRoundedRect(btn.x, by, btn.w, btn.h, 8.0f, 0.06f, 0.11f, 0.09f, 0.76f * a);
                renderer.drawRoundedRectOutline(btn.x, by, btn.w, btn.h, 8.0f, 0.78f, 0.86f, 0.80f, 0.18f * a, 1.0f);
            }
            const float tw = eatsbits::ui::glyph::getVectorTextWidth(btn.fontSize, btn.label);
            const float tx = btn.x + (btn.w - tw) * 0.5f;
            const float ty = by + (btn.h - btn.fontSize) * 0.5f - 1.0f;
            if (btn.active) {
                eatsbits::ui::glyph::drawVectorText(renderer, tx, ty, btn.fontSize, btn.label,
                                                    0.55f, 0.98f, 0.78f, 0.98f * a);
            } else {
                eatsbits::ui::glyph::drawVectorText(renderer, tx, ty, btn.fontSize, btn.label,
                                                    0.92f, 0.95f, 0.93f, 0.94f * a);
            }
        }
    }

    void handleHudAction(int actionId) {
        if (actionId >= kActionPickDieBase &&
            actionId < kActionPickDieBase + static_cast<int>(tabletop::physics::kDieTypeCount)) {
            const auto picked = static_cast<tabletop::physics::DieType>(actionId - kActionPickDieBase);
            addDieOfType(picked);
            return;
        }
        switch (actionId) {
            case kActionToggleMotion:
                toggleMotion();
                break;
            case kActionRollAll:
                showDiePicker = false;
                diceWorld.rollAll();
                foley.triggerSound(solengine::FoleySound::Snap, 0.7f, 0.0f, 1.15f);
                break;
            case kActionAddDie:
                addDie();
                break;
            case kActionRemoveDie:
                removeDie();
                break;
            case kActionNextTable: {
                showDiePicker = false;
                auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
                if (!bgSystem.availableThemes().empty()) {
                    applyActiveTheme(currentThemeIdx + 1, 0);
                    foley.triggerSound(solengine::FoleySound::Slide, 0.65f, 0.0f);
                    savePersistentConfig();
                }
                break;
            }
            case kActionToggleOverlay:
                showDiceOverlay = !showDiceOverlay;
                foley.triggerSound(solengine::FoleySound::Snap, 0.42f, 0.0f, showDiceOverlay ? 1.2f : 0.9f);
                break;
            case kActionTogglePicker:
                showDiePicker = !showDiePicker;
                foley.triggerSound(solengine::FoleySound::Snap, 0.42f, 0.0f, showDiePicker ? 1.22f : 0.92f);
                break;
            case kActionOpenGithub:
                showDiePicker = false;
                foley.triggerSound(solengine::FoleySound::Snap, 0.36f, 0.35f, 1.15f);
                openExternalUrl(kGithubRepoUrl);
                break;
            default:
                break;
        }
    }

    void stepFrame() {
        glfwPollEvents();

#if !defined(__EMSCRIPTEN__)
        int curW = 0, curH = 0, curFbW = 0, curFbH = 0;
        glfwGetWindowSize(window, &curW, &curH);
        glfwGetFramebufferSize(window, &curFbW, &curFbH);
        if (curW > 0 && curH > 0 && curFbW > 0 && curFbH > 0 &&
            (static_cast<uint32_t>(curW) != winW || static_cast<uint32_t>(curH) != winH ||
             curFbW != fbW || curFbH != fbH)) {
            resizeViewport(static_cast<uint32_t>(curW), static_cast<uint32_t>(curH), curFbW, curFbH);
        }
#endif

        const double now = glfwGetTime();
        const float dt = std::clamp(static_cast<float>(now - lastTime), 0.0001f, 0.05f);
        lastTime = now;

        touch.beginFrame(now);
        layoutHudButtons();

#if !defined(__EMSCRIPTEN__)
        // Desktop hotkeys
        if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
            glfwSetWindowShouldClose(window, GLFW_TRUE);
        }

        const bool keySpace = (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS);
        if (keySpace && !prevSpace) handleHudAction(kActionRollAll);
        prevSpace = keySpace;

        const bool keyN = (glfwGetKey(window, GLFW_KEY_N) == GLFW_PRESS);
        if (keyN && !prevN) addDie();
        prevN = keyN;

        const bool keyBackspace = (glfwGetKey(window, GLFW_KEY_BACKSPACE) == GLFW_PRESS);
        if (keyBackspace && !prevBackspace) removeDie();
        prevBackspace = keyBackspace;

        const bool keyMinus = (glfwGetKey(window, GLFW_KEY_MINUS) == GLFW_PRESS);
        if (keyMinus && !prevMinus) removeDie();
        prevMinus = keyMinus;

        static constexpr int kNumKeyCodes[tabletop::physics::kDieTypeCount] = {
            GLFW_KEY_1, GLFW_KEY_2, GLFW_KEY_3, GLFW_KEY_4, GLFW_KEY_5, GLFW_KEY_6
        };
        for (size_t i = 0; i < tabletop::physics::kDieTypeCount; ++i) {
            const bool pressed = (glfwGetKey(window, kNumKeyCodes[i]) == GLFW_PRESS);
            if (pressed && !prevNumKeys[i]) {
                addDieOfType(tabletop::physics::kAllDieTypes[i]);
            }
            prevNumKeys[i] = pressed;
        }

        const bool keyC = (glfwGetKey(window, GLFW_KEY_C) == GLFW_PRESS);
        if (keyC && !prevC) spawnStarterDice();
        prevC = keyC;

        const bool keyM = (glfwGetKey(window, GLFW_KEY_M) == GLFW_PRESS);
        if (keyM && !prevM) toggleMotion();
        prevM = keyM;

        const bool keyT = (glfwGetKey(window, GLFW_KEY_T) == GLFW_PRESS);
        if (keyT && !prevT) handleHudAction(kActionNextTable);
        prevT = keyT;

        const bool keyL = (glfwGetKey(window, GLFW_KEY_L) == GLFW_PRESS);
        if (keyL && !prevL) handleHudAction(kActionToggleOverlay);
        prevL = keyL;

        const bool keyTab = (glfwGetKey(window, GLFW_KEY_TAB) == GLFW_PRESS);
        if (keyTab && !prevTab) handleHudAction(kActionToggleOverlay);
        prevTab = keyTab;

        const bool keyO = (glfwGetKey(window, GLFW_KEY_O) == GLFW_PRESS);
        if (keyO && !prevO) {
            auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
            if (!bgSystem.availableThemes().empty()) {
                applyActiveTheme(currentThemeIdx, currentOptionIdx + 1);
                foley.triggerSound(solengine::FoleySound::Snap, 0.5f, 0.0f);
                savePersistentConfig();
            }
        }
        prevO = keyO;

        const bool keyF11 = (glfwGetKey(window, GLFW_KEY_F11) == GLFW_PRESS);
        if (keyF11 && !prevF11) {
            if (!isFullscreen) {
                glfwGetWindowPos(window, &savedWinX, &savedWinY);
                glfwGetWindowSize(window, &savedWinW, &savedWinH);
                GLFWmonitor* mon = findCurrentMonitor(window);
                if (mon) {
                    const GLFWvidmode* mode = glfwGetVideoMode(mon);
                    if (mode) {
                        glfwSetWindowMonitor(window, mon, 0, 0, mode->width, mode->height, mode->refreshRate);
                        isFullscreen = true;
                    }
                }
            } else {
                glfwSetWindowMonitor(window, nullptr, savedWinX, savedWinY, savedWinW, savedWinH, 0);
                isFullscreen = false;
            }
        }
        prevF11 = keyF11;
#endif

        // Multi-touch / mouse pointer dispatch (HUD buttons first, then dice drag/throw)
        for (const auto& ev : touch.events()) {
            if (ev.type == tabletop::input::PointerEventType::Down) {
                bool handledHud = false;
                if (showDiePicker) {
                    for (const auto& btn : pickerButtons) {
                        if (btn.hitTest(ev.x, ev.y)) {
                            handleHudAction(btn.actionId);
                            handledHud = true;
                            break;
                        }
                    }
                    if (!handledHud &&
                        ev.x >= pickerPanelX && ev.x <= pickerPanelX + pickerPanelW &&
                        ev.y >= pickerPanelY && ev.y <= pickerPanelY + pickerPanelH) {
                        handledHud = true;
                    }
                }
                if (!handledHud && surfaceBadgeBtn.hitTest(ev.x, ev.y)) {
                    handleHudAction(surfaceBadgeBtn.actionId);
                    handledHud = true;
                }
                if (!handledHud && totalBadgeBtn.hitTest(ev.x, ev.y)) {
                    handleHudAction(totalBadgeBtn.actionId);
                    handledHud = true;
                }
                if (!handledHud && githubBtn.hitTest(ev.x, ev.y)) {
                    handleHudAction(githubBtn.actionId);
                    handledHud = true;
                }
                if (!handledHud) {
                    for (const auto& btn : hudButtons) {
                        if (btn.hitTest(ev.x, ev.y)) {
                            handleHudAction(btn.actionId);
                            handledHud = true;
                            break;
                        }
                    }
                }
                if (handledHud) continue;

                // Tapping anywhere on the tabletop dismisses the die-type popover
                if (showDiePicker) {
                    showDiePicker = false;
                }

                const int dieIdx = diceWorld.hitTest(ev.x, ev.y);
                if (dieIdx >= 0) {
                    const int clickedId = diceWorld.dice()[static_cast<size_t>(dieIdx)].id;
                    const bool clickedSelectedGroup = isDieSelected(clickedId) && selectedDieIds.size() > 1;
                    if (ev.button == 1) {
                        if (clickedSelectedGroup) {
                            for (int id : selectedDieIds) {
                                diceWorld.rollDie(id);
                            }
                            selectedDieIds.clear();
                            foley.triggerSound(solengine::FoleySound::Snap, 0.78f, panForX(ev.x), 1.18f);
                        } else {
                            selectedDieIds.clear();
                            diceWorld.rollDie(clickedId);
                            foley.triggerSound(solengine::FoleySound::Snap, 0.7f, panForX(ev.x), 1.25f);
                        }
                    } else if (clickedSelectedGroup) {
                        diceWorld.grabDiceGroup(selectedDieIds, ev.id, ev.x, ev.y);
                        groupGrabActive = true;
                        groupGrabPointer = ev.id;
                        foley.triggerSound(solengine::FoleySound::Snap, 0.68f, panForX(ev.x), 1.26f);
                    } else {
                        selectedDieIds.clear();
                        diceWorld.grabDie(dieIdx, ev.id, ev.x, ev.y);
                        foley.triggerSound(solengine::FoleySound::Snap, 0.55f, panForX(ev.x), 1.35f);
                    }
                } else if (!tableGesture.active && ev.button != 1) {
                    // Bare tabletop drag: could become a fast Slash-to-Remove or a deliberate Marquee Multi-Select
                    tableGesture.active = true;
                    tableGesture.pointerId = ev.id;
                    tableGesture.startX = ev.x;
                    tableGesture.startY = ev.y;
                    tableGesture.curX = ev.x;
                    tableGesture.curY = ev.y;
                    tableGesture.startTime = now;
                    tableGesture.pathLength = 0.0f;
                    tableGesture.peakSpeed = 0.0f;
                    tableGesture.isSlash = false;
                    tableGesture.trail.clear();
                    tableGesture.trail.push_back({ev.x, ev.y});
                    tableGesture.slashedDieIds.clear();
                }
            } else if (ev.type == tabletop::input::PointerEventType::Move) {
                if (tableGesture.active && tableGesture.pointerId == ev.id) {
                    const float prevX = tableGesture.curX;
                    const float prevY = tableGesture.curY;
                    const float segLen = std::hypot(ev.x - prevX, ev.y - prevY);
                    tableGesture.curX = ev.x;
                    tableGesture.curY = ev.y;
                    tableGesture.pathLength += segLen;
                    const float instSpeed = std::max(std::hypot(ev.vx, ev.vy), segLen / std::max(0.004f, dt));
                    tableGesture.peakSpeed = std::max(tableGesture.peakSpeed, instSpeed);

                    if (segLen > 3.0f) {
                        if (tableGesture.trail.size() >= 48) {
                            tableGesture.trail.erase(tableGesture.trail.begin());
                        }
                        tableGesture.trail.push_back({ev.x, ev.y});
                    }

                    // Track dice crossed by this drag segment (for slash-to-remove)
                    for (const auto& d : diceWorld.dice()) {
                        const float hitR = std::max(d.halfExtent * 1.40f, 24.0f);
                        if (segmentHitsCircle(prevX, prevY, ev.x, ev.y, d.pos.x, d.pos.y, hitR)) {
                            if (std::find(tableGesture.slashedDieIds.begin(),
                                          tableGesture.slashedDieIds.end(), d.id) == tableGesture.slashedDieIds.end()) {
                                tableGesture.slashedDieIds.push_back(d.id);
                            }
                        }
                    }

                    const float chord = std::hypot(ev.x - tableGesture.startX, ev.y - tableGesture.startY);
                    const double elapsed = now - tableGesture.startTime;
                    const float straightness = (tableGesture.pathLength > 1.0f) ? (chord / tableGesture.pathLength) : 1.0f;
                    tableGesture.isSlash = (tableGesture.peakSpeed > 820.0f && elapsed < 0.34 &&
                                            straightness > 0.78f && chord > 36.0f);
                } else {
                    diceWorld.moveGrabbedDie(ev.id, ev.x, ev.y);
                }
            } else if (ev.type == tabletop::input::PointerEventType::Up ||
                       ev.type == tabletop::input::PointerEventType::Cancel) {
                if (tableGesture.active && tableGesture.pointerId == ev.id) {
                    const float chord = std::hypot(tableGesture.curX - tableGesture.startX,
                                                   tableGesture.curY - tableGesture.startY);
                    const double elapsed = now - tableGesture.startTime;
                    const float straightness = (tableGesture.pathLength > 1.0f) ? (chord / tableGesture.pathLength) : 1.0f;
                    const bool commitSlash = (ev.type == tabletop::input::PointerEventType::Up) &&
                                             !tableGesture.slashedDieIds.empty() &&
                                             (tableGesture.isSlash ||
                                              (tableGesture.peakSpeed > 820.0f && elapsed < 0.36 &&
                                               straightness > 0.76f && chord > 42.0f));

                    if (commitSlash) {
                        const size_t removed = diceWorld.removeDiceByIds(tableGesture.slashedDieIds, 1);
                        pruneSelectedDice();
                        slashFade.pts = tableGesture.trail;
                        slashFade.alpha = 1.0f;
                        if (removed > 0) {
                            foley.triggerSound(solengine::FoleySound::Slide, 0.55f, panForX(tableGesture.curX), 1.35f);
                            foley.triggerSound(solengine::FoleySound::Snap, 0.50f, panForX(tableGesture.curX), 1.45f);
                            savePersistentConfig();
                        }
                    } else if (chord < 14.0f) {
                        // Simple bare-tabletop tap clears multi-selection
                        selectedDieIds.clear();
                    } else if (ev.type == tabletop::input::PointerEventType::Up) {
                        // Deliberate marquee drag selects all enclosed dice
                        const float minX = std::min(tableGesture.startX, tableGesture.curX);
                        const float maxX = std::max(tableGesture.startX, tableGesture.curX);
                        const float minY = std::min(tableGesture.startY, tableGesture.curY);
                        const float maxY = std::max(tableGesture.startY, tableGesture.curY);
                        selectedDieIds.clear();
                        for (const auto& d : diceWorld.dice()) {
                            const float pad = d.halfExtent * 0.55f;
                            if (d.pos.x + pad >= minX && d.pos.x - pad <= maxX &&
                                d.pos.y + pad >= minY && d.pos.y - pad <= maxY) {
                                selectedDieIds.push_back(d.id);
                            }
                        }
                        if (!selectedDieIds.empty()) {
                            foley.triggerSound(solengine::FoleySound::Snap, 0.42f,
                                               panForX((minX + maxX) * 0.5f), 1.18f);
                        }
                    }
                    tableGesture.active = false;
                } else {
                    diceWorld.releaseGrabbedDie(ev.id, ev.vx, ev.vy);
                    if (groupGrabActive && groupGrabPointer == ev.id) {
                        groupGrabActive = false;
                        selectedDieIds.clear();
                    }
                }
            }
        }

        // Step 3D rigid-body dice simulation (includes continuous accelerometer when enabled)
        diceWorld.step(dt);

        // Smoothly animate dice breakdown overlay & die-picker popover opacity
        const float alphaStep = dt * 9.0f;
        const float targetOverlayAlpha = showDiceOverlay ? 1.0f : 0.0f;
        if (overlayAlpha < targetOverlayAlpha) {
            overlayAlpha = std::min(targetOverlayAlpha, overlayAlpha + alphaStep);
        } else if (overlayAlpha > targetOverlayAlpha) {
            overlayAlpha = std::max(targetOverlayAlpha, overlayAlpha - alphaStep);
        }

        const float targetPickerAlpha = showDiePicker ? 1.0f : 0.0f;
        if (pickerAlpha < targetPickerAlpha) {
            pickerAlpha = std::min(targetPickerAlpha, pickerAlpha + alphaStep * 1.25f);
        } else if (pickerAlpha > targetPickerAlpha) {
            pickerAlpha = std::max(targetPickerAlpha, pickerAlpha - alphaStep * 1.25f);
        }

        if (slashFade.alpha > 0.0f) {
            slashFade.alpha = std::max(0.0f, slashFade.alpha - dt * 4.5f);
        }

        // Render Frame
        auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
        if (resizeBakePending && (now - lastResizeTime) >= 0.12) {
            resizeBakePending = false;
            bgSystem.setDeferSynchronousBake(false);
        }
        renderer.beginFrame(static_cast<float>(winW), static_cast<float>(winH));
        renderer.setGlobalLight(tableLight);
        renderer.setShaderTime(static_cast<float>(now));

        // 1. Procedural PBR Tabletop Surface
        renderer.setTableSurfaceMaterial(bgSystem.activeRoughness(), bgSystem.activeRelief());
        bgSystem.renderBackground(renderer, 0.0f, 0.0f,
                                  static_cast<float>(winW), static_cast<float>(winH),
                                  activeThemeSlug, tableLight, 2026u);

        // 2. 3D beveled dice + planar cast shadows
        diceRenderer.drawDice(renderer, diceWorld.dice(), static_cast<float>(winW), static_cast<float>(winH), tableLight);

        // 2b. Multi-select rings, marquee box, and slash-to-remove trail
        {
            const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now) * 5.0f);
            // Draw emerald rings around currently selected dice (or previewed by active marquee)
            const bool previewMarquee = tableGesture.active && !tableGesture.isSlash &&
                                        std::hypot(tableGesture.curX - tableGesture.startX,
                                                   tableGesture.curY - tableGesture.startY) >= 14.0f;
            const float mMinX = std::min(tableGesture.startX, tableGesture.curX);
            const float mMaxX = std::max(tableGesture.startX, tableGesture.curX);
            const float mMinY = std::min(tableGesture.startY, tableGesture.curY);
            const float mMaxY = std::max(tableGesture.startY, tableGesture.curY);

            for (const auto& d : diceWorld.dice()) {
                const float ringR = d.halfExtent * 1.52f;
                const bool slashedTarget = tableGesture.active && tableGesture.isSlash &&
                                           (std::find(tableGesture.slashedDieIds.begin(),
                                                      tableGesture.slashedDieIds.end(), d.id) != tableGesture.slashedDieIds.end());
                if (slashedTarget) {
                    renderer.drawCircleOutline(d.pos.x, d.pos.y, ringR, 0.96f, 0.28f, 0.30f, 0.92f, 2.5f, 28);
                    continue;
                }
                const float pad = d.halfExtent * 0.55f;
                const bool inMarquee = previewMarquee &&
                                       (d.pos.x + pad >= mMinX && d.pos.x - pad <= mMaxX &&
                                        d.pos.y + pad >= mMinY && d.pos.y - pad <= mMaxY);
                if (inMarquee || isDieSelected(d.id)) {
                    const float a = inMarquee ? 0.85f : (0.68f + 0.22f * pulse);
                    renderer.drawCircleOutline(d.pos.x, d.pos.y, ringR, 0.42f, 0.94f, 0.72f, a, 2.2f, 28);
                }
            }

            if (previewMarquee) {
                const float mw = std::max(1.0f, mMaxX - mMinX);
                const float mh = std::max(1.0f, mMaxY - mMinY);
                renderer.drawRoundedRect(mMinX, mMinY, mw, mh, 6.0f, 0.24f, 0.86f, 0.62f, 0.14f);
                renderer.drawRoundedRectOutline(mMinX, mMinY, mw, mh, 6.0f, 0.45f, 0.95f, 0.74f, 0.72f, 1.5f);
            }

            auto drawSlashPolyline = [&](const std::vector<eatsbits::ui::Point2D>& pts, float baseAlpha) {
                if (pts.size() < 2 || baseAlpha <= 0.01f) return;
                for (size_t i = 1; i < pts.size(); ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(pts.size() - 1);
                    const float width = 1.5f + t * 4.5f;
                    const float segA = baseAlpha * (0.25f + 0.75f * t);
                    renderer.drawLine(pts[i - 1].x, pts[i - 1].y, pts[i].x, pts[i].y,
                                      0.98f, 0.26f, 0.30f, segA * 0.85f, width * 1.6f);
                    renderer.drawLine(pts[i - 1].x, pts[i - 1].y, pts[i].x, pts[i].y,
                                      1.0f, 0.82f, 0.78f, segA, width * 0.65f);
                }
            };

            if (tableGesture.active && tableGesture.isSlash) {
                drawSlashPolyline(tableGesture.trail, 0.95f);
            }
            if (slashFade.alpha > 0.01f) {
                drawSlashPolyline(slashFade.pts, slashFade.alpha);
            }
        }

        // 3. Multi-touch pointer rings + flick vectors
        for (const auto& [pid, p] : touch.pointers()) {
            const float radius = (p.kind == tabletop::input::PointerKind::Touch) ? 28.0f : 16.0f;
            renderer.drawCircleOutline(p.x, p.y, radius, 0.95f, 0.82f, 0.38f, 0.85f, 2.5f, 28);
            renderer.drawCircle(p.x, p.y, 4.0f, 1.0f, 0.94f, 0.68f, 0.95f, 16);
            if (std::hypot(p.vx, p.vy) > 40.0f) {
                renderer.drawLine(p.x, p.y, p.x + p.vx * 0.08f, p.y + p.vy * 0.08f,
                                  0.45f, 0.92f, 0.72f, 0.85f, 2.0f);
            }
        }

        // 4. Top status bar (clickable surface/table theme pill + dice total readout)
        if (!surfaceBadgeBtn.disabled && surfaceBadgeBtn.w > 0.0f) {
            renderer.drawRoundedRect(surfaceBadgeBtn.x, surfaceBadgeBtn.y, surfaceBadgeBtn.w, surfaceBadgeBtn.h, 8.0f,
                                     0.04f, 0.08f, 0.06f, 0.74f);
            renderer.drawRoundedRectOutline(surfaceBadgeBtn.x, surfaceBadgeBtn.y, surfaceBadgeBtn.w, surfaceBadgeBtn.h, 8.0f,
                                            0.78f, 0.86f, 0.80f, 0.22f, 1.0f);
            const float surfTextY = surfaceBadgeBtn.y + (surfaceBadgeBtn.h - surfaceBadgeBtn.fontSize) * 0.5f - 1.0f;
            eatsbits::ui::glyph::drawVectorText(renderer, surfaceBadgeBtn.x + 14.0f, surfTextY,
                                                surfaceBadgeBtn.fontSize, surfaceBadgeBtn.label,
                                                0.90f, 0.94f, 0.91f, 0.96f);
        }

        if (totalBadgeBtn.active) {
            renderer.drawRoundedRect(totalBadgeBtn.x, totalBadgeBtn.y, totalBadgeBtn.w, totalBadgeBtn.h, 8.0f,
                                     0.10f, 0.30f, 0.22f, 0.86f);
            renderer.drawRoundedRectOutline(totalBadgeBtn.x, totalBadgeBtn.y, totalBadgeBtn.w, totalBadgeBtn.h, 8.0f,
                                            0.42f, 0.92f, 0.70f, 0.55f, 1.5f);
        } else {
            renderer.drawRoundedRect(totalBadgeBtn.x, totalBadgeBtn.y, totalBadgeBtn.w, totalBadgeBtn.h, 8.0f,
                                     0.04f, 0.08f, 0.06f, 0.78f);
            renderer.drawRoundedRectOutline(totalBadgeBtn.x, totalBadgeBtn.y, totalBadgeBtn.w, totalBadgeBtn.h, 8.0f,
                                            0.78f, 0.86f, 0.80f, 0.18f, 1.0f);
        }
        const float badgeTextW = eatsbits::ui::glyph::getVectorTextWidth(totalBadgeBtn.fontSize, totalBadgeBtn.label);
        const float badgeTx = totalBadgeBtn.x + (totalBadgeBtn.w - badgeTextW) * 0.5f;
        const float badgeTy = totalBadgeBtn.y + (totalBadgeBtn.h - totalBadgeBtn.fontSize) * 0.5f - 1.0f;
        if (diceWorld.allSettled()) {
            eatsbits::ui::glyph::drawVectorText(renderer, badgeTx, badgeTy, totalBadgeBtn.fontSize, totalBadgeBtn.label,
                                                0.45f, 0.94f, 0.72f, 0.98f);
        } else {
            eatsbits::ui::glyph::drawVectorText(renderer, badgeTx, badgeTy, totalBadgeBtn.fontSize, totalBadgeBtn.label,
                                                0.96f, 0.82f, 0.42f, 0.98f);
        }

        // 4b. Semi-transparent floating dice breakdown overlay (click-through)
        drawDiceOverlay();

        // 4c. Floating glass die-type picker popover (D4, D6, D8, D10, D12, D20)
        drawDiePickerPopover();

        // 5. Bottom touch-friendly HUD buttons (Motion, Roll, -, D6, +)
        for (const auto& btn : hudButtons) {
            if (btn.disabled) {
                renderer.drawRoundedRect(btn.x, btn.y, btn.w, btn.h, 10.0f, 0.04f, 0.07f, 0.06f, 0.48f);
                renderer.drawRoundedRectOutline(btn.x, btn.y, btn.w, btn.h, 10.0f, 0.78f, 0.86f, 0.80f, 0.10f, 1.0f);
            } else if (btn.active) {
                renderer.drawRoundedRect(btn.x, btn.y, btn.w, btn.h, 10.0f, 0.10f, 0.30f, 0.22f, 0.86f);
                renderer.drawRoundedRectOutline(btn.x, btn.y, btn.w, btn.h, 10.0f, 0.42f, 0.92f, 0.70f, 0.55f, 1.5f);
            } else {
                renderer.drawRoundedRect(btn.x, btn.y, btn.w, btn.h, 10.0f, 0.04f, 0.08f, 0.06f, 0.78f);
                renderer.drawRoundedRectOutline(btn.x, btn.y, btn.w, btn.h, 10.0f, 0.78f, 0.86f, 0.80f, 0.22f, 1.0f);
            }
            const float tw = eatsbits::ui::glyph::getVectorTextWidth(btn.fontSize, btn.label);
            const float tx = btn.x + (btn.w - tw) * 0.5f;
            const float ty = btn.y + (btn.h - btn.fontSize) * 0.5f - 1.0f;
            if (btn.disabled) {
                eatsbits::ui::glyph::drawVectorText(renderer, tx, ty, btn.fontSize, btn.label, 0.65f, 0.72f, 0.68f, 0.42f);
            } else if (btn.active) {
                eatsbits::ui::glyph::drawVectorText(renderer, tx, ty, btn.fontSize, btn.label, 0.55f, 0.98f, 0.78f, 0.98f);
            } else {
                eatsbits::ui::glyph::drawVectorText(renderer, tx, ty, btn.fontSize, btn.label, 0.92f, 0.95f, 0.93f, 0.96f);
            }
        }

        // 5b. Bottom-right GitHub repo badge (pure batched vector geometry, desktop + web)
        if (!githubBtn.disabled && githubBtn.w > 0.0f) {
            renderer.drawRoundedRect(githubBtn.x, githubBtn.y, githubBtn.w, githubBtn.h, 10.0f,
                                     0.04f, 0.08f, 0.06f, 0.76f);
            renderer.drawRoundedRectOutline(githubBtn.x, githubBtn.y, githubBtn.w, githubBtn.h, 10.0f,
                                            0.78f, 0.86f, 0.80f, 0.22f, 1.0f);
            drawGithubMark(renderer,
                           githubBtn.x + githubBtn.w * 0.5f,
                           githubBtn.y + githubBtn.h * 0.5f,
                           10.5f);
        }

        renderer.endFrame();
        touch.endFrame();
    }
};

static std::unique_ptr<AppState> g_app;

#if defined(__EMSCRIPTEN__)
static void emscriptenMainLoop() {
    if (g_app) {
        g_app->stepFrame();
    }
}
#endif

} // namespace

#if defined(__EMSCRIPTEN__)
extern "C" {

EMSCRIPTEN_KEEPALIVE
void throwdice_set_accelerometer(float gx, float gy, float gz, float ax, float ay, float az) {
    if (g_app) {
        g_app->diceWorld.setAccelerometer(gx, gy, gz, ax, ay, az);
    }
}

EMSCRIPTEN_KEEPALIVE
void throwdice_set_motion_enabled(int enabled) {
    if (g_app) {
        g_app->diceWorld.setMotionEnabled(enabled != 0);
    }
}

EMSCRIPTEN_KEEPALIVE
int throwdice_get_motion_enabled() {
    return (g_app && g_app->diceWorld.motionEnabled()) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
void throwdice_roll_all() {
    if (g_app) {
        g_app->handleHudAction(kActionRollAll);
    }
}

EMSCRIPTEN_KEEPALIVE
void throwdice_add_die() {
    if (g_app) {
        g_app->addDie();
    }
}

EMSCRIPTEN_KEEPALIVE
void throwdice_remove_die() {
    if (g_app) {
        g_app->removeDie();
    }
}

EMSCRIPTEN_KEEPALIVE
void throwdice_next_table() {
    if (g_app) {
        g_app->handleHudAction(kActionNextTable);
    }
}

EMSCRIPTEN_KEEPALIVE
void throwdice_toggle_overlay() {
    if (g_app) {
        g_app->handleHudAction(kActionToggleOverlay);
    }
}

EMSCRIPTEN_KEEPALIVE
void throwdice_resize(int cssW, int cssH, int fbW, int fbH) {
    if (g_app) {
        g_app->resizeViewport(static_cast<uint32_t>(std::max(1, cssW)),
                              static_cast<uint32_t>(std::max(1, cssH)),
                              std::max(1, fbW), std::max(1, fbH));
    }
}

EMSCRIPTEN_KEEPALIVE
void throwdice_set_safe_area(float top, float right, float bottom, float left) {
    if (g_app) {
        g_app->setSafeAreaInsets(top, right, bottom, left);
    }
}

EMSCRIPTEN_KEEPALIVE
void throwdice_pointer_event(int type, uint32_t id, int kind, float x, float y, int button) {
    if (!g_app) return;
    const auto pk = (kind == 1) ? tabletop::input::PointerKind::Touch
                  : (kind == 2) ? tabletop::input::PointerKind::Pen
                                : tabletop::input::PointerKind::Mouse;
    if (type == 0) {
        // Trigger external link synchronously inside DOM pointerdown gesture so browsers never block window.open()
        if (g_app->githubBtn.hitTest(x, y)) {
            g_app->handleHudAction(kActionOpenGithub);
            return;
        }
        g_app->touch.onPointerDown(id, pk, x, y, button);
    } else if (type == 1) {
        g_app->touch.onPointerMove(id, pk, x, y);
    } else if (type == 2) {
        g_app->touch.onPointerUp(id, pk, x, y, false);
    } else if (type == 3) {
        g_app->touch.onPointerUp(id, pk, x, y, true);
    }
}

EMSCRIPTEN_KEEPALIVE
void throwdice_apply_config_query(const char* queryStr, int persist) {
    if (!g_app || !queryStr) return;
    const auto cfg = tabletop::config::parseQueryConfig(queryStr);
    g_app->applyTableConfig(cfg, persist != 0);
}

EMSCRIPTEN_KEEPALIVE
const char* throwdice_get_config_query() {
    static std::string s_query;
    if (!g_app) {
        s_query.clear();
        return s_query.c_str();
    }
    s_query = tabletop::config::serializeQueryConfig(g_app->buildTableConfig());
    return s_query.c_str();
}

} // extern "C"
#endif

int main(int argc, char** argv) {
    if (!glfwInit()) {
        std::cerr << "[ThrowDice] Failed to initialize GLFW.\n";
        return 1;
    }

#if defined(__EMSCRIPTEN__) && defined(EATS_ENABLE_WEBGL2) && !defined(EATS_ENABLE_WEBGPU)
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_ES_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#else
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
#endif
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);

    g_app = std::make_unique<AppState>();
    g_app->winW = 1280;
    g_app->winH = 720;

#if defined(__EMSCRIPTEN__)
    double cssW = 0.0, cssH = 0.0;
    if (emscripten_get_element_css_size("#canvas", &cssW, &cssH) == EMSCRIPTEN_RESULT_SUCCESS &&
        cssW > 64.0 && cssH > 64.0) {
        g_app->winW = static_cast<uint32_t>(cssW);
        g_app->winH = static_cast<uint32_t>(cssH);
    }
    const double initSafeTop = EM_ASM_DOUBLE({
        if (typeof getComputedStyle === 'undefined' || typeof document === 'undefined') return 0.0;
        return parseFloat(getComputedStyle(document.documentElement).getPropertyValue('--sat')) || 0.0;
    });
    const double initSafeRight = EM_ASM_DOUBLE({
        if (typeof getComputedStyle === 'undefined' || typeof document === 'undefined') return 0.0;
        return parseFloat(getComputedStyle(document.documentElement).getPropertyValue('--sar')) || 0.0;
    });
    const double initSafeBottom = EM_ASM_DOUBLE({
        if (typeof getComputedStyle === 'undefined' || typeof document === 'undefined') return 0.0;
        return parseFloat(getComputedStyle(document.documentElement).getPropertyValue('--sab')) || 0.0;
    });
    const double initSafeLeft = EM_ASM_DOUBLE({
        if (typeof getComputedStyle === 'undefined' || typeof document === 'undefined') return 0.0;
        return parseFloat(getComputedStyle(document.documentElement).getPropertyValue('--sal')) || 0.0;
    });
    g_app->setSafeAreaInsets(
        static_cast<float>(initSafeTop),
        static_cast<float>(initSafeRight),
        static_cast<float>(initSafeBottom),
        static_cast<float>(initSafeLeft)
    );
#endif

    g_app->window = glfwCreateWindow(static_cast<int>(g_app->winW), static_cast<int>(g_app->winH),
                                     "ThrowDice — 3D Dice & Motion Physics", nullptr, nullptr);
    if (!g_app->window) {
        std::cerr << "[ThrowDice] Failed to create GLFW window.\n";
        glfwTerminate();
        return 1;
    }

    glfwGetFramebufferSize(g_app->window, &g_app->fbW, &g_app->fbH);
    if (g_app->fbW <= 0 || g_app->fbH <= 0) {
        g_app->fbW = static_cast<int>(g_app->winW);
        g_app->fbH = static_cast<int>(g_app->winH);
    }

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
    HWND hwnd = glfwGetWin32Window(g_app->window);
    if (hwnd) {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        if (HICON hBig = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED))) {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hBig));
        }
        if (HICON hSmall = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                         GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED))) {
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hSmall));
        }
    }
    void* nativeHandle = static_cast<void*>(hwnd);
#else
    void* nativeHandle = static_cast<void*>(g_app->window);
#endif

#if defined(__EMSCRIPTEN__) && defined(EATS_ENABLE_WEBGL2) && !defined(EATS_ENABLE_WEBGPU)
    constexpr auto kBackend = eatsbits::ui::RenderBackendType::WebGL2;
#else
    constexpr auto kBackend = eatsbits::ui::RenderBackendType::WebGPU;
#endif

    if (!g_app->renderer.initialize(nativeHandle, static_cast<uint32_t>(g_app->fbW), static_cast<uint32_t>(g_app->fbH),
                                    kBackend)) {
        std::cerr << "[ThrowDice] Failed to initialize BatchRenderer2D.\n";
        glfwDestroyWindow(g_app->window);
        glfwTerminate();
        return 1;
    }
    g_app->renderer.setRenderScale(static_cast<float>(g_app->fbW) / static_cast<float>(g_app->winW),
                                   static_cast<float>(g_app->fbH) / static_cast<float>(g_app->winH));

    g_app->touch.attach(g_app->window);

    // Initialize procedural tabletop themes
    auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
    bgSystem.scanThemesFolder("themes");
    const auto& availThemes = bgSystem.availableThemes();
    for (size_t i = 0; i < availThemes.size(); ++i) {
        if (availThemes[i].id == "timber_grain") {
            g_app->currentThemeIdx = i;
            break;
        }
    }

    g_app->foley.init(true);
    g_app->diceWorld.setBounds(static_cast<float>(g_app->winW), static_cast<float>(g_app->winH));
    g_app->applyActiveTheme(g_app->currentThemeIdx, 0);

    g_app->diceWorld.setImpactCallback([](const tabletop::physics::ImpactEvent& ev) {
        if (!g_app) return;
        const double t = glfwGetTime();
        if (t - g_app->lastImpactSoundTime < 0.024) return;
        g_app->lastImpactSoundTime = t;
        const float pan = g_app->panForX(ev.x);
        const float posY = std::clamp(ev.y / std::max(1.0f, static_cast<float>(g_app->winH)), 0.0f, 1.0f);

        // Subtle pitch/weight scaling by polyhedron size (D4 lighter/higher .. D20 heavier/deeper)
        float dieSizePitch = 1.0f;
        for (const auto& d : g_app->diceWorld.dice()) {
            if (d.id == ev.dieId) {
                switch (d.type) {
                    case tabletop::physics::DieType::D4:  dieSizePitch = 1.12f; break;
                    case tabletop::physics::DieType::D8:  dieSizePitch = 1.04f; break;
                    case tabletop::physics::DieType::D6:  dieSizePitch = 1.00f; break;
                    case tabletop::physics::DieType::D10: dieSizePitch = 0.97f; break;
                    case tabletop::physics::DieType::D12: dieSizePitch = 0.93f; break;
                    case tabletop::physics::DieType::D20: dieSizePitch = 0.88f; break;
                }
                break;
            }
        }

        if (ev.dieToDie) {
            const float intensity = std::clamp(ev.speed / 650.0f, 0.16f, 0.90f);
            g_app->foley.triggerSound(solengine::FoleySound::DiceCollide, intensity, pan,
                                      dieSizePitch * (0.96f + intensity * 0.14f), posY);
            return;
        }

        float intensity = 0.4f;
        switch (g_app->activeSurfaceMat) {
            case solengine::SurfaceAcousticMaterial::Felt:
                intensity = std::clamp(ev.speed / 950.0f, 0.14f, 0.72f);
                break;
            case solengine::SurfaceAcousticMaterial::Leather:
                intensity = std::clamp(ev.speed / 850.0f, 0.15f, 0.78f);
                break;
            case solengine::SurfaceAcousticMaterial::Wood:
                intensity = std::clamp(ev.speed / 720.0f, 0.16f, 0.88f);
                break;
            case solengine::SurfaceAcousticMaterial::Stone:
            case solengine::SurfaceAcousticMaterial::Metal:
                intensity = std::clamp(ev.speed / 620.0f, 0.18f, 0.95f);
                break;
            default:
                intensity = std::clamp(ev.speed / 880.0f, 0.14f, 0.75f);
                break;
        }
        g_app->foley.triggerSound(solengine::FoleySound::DiceImpact, intensity, pan,
                                  dieSizePitch * (0.94f + intensity * 0.12f), posY);
    });

    // Load persisted table & dice configuration (and URL/CLI overrides)
    {
        auto cfg = tabletop::config::defaultTableConfig();
#if defined(__EMSCRIPTEN__)
        (void)argc;
        (void)argv;
        char savedBuf[2048];
        const int savedLen = EM_ASM_INT({
            if (!window.ThrowDiceStorage || typeof window.ThrowDiceStorage.loadSaved !== 'function') return 0;
            var s = window.ThrowDiceStorage.loadSaved();
            if (typeof s !== 'string' || s.length === 0) return 0;
            var n = Math.min(s.length, $1 - 1);
            for (var i = 0; i < n; ++i) HEAPU8[$0 + i] = s.charCodeAt(i) & 0xFF;
            HEAPU8[$0 + n] = 0;
            return n;
        }, savedBuf, static_cast<int>(sizeof(savedBuf)));
        if (savedLen > 0) {
            const auto savedCfg = tabletop::config::parseIniConfig(std::string(savedBuf, static_cast<size_t>(savedLen)));
            tabletop::config::mergeTableConfig(cfg, savedCfg);
        }

        char queryBuf[1024];
        const int queryLen = EM_ASM_INT({
            if (!window.ThrowDiceStorage || typeof window.ThrowDiceStorage.loadUrlQuery !== 'function') return 0;
            var s = window.ThrowDiceStorage.loadUrlQuery();
            if (typeof s !== 'string' || s.length === 0) return 0;
            var n = Math.min(s.length, $1 - 1);
            for (var i = 0; i < n; ++i) HEAPU8[$0 + i] = s.charCodeAt(i) & 0xFF;
            HEAPU8[$0 + n] = 0;
            return n;
        }, queryBuf, static_cast<int>(sizeof(queryBuf)));
        if (queryLen > 0) {
            const auto urlCfg = tabletop::config::parseQueryConfig(std::string(queryBuf, static_cast<size_t>(queryLen)));
            tabletop::config::mergeTableConfig(cfg, urlCfg);
        }
        g_app->applyTableConfig(cfg, false);
#else
        std::string cliConfigPath;
        tabletop::config::TableConfig cliOverrides;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i] ? std::string(argv[i]) : std::string();
            auto nextArg = [&]() -> std::string {
                return (i + 1 < argc && argv[i + 1]) ? std::string(argv[++i]) : std::string();
            };
            if (arg == "--config" || arg == "-c") {
                cliConfigPath = nextArg();
            } else if (arg.rfind("--config=", 0) == 0) {
                cliConfigPath = arg.substr(9);
            } else if (arg == "--table" || arg == "-t") {
                cliOverrides.hasTable = true;
                cliOverrides.table = nextArg();
            } else if (arg.rfind("--table=", 0) == 0) {
                cliOverrides.hasTable = true;
                cliOverrides.table = arg.substr(8);
            } else if (arg == "--variant" || arg == "-v") {
                cliOverrides.hasVariant = true;
                cliOverrides.variant = nextArg();
            } else if (arg.rfind("--variant=", 0) == 0) {
                cliOverrides.hasVariant = true;
                cliOverrides.variant = arg.substr(10);
            } else if (arg == "--dice" || arg == "-d") {
                std::vector<tabletop::physics::DieType> parsed;
                if (tabletop::config::parseDiceSpec(nextArg(), parsed)) {
                    cliOverrides.hasDice = true;
                    cliOverrides.dice = std::move(parsed);
                }
            } else if (arg.rfind("--dice=", 0) == 0) {
                std::vector<tabletop::physics::DieType> parsed;
                if (tabletop::config::parseDiceSpec(arg.substr(7), parsed)) {
                    cliOverrides.hasDice = true;
                    cliOverrides.dice = std::move(parsed);
                }
            }
        }

        g_app->nativeConfigPath = tabletop::config::resolveNativeConfigPath(cliConfigPath);
        tabletop::config::TableConfig fileCfg;
        if (tabletop::config::loadNativeConfigFile(g_app->nativeConfigPath, fileCfg)) {
            tabletop::config::mergeTableConfig(cfg, fileCfg);
        }
        tabletop::config::mergeTableConfig(cfg, cliOverrides);
        g_app->applyTableConfig(cfg, false);
#endif
    }

    g_app->tableLight.x = static_cast<float>(g_app->winW) * 0.5f;
    g_app->tableLight.y = static_cast<float>(g_app->winH) * 0.22f;
    g_app->tableLight.z = 560.0f;
    g_app->lastTime = glfwGetTime();

#if defined(__EMSCRIPTEN__)
    emscripten_set_main_loop(emscriptenMainLoop, 0, true);
    return 0;
#else
    while (!glfwWindowShouldClose(g_app->window)) {
        g_app->stepFrame();
    }

    g_app->savePersistentConfig();
    g_app->foley.shutdown();
    g_app->touch.detach();
    g_app->renderer.shutdown();
    glfwDestroyWindow(g_app->window);
    g_app.reset();
    glfwTerminate();
    return 0;
#endif
}

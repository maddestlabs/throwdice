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
};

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

    size_t currentThemeIdx{0};
    size_t currentOptionIdx{0};
    std::string activeThemeSlug{"emerald_lawn"};
    std::string activeThemeLabel{"Felt"};
    solengine::SurfaceAcousticMaterial activeSurfaceMat{solengine::SurfaceAcousticMaterial::Felt};

    double lastTime{0.0};
    double lastImpactSoundTime{-1.0};
    bool prevSpace{false}, prevN{false}, prevC{false}, prevM{false};
    bool prevT{false}, prevO{false}, prevF11{false};
    bool prevL{false}, prevTab{false};
    bool isFullscreen{false};
    bool showDiceOverlay{false};
    float overlayAlpha{0.0f};
    int savedWinX{100}, savedWinY{100}, savedWinW{1280}, savedWinH{720};

    std::vector<HudButton> hudButtons;
    HudButton totalBadgeBtn{};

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
            activeThemeLabel = def.name + " - " + def.options[currentOptionIdx].name;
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

    void spawnStarterDice() {
        diceWorld.clear();
        const float cx = static_cast<float>(winW) * 0.5f;
        const float cy = static_cast<float>(winH) * 0.5f;
        const float h = dieHalfExtent();
        diceWorld.spawnDie(cx - h * 2.4f, cy - h * 0.6f, 130.0f, kDieStyles[0], h);
        diceWorld.spawnDie(cx,            cy + h * 1.4f, 165.0f, kDieStyles[1], h);
        diceWorld.spawnDie(cx + h * 2.4f, cy - h * 0.8f, 195.0f, kDieStyles[2], h);
    }

    void addDie() {
        if (diceWorld.dice().size() >= 12) return;
        const size_t styleIdx = diceWorld.dice().size() % (sizeof(kDieStyles) / sizeof(kDieStyles[0]));
        diceWorld.spawnDie(static_cast<float>(winW) * 0.5f, static_cast<float>(winH) * 0.45f,
                           180.0f, kDieStyles[styleIdx], dieHalfExtent());
        foley.triggerSound(solengine::FoleySound::Snap, 0.6f, 0.0f, 1.3f);
    }

    void removeDie() {
        if (diceWorld.dice().size() <= 1) return;
        diceWorld.dice().pop_back();
        foley.triggerSound(solengine::FoleySound::Place, 0.45f, 0.0f, 0.9f);
    }

    void toggleMotion() {
        const bool nextState = !diceWorld.motionEnabled();
        diceWorld.setMotionEnabled(nextState);
        foley.triggerSound(solengine::FoleySound::Snap, 0.5f, 0.0f, nextState ? 1.25f : 0.85f);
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
        bgSystem.invalidateCache();
        renderer.invalidateBgTexture();
        diceWorld.setBounds(static_cast<float>(winW), static_cast<float>(winH));
        tableLight.x = static_cast<float>(winW) * 0.5f;
        tableLight.y = static_cast<float>(winH) * 0.22f;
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
        const float y = static_cast<float>(winH) - btnH - 18.0f;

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
            { "+", false, dieCount >= 12, true, kActionAddDie },
            { "LIST", showDiceOverlay, false, false, kActionToggleOverlay },
            { "TABLE", false, false, false, kActionNextTable },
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

        float curX = std::max(10.0f, (static_cast<float>(winW) - totalW) * 0.5f);
        for (size_t i = 0; i < specs.size(); ++i) {
            hudButtons.push_back(HudButton{
                curX, y, widths[i], btnH,
                specs[i].label, specs[i].active, specs[i].disabled,
                specs[i].isStepper ? symbolFontSize : fontSize,
                specs[i].action
            });
            curX += widths[i] + gap;
        }

        // Top-right TOTAL badge also acts as a quick toggle for the dice breakdown overlay
        const std::string diceStatus = diceWorld.allSettled()
            ? ("TOTAL: " + std::to_string(diceWorld.totalValue()))
            : "ROLLING...";
        const float badgeTextW = eatsbits::ui::glyph::getVectorTextWidth(fontSize, diceStatus);
        const float badgeW = std::max(128.0f, badgeTextW + 28.0f);
        const float badgeX = static_cast<float>(winW) - badgeW - 14.0f;
        totalBadgeBtn = HudButton{
            badgeX, 14.0f, badgeW, 32.0f,
            diceStatus, showDiceOverlay, false, fontSize, kActionToggleOverlay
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
        const float panelX = std::max(14.0f, static_cast<float>(winW) - panelW - 14.0f);
        const float panelY = 54.0f + slideY;

        // Semi-transparent glass panel
        renderer.drawRoundedRect(panelX, panelY, panelW, panelH, 12.0f, 0.04f, 0.08f, 0.06f, 0.76f * a);
        renderer.drawRoundedRectOutline(panelX, panelY, panelW, panelH, 12.0f, 0.42f, 0.92f, 0.70f, 0.34f * a, 1.25f);

        // Header
        const float headerY = panelY + padY;
        const std::string headerLeft = "DICE (" + std::to_string(count) + ")";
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

            drawMiniDieIcon(renderer, cx, cy + (rowH - iconSize) * 0.5f, iconSize, d.style, d.topValue, a);

            const std::string idxLabel = "#" + std::to_string(i + 1);
            eatsbits::ui::glyph::drawVectorText(renderer, cx + iconSize + 8.0f, cy + (rowH - 11.5f) * 0.5f,
                                                11.5f, idxLabel, 0.76f, 0.84f, 0.79f, 0.82f * a);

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

    void handleHudAction(int actionId) {
        switch (actionId) {
            case kActionToggleMotion:
                toggleMotion();
                break;
            case kActionRollAll:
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
                auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
                if (!bgSystem.availableThemes().empty()) {
                    applyActiveTheme(currentThemeIdx + 1, 0);
                    foley.triggerSound(solengine::FoleySound::Slide, 0.65f, 0.0f);
                }
                break;
            }
            case kActionToggleOverlay:
                showDiceOverlay = !showDiceOverlay;
                foley.triggerSound(solengine::FoleySound::Snap, 0.42f, 0.0f, showDiceOverlay ? 1.2f : 0.9f);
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
                if (totalBadgeBtn.hitTest(ev.x, ev.y)) {
                    handleHudAction(totalBadgeBtn.actionId);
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

                const int dieIdx = diceWorld.hitTest(ev.x, ev.y);
                if (dieIdx >= 0) {
                    if (ev.button == 1) {
                        diceWorld.rollDie(diceWorld.dice()[static_cast<size_t>(dieIdx)].id);
                        foley.triggerSound(solengine::FoleySound::Snap, 0.7f, panForX(ev.x), 1.25f);
                    } else {
                        diceWorld.grabDie(dieIdx, ev.id, ev.x, ev.y);
                        foley.triggerSound(solengine::FoleySound::Snap, 0.55f, panForX(ev.x), 1.35f);
                    }
                }
            } else if (ev.type == tabletop::input::PointerEventType::Move) {
                diceWorld.moveGrabbedDie(ev.id, ev.x, ev.y);
            } else if (ev.type == tabletop::input::PointerEventType::Up ||
                       ev.type == tabletop::input::PointerEventType::Cancel) {
                diceWorld.releaseGrabbedDie(ev.id, ev.vx, ev.vy);
            }
        }

        // Step 3D rigid-body dice simulation (includes continuous accelerometer when enabled)
        diceWorld.step(dt);

        // Smoothly animate dice breakdown overlay opacity
        const float targetOverlayAlpha = showDiceOverlay ? 1.0f : 0.0f;
        const float alphaStep = dt * 9.0f;
        if (overlayAlpha < targetOverlayAlpha) {
            overlayAlpha = std::min(targetOverlayAlpha, overlayAlpha + alphaStep);
        } else if (overlayAlpha > targetOverlayAlpha) {
            overlayAlpha = std::max(targetOverlayAlpha, overlayAlpha - alphaStep);
        }

        // Render Frame
        auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
        renderer.beginFrame(static_cast<float>(winW), static_cast<float>(winH));
        renderer.setGlobalLight(tableLight);
        renderer.setShaderTime(static_cast<float>(now));

        // 1. Procedural PBR Tabletop Surface
        renderer.setTableSurfaceLighting(bgSystem.activeLacquer(), bgSystem.activeReliefBump());
        bgSystem.renderBackground(renderer, 0.0f, 0.0f,
                                  static_cast<float>(winW), static_cast<float>(winH),
                                  activeThemeSlug, tableLight, 2026u);

        // 2. 3D beveled dice + planar cast shadows
        diceRenderer.drawDice(renderer, diceWorld.dice(), static_cast<float>(winW), static_cast<float>(winH), tableLight);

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

        // 4. Top status bar (surface label + dice total readout)
        const float fontSize = 12.5f;
        const std::string surfaceText = activeThemeLabel + " (" + surfaceMaterialLabel(activeSurfaceMat) + ")";
        const float surfW = std::min(static_cast<float>(winW) - 200.0f,
                                     eatsbits::ui::glyph::getVectorTextWidth(fontSize, surfaceText) + 28.0f);
        if (surfW > 90.0f) {
            renderer.drawRoundedRect(14.0f, 14.0f, surfW, 32.0f, 8.0f, 0.04f, 0.08f, 0.06f, 0.74f);
            renderer.drawRoundedRectOutline(14.0f, 14.0f, surfW, 32.0f, 8.0f, 0.78f, 0.86f, 0.80f, 0.16f, 1.0f);
            eatsbits::ui::glyph::drawVectorText(renderer, 28.0f, 23.0f, fontSize, surfaceText, 0.90f, 0.94f, 0.91f, 0.96f);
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
        if (diceWorld.allSettled()) {
            eatsbits::ui::glyph::drawVectorText(renderer, badgeTx, 23.0f, totalBadgeBtn.fontSize, totalBadgeBtn.label,
                                                0.45f, 0.94f, 0.72f, 0.98f);
        } else {
            eatsbits::ui::glyph::drawVectorText(renderer, badgeTx, 23.0f, totalBadgeBtn.fontSize, totalBadgeBtn.label,
                                                0.96f, 0.82f, 0.42f, 0.98f);
        }

        // 4b. Semi-transparent floating dice breakdown overlay (click-through)
        drawDiceOverlay();

        // 5. Bottom touch-friendly HUD buttons (Motion, Roll, -, +, List, Table)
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
void throwdice_pointer_event(int type, uint32_t id, int kind, float x, float y, int button) {
    if (!g_app) return;
    const auto pk = (kind == 1) ? tabletop::input::PointerKind::Touch
                  : (kind == 2) ? tabletop::input::PointerKind::Pen
                                : tabletop::input::PointerKind::Mouse;
    if (type == 0) {
        g_app->touch.onPointerDown(id, pk, x, y, button);
    } else if (type == 1) {
        g_app->touch.onPointerMove(id, pk, x, y);
    } else if (type == 2) {
        g_app->touch.onPointerUp(id, pk, x, y, false);
    } else if (type == 3) {
        g_app->touch.onPointerUp(id, pk, x, y, true);
    }
}

} // extern "C"
#endif

int main() {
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
    void* nativeHandle = static_cast<void*>(glfwGetWin32Window(g_app->window));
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
    g_app->renderer.initDefaultMonospaceAtlas();

    g_app->touch.attach(g_app->window);

    // Initialize procedural tabletop themes
    auto& bgSystem = solengine::ProceduralBackgroundSystem::instance();
    bgSystem.scanThemesFolder("themes");
    const auto& availThemes = bgSystem.availableThemes();
    for (size_t i = 0; i < availThemes.size(); ++i) {
        if (availThemes[i].id == "shader_royal_velvet" || availThemes[i].id.find("velvet") != std::string::npos) {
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

        if (ev.dieToDie) {
            const float intensity = std::clamp(ev.speed / 650.0f, 0.16f, 0.85f);
            g_app->foley.triggerSound(solengine::FoleySound::Snap, intensity, pan, 1.38f + intensity * 0.18f);
            return;
        }

        switch (g_app->activeSurfaceMat) {
            case solengine::SurfaceAcousticMaterial::Felt: {
                const float intensity = std::clamp(ev.speed / 1550.0f, 0.06f, 0.28f);
                g_app->foley.triggerSound(solengine::FoleySound::Place, intensity, pan, 0.42f + intensity * 0.10f);
                break;
            }
            case solengine::SurfaceAcousticMaterial::Leather: {
                const float intensity = std::clamp(ev.speed / 950.0f, 0.12f, 0.62f);
                g_app->foley.triggerSound(solengine::FoleySound::Place, intensity, pan, 0.68f + intensity * 0.18f);
                break;
            }
            case solengine::SurfaceAcousticMaterial::Wood: {
                const float intensity = std::clamp(ev.speed / 720.0f, 0.18f, 0.90f);
                g_app->foley.triggerSound(solengine::FoleySound::Place, intensity, pan, 0.94f + intensity * 0.24f);
                if (ev.speed > 260.0f) {
                    g_app->foley.triggerSound(solengine::FoleySound::Snap, intensity * 0.32f, pan, 0.92f);
                }
                break;
            }
            case solengine::SurfaceAcousticMaterial::Stone:
            case solengine::SurfaceAcousticMaterial::Metal: {
                const float intensity = std::clamp(ev.speed / 580.0f, 0.22f, 1.0f);
                g_app->foley.triggerSound(solengine::FoleySound::Snap, intensity * 0.72f, pan, 1.32f + intensity * 0.26f);
                g_app->foley.triggerSound(solengine::FoleySound::Place, intensity * 0.68f, pan, 1.18f + intensity * 0.22f);
                break;
            }
            default: {
                const float intensity = std::clamp(ev.speed / 1000.0f, 0.10f, 0.50f);
                g_app->foley.triggerSound(solengine::FoleySound::Place, intensity, pan, 0.65f);
                break;
            }
        }
    });

    g_app->spawnStarterDice();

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

    g_app->foley.shutdown();
    g_app->touch.detach();
    g_app->renderer.shutdown();
    glfwDestroyWindow(g_app->window);
    g_app.reset();
    glfwTerminate();
    return 0;
#endif
}

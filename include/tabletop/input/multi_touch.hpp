#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

struct GLFWwindow;

namespace tabletop::input {

enum class PointerKind : uint8_t {
    Mouse = 0,
    Touch = 1,
    Pen = 2
};

enum class PointerEventType : uint8_t {
    Down = 0,
    Move = 1,
    Up = 2,
    Cancel = 3
};

struct PointerState {
    uint32_t id{0};
    PointerKind kind{PointerKind::Mouse};
    float x{0.0f};
    float y{0.0f};
    float startX{0.0f};
    float startY{0.0f};
    float prevX{0.0f};
    float prevY{0.0f};
    float vx{0.0f};        // Smoothed velocity (px/s)
    float vy{0.0f};        // Smoothed velocity (px/s)
    float contactW{0.0f};  // Touch contact width (px) if available
    float contactH{0.0f};  // Touch contact height (px) if available
    double lastTime{0.0};
    double downTime{0.0};
    int button{0};         // 0 = primary/touch, 1 = right mouse, 2 = middle
    bool active{false};
};

struct PointerEvent {
    PointerEventType type{PointerEventType::Move};
    uint32_t id{0};
    PointerKind kind{PointerKind::Mouse};
    float x{0.0f};
    float y{0.0f};
    float vx{0.0f};
    float vy{0.0f};
    int button{0};
};

class MultiTouchManager {
public:
    MultiTouchManager() = default;
    ~MultiTouchManager();

    MultiTouchManager(const MultiTouchManager&) = delete;
    MultiTouchManager& operator=(const MultiTouchManager&) = delete;

    /// Attaches GLFW mouse hooks and (on Windows) a WM_POINTER subclass WndProc.
    bool attach(GLFWwindow* window);
    void detach();

    /// Call once per frame after glfwPollEvents() to decay idle velocities and expose events.
    void beginFrame(double nowSeconds);

    /// Call at end of frame to clear per-frame discrete events.
    void endFrame();

    [[nodiscard]] const std::vector<PointerEvent>& events() const noexcept { return frameEvents_; }
    [[nodiscard]] const std::unordered_map<uint32_t, PointerState>& pointers() const noexcept { return pointers_; }
    [[nodiscard]] bool hasActiveTouch() const noexcept { return activeTouchCount_ > 0; }
    [[nodiscard]] float mouseX() const noexcept { return hoverMouseX_; }
    [[nodiscard]] float mouseY() const noexcept { return hoverMouseY_; }

    // Internal callbacks invoked by Win32 WndProc / GLFW
    void onPointerDown(uint32_t id, PointerKind kind, float x, float y, int button, float contactW = 0.0f, float contactH = 0.0f);
    void onPointerMove(uint32_t id, PointerKind kind, float x, float y, float contactW = 0.0f, float contactH = 0.0f);
    void onPointerUp(uint32_t id, PointerKind kind, float x, float y, bool cancelled = false);
    void onMouseHover(float x, float y);

private:
    GLFWwindow* window_{nullptr};
    double currentTime_{0.0};
    float hoverMouseX_{-1000.0f};
    float hoverMouseY_{-1000.0f};
    int activeTouchCount_{0};
    double lastTouchTimestamp_{-10.0};

    std::unordered_map<uint32_t, PointerState> pointers_;
    std::vector<PointerEvent> frameEvents_;

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
    void* hwnd_{nullptr};
    void* prevWndProc_{nullptr};
#endif
};

} // namespace tabletop::input

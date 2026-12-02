#include "tabletop/input/multi_touch.hpp"

#include <algorithm>
#include <cmath>

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#else
#include <GLFW/glfw3.h>
#endif

namespace tabletop::input {

namespace {

constexpr uint32_t kMousePointerId = 0x80000000u;

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
static MultiTouchManager* s_activeWin32Manager = nullptr;

static LRESULT CALLBACK tabletopPointerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MultiTouchManager* mgr = s_activeWin32Manager;
    WNDPROC prevProc = reinterpret_cast<WNDPROC>(GetPropW(hwnd, L"TabletopPrevWndProc"));

    if (mgr) {
        switch (msg) {
            case WM_POINTERDOWN:
            case WM_POINTERUPDATE:
            case WM_POINTERUP:
            case WM_POINTERCAPTURECHANGED: {
                const UINT32 pointerId = GET_POINTERID_WPARAM(wParam);
                POINTER_INFO pi{};
                if (GetPointerInfo(pointerId, &pi)) {
                    if (pi.pointerType == PT_TOUCH || pi.pointerType == PT_PEN) {
                        POINT pt = pi.ptPixelLocation;
                        ScreenToClient(hwnd, &pt);

                        float contactW = 0.0f;
                        float contactH = 0.0f;
                        if (pi.pointerType == PT_TOUCH) {
                            POINTER_TOUCH_INFO ti{};
                            if (GetPointerTouchInfo(pointerId, &ti)) {
                                contactW = static_cast<float>(ti.rcContact.right - ti.rcContact.left);
                                contactH = static_cast<float>(ti.rcContact.bottom - ti.rcContact.top);
                            }
                        }

                        const PointerKind kind = (pi.pointerType == PT_PEN) ? PointerKind::Pen : PointerKind::Touch;
                        const float fx = static_cast<float>(pt.x);
                        const float fy = static_cast<float>(pt.y);

                        if (msg == WM_POINTERDOWN) {
                            mgr->onPointerDown(pointerId, kind, fx, fy, 0, contactW, contactH);
                        } else if (msg == WM_POINTERUPDATE) {
                            mgr->onPointerMove(pointerId, kind, fx, fy, contactW, contactH);
                        } else if (msg == WM_POINTERUP) {
                            mgr->onPointerUp(pointerId, kind, fx, fy, false);
                        } else {
                            mgr->onPointerUp(pointerId, kind, fx, fy, true);
                        }
                        return 0; // Suppress legacy mouse promotion for touch/pen
                    }
                }
                break;
            }
            default:
                break;
        }
    }

    if (prevProc) {
        return CallWindowProcW(prevProc, hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
#endif

static MultiTouchManager* getManagerFromWindow(GLFWwindow* window) {
    return static_cast<MultiTouchManager*>(glfwGetWindowUserPointer(window));
}

static void glfwMouseButtonCallback(GLFWwindow* window, int button, int action, int /*mods*/) {
    auto* mgr = getManagerFromWindow(window);
    if (!mgr) return;
    double cx = 0.0, cy = 0.0;
    glfwGetCursorPos(window, &cx, &cy);
    const uint32_t pid = kMousePointerId + static_cast<uint32_t>(button);
    if (action == GLFW_PRESS) {
        mgr->onPointerDown(pid, PointerKind::Mouse, static_cast<float>(cx), static_cast<float>(cy), button);
    } else if (action == GLFW_RELEASE) {
        mgr->onPointerUp(pid, PointerKind::Mouse, static_cast<float>(cx), static_cast<float>(cy), false);
    }
}

static void glfwCursorPosCallback(GLFWwindow* window, double xpos, double ypos) {
    auto* mgr = getManagerFromWindow(window);
    if (!mgr) return;
    const float fx = static_cast<float>(xpos);
    const float fy = static_cast<float>(ypos);
    mgr->onMouseHover(fx, fy);
    for (int btn = 0; btn <= 2; ++btn) {
        const uint32_t pid = kMousePointerId + static_cast<uint32_t>(btn);
        if (mgr->pointers().find(pid) != mgr->pointers().end()) {
            mgr->onPointerMove(pid, PointerKind::Mouse, fx, fy);
        }
    }
}

} // namespace

MultiTouchManager::~MultiTouchManager() {
    detach();
}

bool MultiTouchManager::attach(GLFWwindow* window) {
    if (!window) return false;
    detach();
    window_ = window;
    currentTime_ = glfwGetTime();

    glfwSetWindowUserPointer(window_, this);
#if !defined(__EMSCRIPTEN__)
    glfwSetMouseButtonCallback(window_, glfwMouseButtonCallback);
    glfwSetCursorPosCallback(window_, glfwCursorPosCallback);
#endif

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
    HWND hwnd = glfwGetWin32Window(window_);
    if (hwnd) {
        hwnd_ = hwnd;
        s_activeWin32Manager = this;
        LONG_PTR prev = SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(tabletopPointerWndProc));
        prevWndProc_ = reinterpret_cast<void*>(prev);
        SetPropW(hwnd, L"TabletopPrevWndProc", reinterpret_cast<HANDLE>(prev));
        EnableMouseInPointer(FALSE);
    }
#endif
    return true;
}

void MultiTouchManager::detach() {
#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (hwnd_ && prevWndProc_) {
        HWND hwnd = static_cast<HWND>(hwnd_);
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(prevWndProc_));
        RemovePropW(hwnd, L"TabletopPrevWndProc");
        if (s_activeWin32Manager == this) {
            s_activeWin32Manager = nullptr;
        }
    }
    hwnd_ = nullptr;
    prevWndProc_ = nullptr;
#endif
    if (window_) {
        glfwSetMouseButtonCallback(window_, nullptr);
        glfwSetCursorPosCallback(window_, nullptr);
        window_ = nullptr;
    }
    pointers_.clear();
    frameEvents_.clear();
    activeTouchCount_ = 0;
}

void MultiTouchManager::beginFrame(double nowSeconds) {
    currentTime_ = nowSeconds;
    // Gently decay velocities of stationary held pointers
    for (auto& [id, p] : pointers_) {
        const double idle = nowSeconds - p.lastTime;
        if (idle > 0.03) {
            const float decay = std::exp(static_cast<float>(-idle * 18.0));
            p.vx *= decay;
            p.vy *= decay;
        }
    }
}

void MultiTouchManager::endFrame() {
    frameEvents_.clear();
}

void MultiTouchManager::onMouseHover(float x, float y) {
    hoverMouseX_ = x;
    hoverMouseY_ = y;
}

void MultiTouchManager::onPointerDown(uint32_t id, PointerKind kind, float x, float y, int button, float contactW, float contactH) {
    const double now = glfwGetTime();
    // Ignore Windows synthesized mouse clicks immediately after touch input
    if (kind == PointerKind::Mouse && (activeTouchCount_ > 0 || (now - lastTouchTimestamp_) < 0.15)) {
        return;
    }
    if (kind != PointerKind::Mouse) {
        lastTouchTimestamp_ = now;
    }

    PointerState state{};
    state.id = id;
    state.kind = kind;
    state.x = x;
    state.y = y;
    state.startX = x;
    state.startY = y;
    state.prevX = x;
    state.prevY = y;
    state.contactW = contactW;
    state.contactH = contactH;
    state.downTime = now;
    state.lastTime = now;
    state.button = button;
    state.active = true;

    auto [it, inserted] = pointers_.insert_or_assign(id, state);
    if (inserted && kind != PointerKind::Mouse) {
        ++activeTouchCount_;
    }

    frameEvents_.push_back(PointerEvent{
        PointerEventType::Down, id, kind, x, y, 0.0f, 0.0f, button
    });
}

void MultiTouchManager::onPointerMove(uint32_t id, PointerKind kind, float x, float y, float contactW, float contactH) {
    auto it = pointers_.find(id);
    if (it == pointers_.end()) return;

    const double now = glfwGetTime();
    if (kind != PointerKind::Mouse) {
        lastTouchTimestamp_ = now;
    }

    PointerState& p = it->second;
    const double dt = std::max(0.001, now - p.lastTime);
    const float instVx = (x - p.x) / static_cast<float>(dt);
    const float instVy = (y - p.y) / static_cast<float>(dt);

    // Exponential smoothing for crisp flick velocity
    const float alpha = 0.45f;
    p.vx = p.vx * (1.0f - alpha) + instVx * alpha;
    p.vy = p.vy * (1.0f - alpha) + instVy * alpha;
    p.prevX = p.x;
    p.prevY = p.y;
    p.x = x;
    p.y = y;
    if (contactW > 0.0f) p.contactW = contactW;
    if (contactH > 0.0f) p.contactH = contactH;
    p.lastTime = now;

    frameEvents_.push_back(PointerEvent{
        PointerEventType::Move, id, kind, x, y, p.vx, p.vy, p.button
    });
}

void MultiTouchManager::onPointerUp(uint32_t id, PointerKind kind, float x, float y, bool cancelled) {
    auto it = pointers_.find(id);
    if (it == pointers_.end()) return;

    const double now = glfwGetTime();
    if (kind != PointerKind::Mouse) {
        lastTouchTimestamp_ = now;
        activeTouchCount_ = std::max(0, activeTouchCount_ - 1);
    }

    PointerState p = it->second;
    pointers_.erase(it);

    frameEvents_.push_back(PointerEvent{
        cancelled ? PointerEventType::Cancel : PointerEventType::Up,
        id, kind, x, y, p.vx, p.vy, p.button
    });
}

} // namespace tabletop::input

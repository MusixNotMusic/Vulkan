#pragma once

#include <array>
#include <cstdint>
#include <string>

#include <windows.h>

// Minimal Win32 window with mouse/keyboard state. Rendering does not depend on
// this class except for size + HWND, so it can also be replaced by GLFW later.
class Window {
public:
    bool create(const std::string& title, int width, int height);
    void destroy();

    void setTitle(const std::string& utf8Title);

    // Processes pending messages. Returns false when the window should close.
    bool pumpEvents();
    bool shouldClose() const { return shouldClose_; }
    bool minimized() const { return minimized_; }

    // Returns true once after the client area changed size (and clears the flag).
    bool consumeResize();

    int width() const { return width_; }
    int height() const { return height_; }
    HWND handle() const { return hwnd_; }

    const std::array<uint8_t, 256>& keysDown() const { return keys_; }
    const std::array<uint8_t, 256>& keysPressed() const { return pressed_; }
    const std::array<uint8_t, 8>& mouseButtons() const { return mouseButtons_; }
    float mouseX() const { return mouseX_; }
    float mouseY() const { return mouseY_; }
    float scrollDelta() const { return scrollDelta_; }

    // Clears per-frame edge-triggered state.
    void endFrame();

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

    HWND hwnd_ = nullptr;
    HINSTANCE hinstance_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    bool shouldClose_ = false;
    bool minimized_ = false;
    bool resized_ = false;

    std::array<uint8_t, 256> keys_ = {};
    std::array<uint8_t, 256> pressed_ = {};
    std::array<uint8_t, 8> mouseButtons_ = {};
    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
    float scrollDelta_ = 0.0f;
};

std::wstring utf8ToWide(const std::string& text);

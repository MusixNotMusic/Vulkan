#include "Window.h"

#include "Log.h"

#include <algorithm>

namespace {

constexpr wchar_t kWindowClass[] = L"VulkanHotFrameworkWindow";

int mouseButtonIndex(UINT message) {
    switch (message) {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
            return 0;
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
            return 1;
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
            return 2;
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP:
            return 3;
        default:
            return -1;
    }
}

bool anyMouseButtonDown(const std::array<uint8_t, 8>& buttons) {
    return std::any_of(buttons.begin(), buttons.end(), [](uint8_t value) { return value != 0; });
}

}  // namespace

std::wstring utf8ToWide(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring result(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), result.data(), length);
    return result;
}

bool Window::create(const std::string& title, int width, int height) {
    hinstance_ = GetModuleHandleW(nullptr);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW windowClass = {};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    windowClass.lpfnWndProc = &Window::wndProc;
    windowClass.hInstance = hinstance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.lpszClassName = kWindowClass;

    if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        logging::error("RegisterClassExW failed (error %lu)", GetLastError());
        return false;
    }

    RECT rect = {0, 0, width, height};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    const int windowWidth = rect.right - rect.left;
    const int windowHeight = rect.bottom - rect.top;

    const std::wstring wideTitle = utf8ToWide(title.empty() ? "Vulkan Hot Framework" : title);
    hwnd_ = CreateWindowExW(0, kWindowClass, wideTitle.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                            windowWidth, windowHeight, nullptr, nullptr, hinstance_, this);
    if (hwnd_ == nullptr) {
        logging::error("CreateWindowExW failed (error %lu)", GetLastError());
        return false;
    }

    width_ = width;
    height_ = height;
    ShowWindow(hwnd_, SW_SHOW);
    ShowWindow(hwnd_, SW_RESTORE);
    UpdateWindow(hwnd_);
    SetForegroundWindow(hwnd_);

    logging::info("Window created (%dx%d, native handle %p)", width_, height_, static_cast<void*>(hwnd_));
    return true;
}

void Window::destroy() {
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void Window::setTitle(const std::string& utf8Title) {
    if (hwnd_ == nullptr) {
        return;
    }
    const std::wstring wideTitle = utf8ToWide(utf8Title);
    if (!wideTitle.empty()) {
        SetWindowTextW(hwnd_, wideTitle.c_str());
    }
}

bool Window::pumpEvents() {
    MSG message = {};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != 0) {
        if (message.message == WM_QUIT) {
            shouldClose_ = true;
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return !shouldClose_;
}

bool Window::consumeResize() {
    const bool result = resized_;
    resized_ = false;
    return result;
}

void Window::endFrame() {
    pressed_.fill(0);
    scrollDelta_ = 0.0f;
}

LRESULT CALLBACK Window::wndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Window* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* createStruct = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<Window*>(createStruct->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self != nullptr) {
        return self->handleMessage(hwnd, message, wParam, lParam);
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT Window::handleMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    hwnd_ = hwnd;

    switch (message) {
        case WM_CLOSE:
            shouldClose_ = true;
            return 0;

        case WM_DESTROY:
            shouldClose_ = true;
            return 0;

        case WM_SIZE: {
            const int newWidth = static_cast<int>(LOWORD(lParam));
            const int newHeight = static_cast<int>(HIWORD(lParam));
            const bool nowMinimized = wParam == SIZE_MINIMIZED || newWidth == 0 || newHeight == 0;
            if (nowMinimized) {
                minimized_ = true;
                width_ = std::max(newWidth, 0);
                height_ = std::max(newHeight, 0);
            } else {
                if (newWidth != width_ || newHeight != height_ || minimized_) {
                    resized_ = true;
                }
                minimized_ = false;
                width_ = newWidth;
                height_ = newHeight;
            }
            return 0;
        }

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (wParam < 256) {
                const auto key = static_cast<uint8_t>(wParam);
                if ((lParam & (1LL << 30)) == 0) {
                    pressed_[key] = 1;
                }
                keys_[key] = 1;
            }
            return message == WM_SYSKEYDOWN ? DefWindowProcW(hwnd, message, wParam, lParam) : 0;

        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (wParam < 256) {
                keys_[static_cast<uint8_t>(wParam)] = 0;
            }
            return message == WM_SYSKEYUP ? DefWindowProcW(hwnd, message, wParam, lParam) : 0;

        case WM_MOUSEMOVE:
            mouseX_ = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            mouseY_ = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            return 0;

        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_XBUTTONDOWN:
            mouseX_ = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            mouseY_ = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            if (const int index = mouseButtonIndex(message); index >= 0) {
                mouseButtons_[static_cast<size_t>(index)] = 1;
            }
            SetCapture(hwnd);
            return message == WM_XBUTTONDOWN ? TRUE : 0;

        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
        case WM_XBUTTONUP:
            mouseX_ = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            mouseY_ = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            if (const int index = mouseButtonIndex(message); index >= 0) {
                mouseButtons_[static_cast<size_t>(index)] = 0;
            }
            if (!anyMouseButtonDown(mouseButtons_)) {
                ReleaseCapture();
            }
            return message == WM_XBUTTONUP ? TRUE : 0;

        case WM_MOUSEWHEEL:
            scrollDelta_ += static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<float>(WHEEL_DELTA);
            return 0;

        case WM_SETFOCUS:
            return 0;

        case WM_KILLFOCUS:
        case WM_ACTIVATEAPP:
            if (message == WM_ACTIVATEAPP && wParam != FALSE) {
                return 0;
            }
            keys_.fill(0);
            mouseButtons_.fill(0);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT paint = {};
            BeginPaint(hwnd, &paint);
            EndPaint(hwnd, &paint);
            return 0;
        }

        default:
            break;
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

// A small message over the game's window. It never takes focus or input, so
// the pause menu under it works as usual. Use from one thread.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace bible {

class Banner {
public:
    Banner() noexcept = default;
    ~Banner() { close(); }
    Banner(const Banner&) = delete;
    Banner& operator=(const Banner&) = delete;

    // Shows the message until hide(). False when there is no game window in
    // front to put it on, or Windows refuses the window. The texts must live on.
    bool show(const wchar_t* title, const wchar_t* body) noexcept
    {
        const HWND game = game_in_front();
        if (!game)
            return false;
        if (window_ && game != game_)
            close();
        game_ = game;
        title_ = title;
        body_ = body;
        if (!window_ && !create())
            return false;
        wanted_ = true;
        if (!place()) {
            hide();
            return false;
        }
        ::InvalidateRect(window_, nullptr, FALSE);
        ::UpdateWindow(window_);
        return true;
    }

    void hide() noexcept
    {
        wanted_ = false;
        if (window_)
            ::ShowWindow(window_, SW_HIDE);
    }

    // Call often: handles the window's messages, follows the game's window and
    // steps aside while another program is in front.
    void update() noexcept
    {
        if (!window_)
            return;
        MSG message;
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            ::DispatchMessageW(&message);
        if (!window_ || !wanted_)
            return;
        if (game_in_front() == game_)
            (void)place();
        else
            ::ShowWindow(window_, SW_HIDE);
    }

private:
    static HWND game_in_front() noexcept
    {
        const HWND front = ::GetForegroundWindow();
        DWORD process = 0;
        if (!front || !::GetWindowThreadProcessId(front, &process) || process != ::GetCurrentProcessId())
            return nullptr;
        return front;
    }

    static HINSTANCE module() noexcept
    {
        HMODULE self = nullptr;
        ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCWSTR>(&Banner::procedure), &self);
        return self;
    }

    bool create() noexcept
    {
        WNDCLASSW type{};
        type.lpfnWndProc = &Banner::procedure;
        type.hInstance = module();
        type.lpszClassName = class_name;
        if (!::RegisterClassW(&type) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return false;
        // No owner: owning across threads would tie the game's input to ours.
        window_ = ::CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW, class_name, L"",
            WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, type.hInstance, this);
        if (!window_)
            return false;
        ::SetLayeredWindowAttributes(window_, 0, 235, LWA_ALPHA);
        return true;
    }

    // Top centre of the game's picture, sized for a 1080-line one.
    bool place() noexcept
    {
        RECT area{};
        POINT corner{};
        if (!::GetClientRect(game_, &area) || !::ClientToScreen(game_, &corner) || area.right <= 0 || area.bottom <= 0)
            return false;
        scale_ = area.bottom;
        const int width = px(520);
        const int height = px(104);
        return ::SetWindowPos(window_, HWND_TOPMOST, corner.x + (area.right - width) / 2, corner.y + px(48), width,
                              height, SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER) != 0;
    }

    int px(int at_1080) const noexcept { return ::MulDiv(at_1080, scale_, 1080); }

    void line(HDC dc, const wchar_t* text, int top, int size, int weight, COLORREF color) const noexcept
    {
        const HFONT font = ::CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                         DEFAULT_PITCH | FF_SWISS, L"Arial");
        const HGDIOBJ before = ::SelectObject(dc, font);
        ::SetTextColor(dc, color);
        RECT box{0, px(top), px(520), px(top + size + size / 2)};
        ::DrawTextW(dc, text, -1, &box, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        ::SelectObject(dc, before);
        ::DeleteObject(font);
    }

    void paint() noexcept
    {
        PAINTSTRUCT job{};
        const HDC dc = ::BeginPaint(window_, &job);
        RECT all{};
        ::GetClientRect(window_, &all);
        const HBRUSH back = ::CreateSolidBrush(RGB(24, 24, 32));
        ::FillRect(dc, &all, back);
        ::DeleteObject(back);
        ::SetBkMode(dc, TRANSPARENT);
        line(dc, title_, 12, 32, FW_BOLD, RGB(255, 255, 255));
        line(dc, body_, 62, 20, FW_NORMAL, RGB(205, 205, 215));
        ::EndPaint(window_, &job);
    }

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l)
    {
        if (message == WM_NCCREATE)
            ::SetWindowLongPtrW(window, GWLP_USERDATA,
                                reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
        auto* const self = reinterpret_cast<Banner*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
        switch (message) {
        case WM_PAINT:
            if (self && self->window_) {
                self->paint();
                return 0;
            }
            break;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_NCDESTROY:
            if (self)
                self->window_ = nullptr;
            break;
        default: break;
        }
        return ::DefWindowProcW(window, message, w, l);
    }

    void close() noexcept
    {
        wanted_ = false;
        if (window_) {
            ::DestroyWindow(window_);
            window_ = nullptr;
            ::UnregisterClassW(class_name, module());
        }
    }

    static constexpr const wchar_t* class_name = L"HideTheBibleBanner";
    HWND window_ = nullptr;
    HWND game_ = nullptr;
    const wchar_t* title_ = L"";
    const wchar_t* body_ = L"";
    int scale_ = 1080;
    bool wanted_ = false;
};

} // namespace bible

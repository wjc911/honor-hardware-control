#pragma once

#include "NativeDesign.h"

#include <chrono>
#include <cmath>

#pragma comment(lib, "advapi32.lib")

namespace native {
struct Notice {
    Icon icon;
    const wchar_t* title;
    const wchar_t* detail;
    COLORREF tone = accentDark;
};

enum class ToastTheme { system, light, dark };

struct ToastOptions {
    ToastTheme theme = ToastTheme::system;
    bool reducedMotion = false;
};

class Toast {
public:
    void Show(const Notice& notice, ToastOptions options = {}) {
        const HWND foreground = GetForegroundWindow();
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromWindow(foreground, MONITOR_DEFAULTTOPRIMARY), &monitor)) return;
        if (!window_ && !Create()) return;

        const UINT dpi = foreground ? GetDpiForWindow(foreground) : GetDpiForSystem();
        const int effectiveDpi = layoutTestDpi ? layoutTestDpi : dpi ? static_cast<int>(dpi) : 96;
        const bool resize = !theme_.body || theme_.dpi != effectiveDpi || language_ != uiLanguage;
        if (resize) {
            theme_.Reset(effectiveDpi);
            language_ = uiLanguage;
            SetWindowTextW(window_, tr(L"硬件快捷键提示"));
        }
        const RECT& work = monitor.rcWork;
        HDC dc = GetDC(window_);
        const int content = std::max(TextWidth(dc, theme_.strong, notice.title),
                                     TextWidth(dc, theme_.smallText, notice.detail));
        const int width = std::min(std::clamp(content+theme_.Px(68), theme_.Px(232), theme_.Px(322)),
                                   static_cast<int>(work.right-work.left)-theme_.Px(24));
        if (width < theme_.Px(160)) {
            ReleaseDC(window_, dc);
            return;
        }
        const int textWidth = width-theme_.Px(68);
        titleHeight_ = ParagraphHeight(dc, theme_.strong, notice.title, textWidth)+theme_.Px(4);
        detailHeight_ = ParagraphHeight(dc, theme_.smallText, notice.detail, textWidth)+theme_.Px(4);
        ReleaseDC(window_, dc);
        const int height = std::max(theme_.Px(56), titleHeight_+detailHeight_+theme_.Px(17));
        if (resize || size_.cx != width || size_.cy != height) {
            HRGN shape = CreateRoundRectRgn(0, 0, width + 1, height + 1, theme_.Px(16), theme_.Px(16));
            if (shape && !SetWindowRgn(window_, shape, FALSE)) DeleteObject(shape);
            size_ = {width, height};
        }

        const bool wasHidden = phase_ == Phase::hidden;
        notice_ = notice;
        options_ = options;
        palette_ = ReadPalette();
        animate_ = MotionEnabled();
        x_ = work.left + (work.right - work.left - width) / 2;
        travel_ = theme_.Px(16);
        y_ = work.bottom - height - travel_;

        if (wasHidden) {
            distance_ = animate_ ? 1.0 : 0.0;
            opacity_ = animate_ ? 0.0 : 1.0;
        } else if (!animate_) {
            distance_ = 0.0;
            opacity_ = 1.0;
        }
        lastY_ = Position();
        lastAlpha_ = Alpha();
        SetLayeredWindowAttributes(window_, 0, lastAlpha_, LWA_ALPHA);
        if (!SetWindowPos(window_, HWND_TOPMOST, x_, lastY_, width, height,
                          SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER)) {
            Hide();
            return;
        }
        PaintNow();

        if (animate_ && (wasHidden || phase_ == Phase::leaving)) {
            StartMotion(Phase::entering);
        } else if (!animate_ || phase_ != Phase::entering) {
            Rest();
        }
    }

    void Dismiss() { if (window_) Hide(); }
    ~Toast() { if (window_) DestroyWindow(window_); }
    Toast() = default;
    Toast(const Toast&) = delete;
    Toast& operator=(const Toast&) = delete;

private:
    using Clock = std::chrono::steady_clock;
    enum class Phase { hidden, entering, resting, leaving };

    struct Palette {
        COLORREF fill, border, text, secondary, icon, error;
        bool contrast = false;
    };

    static constexpr UINT_PTR MotionTimer = 1;
    static constexpr UINT_PTR HoldTimer = 2;
    static constexpr UINT FrameInterval = 16;
    static constexpr UINT SlideDuration = 167;
    static constexpr UINT HoldDuration = 2500;
    HWND window_{};
    Theme theme_;
    size_t language_{};
    ToastOptions options_;
    Notice notice_{Icon::check, L"", L""};
    Palette palette_{};
    Phase phase_ = Phase::hidden;
    bool animate_ = false;
    int x_{}, y_{}, travel_{}, lastY_{};
    int titleHeight_{}, detailHeight_{};
    SIZE size_{};
    BYTE lastAlpha_{};
    double distance_{}, opacity_{1.0}, firstDistance_{}, firstOpacity_{1.0};
    Clock::time_point motionStart_{}, holdUntil_{};

    bool Create() {
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSW cls{};
        cls.lpfnWndProc = Procedure;
        cls.hInstance = instance;
        cls.lpszClassName = L"HonorNativeToast";
        if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        window_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                                  cls.lpszClassName, tr(L"硬件快捷键提示"), WS_POPUP,
                                  0, 0, 0, 0, nullptr, nullptr, instance, this);
        return window_ != nullptr;
    }

    Palette ReadPalette() const {
        HIGHCONTRASTW contrast{sizeof(contrast)};
        if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
            (contrast.dwFlags & HCF_HIGHCONTRASTON)) {
            const COLORREF background = GetSysColor(COLOR_WINDOW);
            const COLORREF foreground = GetSysColor(COLOR_WINDOWTEXT);
            return {background, foreground, foreground, foreground, foreground, foreground, true};
        }

        bool dark = options_.theme == ToastTheme::dark;
        if (options_.theme == ToastTheme::system) {
            constexpr const wchar_t* personalization =
                L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
            DWORD light = 1;
            DWORD size = sizeof(light);
            if (RegGetValueW(HKEY_CURRENT_USER, personalization, L"SystemUsesLightTheme",
                             RRF_RT_REG_DWORD, nullptr, &light, &size) != ERROR_SUCCESS) {
                size = sizeof(light);
                light = 1;
                RegGetValueW(HKEY_CURRENT_USER, personalization, L"AppsUseLightTheme",
                             RRF_RT_REG_DWORD, nullptr, &light, &size);
            }
            dark = light == 0;
        }

        if (dark) {
            return {RGB(43, 43, 45), RGB(74, 74, 77), RGB(248, 248, 248), RGB(201, 201, 203),
                    RGB(245, 245, 245), RGB(255, 176, 168)};
        }
        return {RGB(250, 250, 250), RGB(213, 213, 217), RGB(32, 32, 32), RGB(82, 82, 85),
                RGB(47, 47, 49), bad};
    }

    bool MotionEnabled() const {
        BOOL enabled = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
        return enabled && !options_.reducedMotion && !palette_.contrast;
    }

    static double EaseArrival(double elapsed) {
        // Fluent cubic-bezier(0, 0, 0, 1): x = t³, y = 3t² − 2t³.
        const double t = std::cbrt(elapsed);
        return t * t * (3.0 - 2.0 * t);
    }

    int Position() const { return y_ + static_cast<int>(std::lround(travel_ * distance_)); }
    BYTE Alpha() const { return static_cast<BYTE>(std::lround(255.0 * opacity_)); }

    void Present() {
        const int top = Position();
        if (top != lastY_) {
            if (SetWindowPos(window_, nullptr, x_, top, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW)) {
                lastY_ = top;
            }
        }
        const BYTE alpha = Alpha();
        if (alpha != lastAlpha_ && SetLayeredWindowAttributes(window_, 0, alpha, LWA_ALPHA)) {
            lastAlpha_ = alpha;
        }
    }

    void StartMotion(Phase direction) {
        KillTimer(window_, HoldTimer);
        phase_ = direction;
        motionStart_ = Clock::now();
        firstDistance_ = distance_;
        firstOpacity_ = opacity_;
        if (!SetTimer(window_, MotionTimer, FrameInterval, nullptr)) {
            if (direction == Phase::leaving) Hide();
            else Rest();
        }
    }

    void Frame() {
        if (phase_ != Phase::entering && phase_ != Phase::leaving) return;
        const double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - motionStart_).count();
        const double fraction = std::clamp(elapsed / SlideDuration, 0.0, 1.0);
        const bool entering = phase_ == Phase::entering;
        if (fraction >= 1.0) {
            if (entering) Rest();
            else Hide();
            return;
        }
        // The exiting Fluent curve is the arrival curve played in reverse.
        const double progress = entering ? EaseArrival(fraction) : 1.0 - EaseArrival(1.0 - fraction);
        distance_ = firstDistance_ + ((entering ? 0.0 : 1.0) - firstDistance_) * progress;
        opacity_ = firstOpacity_ + ((entering ? 1.0 : 0.0) - firstOpacity_) * progress;
        Present();
    }

    void Rest() {
        KillTimer(window_, MotionTimer);
        phase_ = Phase::resting;
        distance_ = 0.0;
        opacity_ = 1.0;
        Present();
        const UINT duration = animate_ ? HoldDuration : 2800;
        holdUntil_ = Clock::now() + std::chrono::milliseconds(duration);
        if (!SetTimer(window_, HoldTimer, duration, nullptr)) Hide();
    }

    void Hide() {
        KillTimer(window_, MotionTimer);
        KillTimer(window_, HoldTimer);
        phase_ = Phase::hidden;
        ShowWindow(window_, SW_HIDE);
    }

    void EndHold() {
        if (phase_ != Phase::resting) return;
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(holdUntil_ - Clock::now()).count();
        if (remaining > 0) {
            if (!SetTimer(window_, HoldTimer, static_cast<UINT>(remaining), nullptr)) Hide();
        } else if (animate_) {
            StartMotion(Phase::leaving);
        } else {
            Hide();
        }
    }

    void PaintNow() const {
        InvalidateRect(window_, nullptr, FALSE);
        UpdateWindow(window_);
    }

    void AppearanceChanged() {
        if (phase_ == Phase::hidden) return;
        palette_ = ReadPalette();
        animate_ = MotionEnabled();
        if (!animate_ && phase_ == Phase::leaving) {
            Hide();
            return;
        }
        if (!animate_ && phase_ == Phase::entering) Rest();
        PaintNow();
    }

    void Draw(HDC dc, const RECT& client) const {
        const auto px = [this](int n) { return theme_.Px(n); };
        const auto mirror = [&](RECT rect) {
            if (!RightToLeft()) return rect;
            return RECT{client.right-rect.right, rect.top, client.right-rect.left, rect.bottom};
        };
        Fill(dc, client, palette_.fill);
        Round(dc, client, px(8), palette_.fill, palette_.border);
        const COLORREF iconColor = notice_.tone == bad ? palette_.error : palette_.icon;
        DrawIcon(dc, notice_.icon, mirror({px(16), 0, px(36), 0}).left, (client.bottom-px(20))/2, px(20), iconColor);
        const int top = (client.bottom-titleHeight_-detailHeight_-px(2))/2;
        WrappedText(dc, theme_.strong, notice_.title, mirror({px(50), top, client.right-px(18), top+titleHeight_}),
                    palette_.text, false, RightToLeft());
        WrappedText(dc, theme_.smallText, notice_.detail, mirror({px(50), top+titleHeight_+px(2),
                    client.right-px(18), top+titleHeight_+detailHeight_+px(2)}), palette_.secondary, false, RightToLeft());
    }

    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self = reinterpret_cast<Toast*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self) return DefWindowProcW(window, message, wParam, lParam);
        switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC target = BeginPaint(window, &paint);
            {
                PaintBuffer buffer(target, paint.rcPaint);
                RECT client{};
                GetClientRect(window, &client);
                self->Draw(buffer.Dc(), client);
            }
            EndPaint(window, &paint);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_PRINTCLIENT: {
            RECT client{};
            GetClientRect(window, &client);
            self->Draw(reinterpret_cast<HDC>(wParam), client);
            return 0;
        }
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
        case WM_SYSCOLORCHANGE:
            self->AppearanceChanged();
            return 0;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_TIMER:
            if (wParam == MotionTimer) self->Frame();
            else if (wParam == HoldTimer) self->EndHold();
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }
};
}

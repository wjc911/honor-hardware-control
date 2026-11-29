#pragma once

#include <windows.h>

#include <algorithm>
#include <string>
#include <string_view>

#include "NativeLocale.h"

namespace native {
inline constexpr COLORREF background = RGB(244, 244, 248);
inline constexpr COLORREF surface = RGB(255, 255, 255);
inline constexpr COLORREF ink = RGB(32, 33, 55);
inline constexpr COLORREF muted = RGB(89, 92, 115);
inline constexpr COLORREF line = RGB(224, 225, 236);
inline constexpr COLORREF divider = RGB(237, 237, 245);
inline constexpr COLORREF rail = RGB(246, 245, 251);
inline constexpr COLORREF input = RGB(249, 248, 252);
inline constexpr COLORREF accent = RGB(82, 59, 185);
inline constexpr COLORREF accentDark = RGB(61, 42, 147);
inline constexpr COLORREF tint = RGB(238, 234, 250);
inline constexpr COLORREF selected = RGB(232, 225, 250);
inline constexpr COLORREF focus = RGB(146, 122, 230);
inline constexpr COLORREF good = RGB(32, 99, 74);
inline constexpr COLORREF bad = RGB(151, 47, 40);

struct Theme {
    int dpi = 96;
    HFONT body{}, smallText{}, strong{}, heading{}, title{};
    int Px(int value) const { return MulDiv(value, dpi, 96); }
    HFONT Font(int size, int weight = FW_NORMAL) const {
        return CreateFontW(-Px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH, UiFont());
    }
    void Reset(int next) {
        for (HFONT current : {body, smallText, strong, heading, title}) if (current) DeleteObject(current);
        dpi = next;
        body = Font(14);
        smallText = Font(12);
        strong = Font(14, FW_SEMIBOLD);
        heading = Font(26, FW_BOLD);
        title = Font(20, FW_BOLD);
    }
    ~Theme() {
        for (HFONT current : {body, smallText, strong, heading, title}) if (current) DeleteObject(current);
    }
};

inline void Fill(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

inline void Round(HDC dc, const RECT& rect, int radius, COLORREF color, COLORREF border) {
    HGDIOBJ brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ pen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, color);
    SetDCPenColor(dc, border);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius * 2, radius * 2);
    SelectObject(dc, pen);
    SelectObject(dc, brush);
}

inline void Text(HDC dc, HFONT font, std::wstring_view text, RECT rect, COLORREF color,
                 UINT format = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS) {
    HGDIOBJ previous = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.data(), static_cast<int>(text.size()), &rect,
              format | DT_NOPREFIX | (RightToLeft() ? DT_RTLREADING : 0));
    SelectObject(dc, previous);
}

inline int TextWidth(HDC dc, HFONT font, std::wstring_view text) {
    HGDIOBJ previous = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text.data(), static_cast<int>(text.size()), &size);
    SelectObject(dc, previous);
    return size.cx;
}

inline int ParagraphHeight(HDC dc, HFONT font, std::wstring_view text, int width) {
    HGDIOBJ previous = SelectObject(dc, font);
    RECT rect{0, 0, std::max(1, width), 0};
    DrawTextW(dc, text.data(), static_cast<int>(text.size()), &rect, DT_CALCRECT | DT_WORDBREAK |
              DT_EDITCONTROL | DT_NOPREFIX | (RightToLeft() ? DT_RTLREADING : 0));
    SelectObject(dc, previous);
    return rect.bottom;
}

inline void WrappedText(HDC dc, HFONT font, std::wstring_view text, RECT rect, COLORREF color,
                        bool center = false, bool alignRight = false) {
    const int height = ParagraphHeight(dc, font, text, rect.right - rect.left);
    rect.top += std::max(0L, (rect.bottom - rect.top - height) / 2);
    Text(dc, font, text, rect, color, DT_WORDBREAK | DT_EDITCONTROL |
         (center ? DT_CENTER : alignRight ? DT_RIGHT : DT_LEFT));
}

class PaintBuffer {
public:
    PaintBuffer(HDC target, const RECT& area) : target_(target), rect_(area) {
        if (RightToLeft()) return;
        int width = rect_.right - rect_.left;
        int height = rect_.bottom - rect_.top;
        if (width <= 0 || height <= 0) return;
        buffer_ = CreateCompatibleDC(target);
        bitmap_ = CreateCompatibleBitmap(target, width, height);
        if (buffer_ && bitmap_) {
            previous_ = SelectObject(buffer_, bitmap_);
            SetViewportOrgEx(buffer_, -rect_.left, -rect_.top, nullptr);
        }
    }
    HDC Dc() const { return previous_ ? buffer_ : target_; }
    ~PaintBuffer() {
        if (previous_) {
            BitBlt(target_, rect_.left, rect_.top, rect_.right - rect_.left, rect_.bottom - rect_.top,
                   buffer_, rect_.left, rect_.top, SRCCOPY);
            SelectObject(buffer_, previous_);
        }
        if (bitmap_) DeleteObject(bitmap_);
        if (buffer_) DeleteDC(buffer_);
    }
    PaintBuffer(const PaintBuffer&) = delete;
    PaintBuffer& operator=(const PaintBuffer&) = delete;
private:
    HDC target_, buffer_{};
    RECT rect_;
    HBITMAP bitmap_{};
    HGDIOBJ previous_{};
};

enum class Icon { sliders, battery, performance, display, keyboard, audio, camera, microphone, check, warning };

inline void DrawIcon(HDC dc, Icon icon, int x, int y, int size, COLORREF color) {
    HPEN pen = CreatePen(PS_SOLID, std::max(1, (size + 8) / 14), color);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    auto X = [&](int value) { return x + MulDiv(value, size, 24); };
    auto Y = [&](int value) { return y + MulDiv(value, size, 24); };
    auto stroke = [&](int x1, int y1, int x2, int y2) {
        MoveToEx(dc, X(x1), Y(y1), nullptr);
        LineTo(dc, X(x2), Y(y2));
    };
    auto box = [&](int x1, int y1, int x2, int y2, int radius) {
        RoundRect(dc, X(x1), Y(y1), X(x2), Y(y2), X(radius) - x, Y(radius) - y);
    };
    switch (icon) {
    case Icon::sliders:
        stroke(3, 6, 21, 6); stroke(3, 12, 21, 12); stroke(3, 18, 21, 18);
        stroke(8, 3, 8, 9); stroke(16, 9, 16, 15); stroke(11, 15, 11, 21);
        break;
    case Icon::battery:
        box(2, 7, 20, 18, 4); stroke(22, 10, 22, 15); stroke(6, 12, 15, 12);
        break;
    case Icon::performance:
        MoveToEx(dc, X(13), Y(3), nullptr); LineTo(dc, X(5), Y(13));
        LineTo(dc, X(11), Y(13)); LineTo(dc, X(10), Y(22));
        LineTo(dc, X(19), Y(10)); LineTo(dc, X(13), Y(10)); LineTo(dc, X(13), Y(3));
        break;
    case Icon::display:
        box(2, 4, 22, 17, 4); stroke(12, 17, 12, 21); stroke(8, 21, 16, 21);
        break;
    case Icon::keyboard:
        box(2, 6, 22, 18, 4); stroke(6, 10, 8, 10); stroke(11, 10, 13, 10);
        stroke(16, 10, 18, 10); stroke(7, 14, 17, 14);
        break;
    case Icon::audio:
        stroke(3, 9, 7, 9); stroke(7, 9, 12, 5); stroke(12, 5, 12, 19);
        stroke(12, 19, 7, 15); stroke(7, 15, 3, 15); stroke(3, 15, 3, 9);
        Arc(dc, X(8), Y(4), X(22), Y(20), X(17), Y(19), X(17), Y(5));
        break;
    case Icon::camera:
        box(2, 6, 16, 19, 4); stroke(16, 10, 22, 7); stroke(22, 7, 22, 18); stroke(22, 18, 16, 15);
        break;
    case Icon::microphone:
        box(9, 2, 16, 15, 7); stroke(12, 18, 12, 22); stroke(8, 22, 16, 22);
        Arc(dc, X(5), Y(6), X(20), Y(19), X(5), Y(12), X(20), Y(12));
        break;
    case Icon::check:
        stroke(5, 12, 10, 17); stroke(10, 17, 20, 7);
        break;
    case Icon::warning:
        stroke(12, 4, 12, 15); stroke(12, 18, 12, 20);
        break;
    }
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}
}

#pragma once

#include <dwmapi.h>

#include "NativeDesign.h"

#pragma comment(lib, "advapi32.lib")

namespace appTheme {
enum class Preference : DWORD { system, light, dark };
enum class Matte { surface, rail, background, input };
inline constexpr auto& settingsKey = native::uiSettingsKey;
inline constexpr wchar_t personalizeKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";

struct Palette {
    COLORREF background, surface, ink, muted, line, divider, rail, input;
    COLORREF accent, accentDark, tint, selected, focus, good, bad, onAccent;
    COLORREF disabledText, disabledFill, highlightLine;
};

inline constexpr Palette light{
    native::background, native::surface, native::ink, native::muted, native::line, native::divider,
    native::rail, native::input, native::accent, native::accentDark, native::tint,
    native::selected, native::focus, native::good, native::bad, RGB(255,255,255),
    RGB(106,103,122), RGB(220,215,237), RGB(168,153,213)
};
inline constexpr Palette dark{
    RGB(25,24,31), RGB(35,34,44), RGB(244,242,250), RGB(187,182,204),
    RGB(72,68,88), RGB(57,54,71), RGB(31,30,40), RGB(42,40,54),
    RGB(172,149,251), RGB(208,192,255), RGB(57,47,80), RGB(69,55,99),
    RGB(203,183,255), RGB(137,217,180), RGB(255,155,148), RGB(31,22,54),
    RGB(163,156,182), RGB(58,53,73), RGB(119,102,164)
};

inline DWORD ReadDword(const wchar_t* key, const wchar_t* name, DWORD fallback) {
    DWORD result{}, size = sizeof(result);
    return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD,
                        nullptr, &result, &size) == ERROR_SUCCESS ? result : fallback;
}

inline Preference ReadPreference() {
    DWORD value = ReadDword(settingsKey, L"Theme", 0);
    return value <= 2 ? static_cast<Preference>(value) : Preference::system;
}

inline void SavePreference(Preference preference) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, settingsKey, 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    const DWORD value = static_cast<DWORD>(preference);
    RegSetValueExW(key, L"Theme", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
}

inline Palette Resolve(Preference preference, bool& isDark, bool& isHighContrast) {
    HIGHCONTRASTW contrast{sizeof(contrast)};
    isHighContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
                     (contrast.dwFlags & HCF_HIGHCONTRASTON);
    isDark = preference == Preference::dark ||
             (preference == Preference::system && ReadDword(personalizeKey, L"AppsUseLightTheme", 1) == 0);
    if (!isHighContrast) return isDark ? dark : light;
    const COLORREF bg = GetSysColor(COLOR_WINDOW), text = GetSysColor(COLOR_WINDOWTEXT);
    const COLORREF highlight = GetSysColor(COLOR_HIGHLIGHT), link = GetSysColor(COLOR_HOTLIGHT);
    return {bg, bg, text, text, text, text, bg, bg, highlight, text, bg, bg, highlight,
            text, text, GetSysColor(COLOR_HIGHLIGHTTEXT), GetSysColor(COLOR_GRAYTEXT), bg, text};
}

inline void Frame(HWND handle, const Palette& palette, bool isDark, bool isHighContrast) {
    if (!handle) return;
    const BOOL immersive = isDark && !isHighContrast;
    DwmSetWindowAttribute(handle, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersive, sizeof(immersive));
    const COLORREF caption = isHighContrast ? DWMWA_COLOR_DEFAULT : palette.surface;
    const COLORREF text = isHighContrast ? DWMWA_COLOR_DEFAULT : palette.ink;
    DwmSetWindowAttribute(handle, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    DwmSetWindowAttribute(handle, DWMWA_TEXT_COLOR, &text, sizeof(text));
}
}

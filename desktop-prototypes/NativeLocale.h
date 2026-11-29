#pragma once

#include <windows.h>

#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>

namespace native {
inline constexpr wchar_t uiSettingsKey[] = L"Software\\HonorHardwareControl";
inline constexpr struct UiLocale { const wchar_t* tag; const wchar_t* name; } uiLanguages[] = {
    {L"zh-Hans", L"简体中文"}, {L"en", L"English"}, {L"es", L"Español"}, {L"hi", L"हिन्दी"},
    {L"ar", L"العربية"}, {L"pt", L"Português"}, {L"fr", L"Français"}, {L"ja", L"日本語"},
    {L"de", L"Deutsch"}, {L"ru", L"Русский"},
};
inline size_t uiLanguage = 1;
inline int layoutTestDpi = 0;

inline bool ChineseUi() { return uiLanguage == 0; }
inline bool RightToLeft() { return uiLanguage == 4; }
inline DWORD UiDirection() { return RightToLeft() ? WS_EX_LAYOUTRTL | WS_EX_RTLREADING : 0; }

inline const wchar_t* UiFont() {
    switch (uiLanguage) {
    case 0: return L"Microsoft YaHei UI";
    case 3: return L"Nirmala UI";
    case 7: return L"Yu Gothic UI";
    default: return L"Segoe UI";
    }
}

inline int LanguageIndex(std::wstring_view tag) {
    const size_t part = tag.find_first_of(L"-_");
    const std::wstring_view primary = tag.substr(0, part);
    if (primary.size() == 2 && CompareStringOrdinal(primary.data(), 2, L"zh", 2, TRUE) == CSTR_EQUAL) {
        if (part != std::wstring_view::npos) {
            const auto script = tag.substr(part + 1);
            for (const std::wstring_view traditional : {L"Hant", L"TW", L"HK", L"MO"}) {
                if (script.size() >= traditional.size() &&
                    CompareStringOrdinal(script.data(), static_cast<int>(traditional.size()), traditional.data(),
                                         static_cast<int>(traditional.size()), TRUE) == CSTR_EQUAL &&
                    (script.size() == traditional.size() || script[traditional.size()] == L'-')) return -1;
            }
        }
        return 0;
    }
    if (primary.size() != 2) return -1;
    for (size_t i = 1; i < std::size(uiLanguages); ++i) {
        if (CompareStringOrdinal(primary.data(), 2, uiLanguages[i].tag, 2, TRUE) == CSTR_EQUAL) return static_cast<int>(i);
    }
    return -1;
}

inline int ReadLanguagePreference() {
    wchar_t tag[LOCALE_NAME_MAX_LENGTH]{};
    DWORD bytes = sizeof(tag);
    if (RegGetValueW(HKEY_CURRENT_USER, uiSettingsKey, L"Language", RRF_RT_REG_SZ,
                     nullptr, tag, &bytes) != ERROR_SUCCESS) return -1;
    return LanguageIndex(tag);
}

inline bool SaveLanguagePreference(int index) {
    if (index < -1 || index >= static_cast<int>(std::size(uiLanguages))) return false;
    const std::wstring_view tag = index < 0 ? L"system" : uiLanguages[index].tag;
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, uiSettingsKey, 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    const auto result = RegSetValueExW(key, L"Language", 0, REG_SZ, reinterpret_cast<const BYTE*>(tag.data()),
                                      static_cast<DWORD>((tag.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

inline size_t SystemUiLanguage() {
    ULONG count = 0, size = 0;
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &size) || size < 2) return 1;
    std::wstring tags(size, L'\0');
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, tags.data(), &size)) return 1;
    for (const wchar_t* tag = tags.c_str(); *tag;) {
        const std::wstring_view value(tag);
        const int index = LanguageIndex(value);
        if (index >= 0) return static_cast<size_t>(index);
        tag += value.size() + 1;
    }
    return 1;
}

inline size_t ResolveUiLanguage(bool useOverride = true) {
    wchar_t preference[LOCALE_NAME_MAX_LENGTH]{};
    if (useOverride) {
        const DWORD size = GetEnvironmentVariableW(L"HONOR_UI_LANGUAGE", preference, LOCALE_NAME_MAX_LENGTH);
        if (size && size < LOCALE_NAME_MAX_LENGTH) {
            if (std::wstring_view(preference) == L"system") return SystemUiLanguage();
            const int index = LanguageIndex(preference);
            if (index >= 0) return static_cast<size_t>(index);
        }
    }
    const int index = ReadLanguagePreference();
    return index >= 0 ? static_cast<size_t>(index) : SystemUiLanguage();
}

inline void SelectUiLanguage() { uiLanguage = ResolveUiLanguage(); }

inline UINT UiLanguageChangedMessage() {
    static const UINT message = RegisterWindowMessageW(L"HonorHardwareControl.UiLanguageChanged");
    return message;
}

struct Translation { const wchar_t* key; const wchar_t* text[10]; };
inline constexpr Translation translations[] = {
#include "UiLocaleData.inc"
};

inline const wchar_t* tr(const wchar_t* key) {
    if (ChineseUi() && key[0] != L'#') return key;
    for (const auto& entry : translations) {
        if (std::wstring_view(key) == entry.key) return entry.text[uiLanguage];
    }
    return key;
}
}

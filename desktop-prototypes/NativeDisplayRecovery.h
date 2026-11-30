#pragma once

#include "NativeDisplayControls.h"

namespace devices {

inline constexpr wchar_t panelPreferenceKey[] = L"Software\\HonorHardwareControl\\Display";
inline constexpr wchar_t panelPreferenceValue[] = L"PanelGamut";

struct PanelPreference {
    std::wstring panel, gamut;
};

inline bool SavePanelPreference(std::wstring_view panel, std::wstring_view gamut) {
    if (!panelLut::SupportsNativePresets(panel) || panel.size() >= 384 ||
        panel.find(L'|') != panel.npos ||
        (!panelLut::IsFactoryGamut(gamut) && panelLut::ReadingPeriod(gamut) < 0)) return false;
    const auto entry = std::wstring(panel) + L"|" + std::wstring(gamut);
    return RegSetKeyValueW(HKEY_CURRENT_USER, panelPreferenceKey, panelPreferenceValue, REG_SZ,
                          entry.c_str(), static_cast<DWORD>((entry.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

inline PanelPreference ReadPanelPreference() {
    wchar_t entry[512]{};
    DWORD bytes = sizeof(entry);
    if (RegGetValueW(HKEY_CURRENT_USER, panelPreferenceKey, panelPreferenceValue, RRF_RT_REG_SZ,
                     nullptr, entry, &bytes) != ERROR_SUCCESS) return {};
    const std::wstring_view saved(entry);
    const auto split = saved.find(L'|');
    if (split == saved.npos || !panelLut::SupportsNativePresets(saved.substr(0, split))) return {};
    const auto gamut = saved.substr(split + 1);
    if (!panelLut::IsFactoryGamut(gamut) && panelLut::ReadingPeriod(gamut) < 0) return {};
    return {std::wstring(saved.substr(0, split)), std::wstring(gamut)};
}

inline UINT PanelOutputChangedMessage() {
    static const UINT message = RegisterWindowMessageW(L"HonorControl-PanelReadingChanged");
    return message;
}

inline UINT PanelConfigurationChangedMessage() {
    static const UINT message = RegisterWindowMessageW(L"HonorControl-PanelConfigurationChanged");
    return message;
}

inline void NotifyPanelOutputChanged() {
    if (const auto message = PanelOutputChangedMessage()) PostMessageW(HWND_BROADCAST, message, 0, 0);
}

enum class ColorRecovery { unchanged, changed, retry };
inline constexpr UINT colorSettleChecks[]{1700, 4200};

// Called with the settings transaction mutex held. Only restore an identifiable reset.
inline ColorRecovery RecoverPanelGamut(const InternalDisplay& panel, bool& adopt) {
    if (!panelLut::SupportsNativePresets(panel.id) || PanelReadingScheduleActive()) return ColorRecovery::unchanged;
    const auto preference = ReadPanelPreference();
    if ((!preference.panel.empty() && preference.panel != panel.id) ||
        preference.gamut == panelLut::nativeGamut || (preference.panel.empty() && !adopt))
        return ColorRecovery::unchanged;
    panelLut::Reader driver;
    const auto target = panel.path.targetInfo.id;
    bool isDefault{};
    const auto live = driver.Read(target, &isDefault);
    if (live.empty() && !isDefault) return ColorRecovery::retry;
    if (preference.panel.empty()) {
        adopt = false;
        if (live.empty()) return ColorRecovery::unchanged;
        const int period = panelLut::IdentifyReading(live);
        const auto choice = period >= 0 ? std::wstring(panelLut::readingPeriods[period]) :
            panelLut::Identify(live, panelLut::HasBundledCalibration(panel.id)).label;
        if (!choice.empty()) SavePanelPreference(panel.id, choice);
        return ColorRecovery::unchanged;
    }
    if (!isDefault || !driver.HasSetter()) return ColorRecovery::unchanged;
    const int period = panelLut::ReadingPeriod(preference.gamut);
    const bool bundled = panelLut::HasBundledCalibration(panel.id);
    if (period < 0 && !bundled) return ColorRecovery::unchanged;
    const auto desired = period >= 0 ? panelLut::ReadingCube(period) :
        panelLut::NativeProfile(bundled).SamplesFor(preference.gamut);
    if (desired.empty()) return ColorRecovery::unchanged;
    if (driver.Write(target, desired) != 0 || !panelLut::Matches(driver.Read(target), desired))
        return ColorRecovery::retry;
    return ColorRecovery::changed;
}

}

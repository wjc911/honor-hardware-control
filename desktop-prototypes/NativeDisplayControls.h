#pragma once

#include <windows.h>
#include <algorithm>
#include <cstring>
#include <icm.h>
#include <magnification.h>
#include <memory>

#include "NativeDeviceState.h"
#include "NativePanelPresets.h"

#pragma comment(lib, "magnification.lib")

namespace devices {
class DesktopReadingMode {
public:
    DesktopReadingMode() : ready_(MagInitialize() != FALSE) {}
    ~DesktopReadingMode() { if (ready_) MagUninitialize(); }
    DesktopReadingMode(const DesktopReadingMode&) = delete;

    std::wstring Read() const {
        MAGCOLOREFFECT current{};
        if (!ready_ || !MagGetFullscreenColorEffect(&current)) return {};
        const auto normal = Transform(false);
        if (std::memcmp(&current, &normal, sizeof(current)) == 0) return L"off";
        const auto gray = Transform(true);
        if (std::memcmp(&current, &gray, sizeof(current)) == 0) return L"on";
        return L"unknown";
    }

    bool Write(bool enabled) const {
        if (!ready_) return false;
        auto matrix = Transform(enabled);
        return MagSetFullscreenColorEffect(&matrix) != FALSE;
    }

private:
    static MAGCOLOREFFECT Transform(bool gray) {
        MAGCOLOREFFECT matrix{};
        if (gray) {
            constexpr float weights[]{0.2126f, 0.7152f, 0.0722f};
            for (size_t input = 0; input < 3; ++input)
                std::fill_n(matrix.transform[input], 3, weights[input]);
        } else {
            for (size_t channel = 0; channel < 3; ++channel) matrix.transform[channel][channel] = 1;
        }
        matrix.transform[3][3] = matrix.transform[4][4] = 1;
        return matrix;
    }

    bool ready_{};
};

inline constexpr wchar_t readingReady[] = L"Local\\HonorControl-ReadingReady";
inline constexpr wchar_t readingStop[] = L"Local\\HonorControl-ReadingStop";
inline constexpr wchar_t readingFinished[] = L"Local\\HonorControl-ReadingFinished";
using ReadingHandle = std::unique_ptr<void, decltype(&CloseHandle)>;

inline bool OwnsDesktopReadingMode() {
    const ReadingHandle stop(OpenEventW(SYNCHRONIZE, FALSE, readingStop), CloseHandle);
    return stop && WaitForSingleObject(stop.get(), 0) == WAIT_TIMEOUT;
}

inline int HoldDesktopReadingMode() {
    const ReadingHandle owner(CreateMutexW(nullptr, FALSE, L"Local\\HonorControl-ReadingOwner"), CloseHandle);
    if (!owner || GetLastError() == ERROR_ALREADY_EXISTS) return 1;
    const ReadingHandle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, readingReady), CloseHandle);
    const ReadingHandle stop(CreateEventW(nullptr, TRUE, FALSE, readingStop), CloseHandle);
    const ReadingHandle finished(CreateEventW(nullptr, TRUE, FALSE, readingFinished), CloseHandle);
    if (!ready || !stop || !finished) return 2;
    {
        DesktopReadingMode desktop;
        if (desktop.Read() != L"off" || !desktop.Write(true) || desktop.Read() != L"on") return 3;
        SetEvent(ready.get());
        WaitForSingleObject(stop.get(), INFINITE);
        if (desktop.Read() == L"on") desktop.Write(false);
    }
    SetEvent(finished.get());
    return 0;
}

inline bool StartDisplayWorker(const wchar_t* arguments, const wchar_t* readyName, const wchar_t* stopName) {
    wchar_t module[32768]{};
    const auto size = GetModuleFileNameW(nullptr, module, static_cast<DWORD>(std::size(module)));
    if (!size || size >= std::size(module)) return false;
    const ReadingHandle ready(CreateEventW(nullptr, TRUE, FALSE, readyName), CloseHandle);
    if (!ready || !ResetEvent(ready.get())) return false;
    std::wstring command = L"\"" + std::wstring(module, size) + L"\" " + arguments;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(module, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child))
        return false;
    const ReadingHandle process(child.hProcess, CloseHandle), thread(child.hThread, CloseHandle);
    const HANDLE events[]{ready.get(), process.get()};
    if (WaitForMultipleObjects(2, events, FALSE, 2500) == WAIT_OBJECT_0) return true;
    const ReadingHandle stop(OpenEventW(EVENT_MODIFY_STATE, FALSE, stopName), CloseHandle);
    if (stop) SetEvent(stop.get());
    return false;
}

inline bool SetDesktopReadingMode(bool enabled) {
    if (!enabled) {
        const ReadingHandle stop(OpenEventW(EVENT_MODIFY_STATE, FALSE, readingStop), CloseHandle);
        const ReadingHandle finished(OpenEventW(SYNCHRONIZE, FALSE, readingFinished), CloseHandle);
        if (!stop || !finished) return DesktopReadingMode().Read() == L"off";
        return SetEvent(stop.get()) && WaitForSingleObject(finished.get(), 2500) == WAIT_OBJECT_0;
    }
    if (OwnsDesktopReadingMode()) return DesktopReadingMode().Read() == L"on";
    return StartDisplayWorker(L"--desktop-reading-worker", readingReady, readingStop);
}

inline constexpr wchar_t panelScheduleReady[] = L"Local\\HonorControl-PanelScheduleReady";
inline constexpr wchar_t panelScheduleStop[] = L"Local\\HonorControl-PanelScheduleStop";
inline constexpr wchar_t panelScheduleFinished[] = L"Local\\HonorControl-PanelScheduleFinished";

inline bool PanelReadingScheduleActive() {
    const ReadingHandle ready(OpenEventW(SYNCHRONIZE, FALSE, panelScheduleReady), CloseHandle);
    const ReadingHandle stop(OpenEventW(SYNCHRONIZE, FALSE, panelScheduleStop), CloseHandle);
    return ready && stop && WaitForSingleObject(ready.get(), 0) == WAIT_OBJECT_0 &&
        WaitForSingleObject(stop.get(), 0) == WAIT_TIMEOUT;
}

inline bool SetPanelReadingSchedule(bool enabled) {
    if (enabled == PanelReadingScheduleActive()) return true;
    if (enabled) return StartDisplayWorker(L"--panel-reading-worker", panelScheduleReady, panelScheduleStop);
    const ReadingHandle stop(OpenEventW(EVENT_MODIFY_STATE, FALSE, panelScheduleStop), CloseHandle);
    const ReadingHandle finished(OpenEventW(SYNCHRONIZE, FALSE, panelScheduleFinished), CloseHandle);
    return stop && finished && SetEvent(stop.get()) && WaitForSingleObject(finished.get(), 2500) == WAIT_OBJECT_0;
}

inline constexpr wchar_t dimmingReady[] = L"Local\\HonorControl-DimmingReady";
inline constexpr wchar_t dimmingStop[] = L"Local\\HonorControl-DimmingStop";
inline constexpr wchar_t dimmingFinished[] = L"Local\\HonorControl-DimmingFinished";

inline bool DynamicDimmingActive() {
    const ReadingHandle ready(OpenEventW(SYNCHRONIZE, FALSE, dimmingReady), CloseHandle);
    const ReadingHandle stop(OpenEventW(SYNCHRONIZE, FALSE, dimmingStop), CloseHandle);
    return ready && stop && WaitForSingleObject(ready.get(), 0) == WAIT_OBJECT_0 &&
        WaitForSingleObject(stop.get(), 0) == WAIT_TIMEOUT;
}

inline bool SetDynamicDimming(bool enabled) {
    if (enabled == DynamicDimmingActive()) return true;
    if (enabled) return StartDisplayWorker(L"--dynamic-dimming-worker", dimmingReady, dimmingStop);
    const ReadingHandle stop(OpenEventW(EVENT_MODIFY_STATE, FALSE, dimmingStop), CloseHandle);
    const ReadingHandle finished(OpenEventW(SYNCHRONIZE, FALSE, dimmingFinished), CloseHandle);
    return stop && finished && SetEvent(stop.get()) && WaitForSingleObject(finished.get(), 2500) == WAIT_OBJECT_0;
}

struct InternalDisplay {
    DISPLAYCONFIG_PATH_INFO path{};
    DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
    std::wstring id;

    bool Open() {
        constexpr UINT32 flags = QDC_ONLY_ACTIVE_PATHS | QDC_VIRTUAL_REFRESH_RATE_AWARE;
        for (int attempt = 0; attempt < 2; ++attempt) {
            UINT32 pathCount{}, modeCount{};
            if (GetDisplayConfigBufferSizes(flags, &pathCount, &modeCount) != ERROR_SUCCESS) return false;
            std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
            std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
            const auto result = QueryDisplayConfig(flags, &pathCount, paths.data(), &modeCount, modes.data(), nullptr);
            if (result == ERROR_INSUFFICIENT_BUFFER) continue;
            if (result != ERROR_SUCCESS) return false;
            id.clear();
            for (UINT32 i = 0; i < pathCount; ++i) {
                const auto& candidate = paths[i];
                const auto technology = candidate.targetInfo.outputTechnology;
                if (technology != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL &&
                    technology != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED &&
                    technology != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS &&
                    technology != DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED) continue;
                if (!id.empty()) return false;
                DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
                target.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(target),
                                 candidate.targetInfo.adapterId, candidate.targetInfo.id};
                if (DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS || !*target.monitorDevicePath)
                    return false;
                source = {};
                source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source),
                                 candidate.sourceInfo.adapterId, candidate.sourceInfo.id};
                if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) return false;
                id = target.monitorDevicePath;
                path = candidate;
            }
            return !id.empty();
        }
        return false;
    }

    bool CurrentMode(DEVMODEW& mode) const {
        mode = {};
        mode.dmSize = sizeof(mode);
        return EnumDisplaySettingsExW(source.viewGdiDeviceName, ENUM_CURRENT_SETTINGS, &mode, 0) &&
               (mode.dmFields & DM_DISPLAYFREQUENCY) && mode.dmDisplayFrequency > 1;
    }

    bool LocateMode(DWORD hz, DEVMODEW& result) const {
        if (path.flags & DISPLAYCONFIG_PATH_BOOST_REFRESH_RATE) return false;
        DEVMODEW current{};
        if (!CurrentMode(current)) return false;
        for (DWORD index = 0;; ++index) {
            DEVMODEW candidate{};
            candidate.dmSize = sizeof(candidate);
            if (!EnumDisplaySettingsExW(source.viewGdiDeviceName, index, &candidate, 0)) break;
            if (candidate.dmDisplayFrequency != hz || candidate.dmPelsWidth != current.dmPelsWidth ||
                candidate.dmPelsHeight != current.dmPelsHeight || candidate.dmBitsPerPel != current.dmBitsPerPel ||
                candidate.dmDisplayOrientation != current.dmDisplayOrientation || candidate.dmDisplayFlags != current.dmDisplayFlags)
                continue;
            result = current;
            result.dmFields = DM_DISPLAYFREQUENCY | DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFLAGS;
            result.dmDisplayFrequency = hz;
            return true;
        }
        return false;
    }

    bool QueryAdvancedColor(DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2& color) const {
        color = {};
        color.header = {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO_2, sizeof(color),
                        path.targetInfo.adapterId, path.targetInfo.id};
        return DisplayConfigGetDeviceInfo(&color.header) == ERROR_SUCCESS;
    }

    bool IsSdr() const {
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2 color{};
        return QueryAdvancedColor(color) && color.activeColorMode == DISPLAYCONFIG_ADVANCED_COLOR_MODE_SDR;
    }

    std::wstring Hdr(std::wstring* restriction = nullptr) const {
        if (restriction) restriction->clear();
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2 color{};
        if (!QueryAdvancedColor(color)) {
            if (restriction) *restriction = L"query";
            return {};
        }
        if (color.advancedColorLimitedByPolicy) {
            if (restriction) {
                SYSTEM_POWER_STATUS power{};
                const bool onBattery = color.highDynamicRangeSupported &&
                    GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
                *restriction = onBattery ? L"battery" : L"policy";
            }
            return L"unsupported";
        }
        if (!color.highDynamicRangeSupported) {
            if (restriction) *restriction = L"display";
            return L"unsupported";
        }
        return color.highDynamicRangeUserEnabled ? L"on" : L"off";
    }

    bool SetHdr(bool enabled) const {
        DISPLAYCONFIG_SET_HDR_STATE setting{};
        setting.header = {DISPLAYCONFIG_DEVICE_INFO_SET_HDR_STATE, sizeof(setting),
                          path.targetInfo.adapterId, path.targetInfo.id};
        setting.enableHdr = enabled;
        return DisplayConfigSetDeviceInfo(&setting.header) == ERROR_SUCCESS;
    }

    std::wstring Refresh() const {
        DEVMODEW current{};
        if (!CurrentMode(current)) return {};
        const auto frequency = path.targetInfo.refreshRate;
        if (!frequency.Denominator) return {};
        const auto hz = std::lround(static_cast<double>(frequency.Numerator) / frequency.Denominator);
        return hz == current.dmDisplayFrequency ? std::to_wstring(hz) : std::wstring{};
    }

    bool SetRefresh(DWORD hz) const {
        DEVMODEW mode{};
        return LocateMode(hz, mode) &&
               ChangeDisplaySettingsExW(source.viewGdiDeviceName, &mode, nullptr, CDS_TEST, nullptr) == DISP_CHANGE_SUCCESSFUL &&
               ChangeDisplaySettingsExW(source.viewGdiDeviceName, &mode, nullptr, 0, nullptr) == DISP_CHANGE_SUCCESSFUL;
    }

    HDC DeviceContext() const { return CreateDCW(L"DISPLAY", source.viewGdiDeviceName, nullptr, nullptr); }
};

class ColorProfiles {
public:
    explicit ColorProfiles(const InternalDisplay& display) :
        adapter_(display.path.targetInfo.adapterId), source_(display.path.sourceInfo.id),
        subtype_(display.Hdr() == L"on" ? CPST_EXTENDED_DISPLAY_COLOR_MODE : CPST_STANDARD_DISPLAY_COLOR_MODE) {
        library_ = LoadLibraryExW(L"mscms.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library_) return;
        const auto readScope = Export<decltype(&ColorProfileGetDisplayUserScope)>("ColorProfileGetDisplayUserScope");
        get_ = Export<decltype(get_)>("ColorProfileGetDisplayDefault");
        list_ = Export<decltype(list_)>("ColorProfileGetDisplayList");
        set_ = Export<decltype(set_)>("ColorProfileSetDisplayDefaultAssociation");
        known_ = readScope && get_ && list_ && set_ && SUCCEEDED(readScope(adapter_, source_, &scope_));
    }
    ~ColorProfiles() { if (library_) FreeLibrary(library_); }
    ColorProfiles(const ColorProfiles&) = delete;

    bool NeedsAdmin() const { return known_ && scope_ == WCS_PROFILE_MANAGEMENT_SCOPE_SYSTEM_WIDE; }

    std::wstring Scope() const {
        return known_ ? std::to_wstring(scope_) + L":" + std::to_wstring(subtype_) : L"";
    }

    std::wstring Read() const {
        if (!known_) return {};
        LPWSTR name{};
        const auto status = get_(scope_, adapter_, source_, CPT_ICC, subtype_, &name);
        const std::wstring result = SUCCEEDED(status) && name ? Name(name) : L"";
        LocalFree(name);
        return result;
    }

    std::vector<std::wstring> Choices() const {
        LPWSTR* entries{};
        DWORD count{};
        std::vector<std::wstring> choices;
        if (known_ && SUCCEEDED(list_(scope_, adapter_, source_, &entries, &count)) && entries) {
            for (DWORD i = 0; i < count; ++i) if (entries[i]) {
                auto name = Name(entries[i]);
                if (!name.empty() && name.find_first_of(L"\r\n") == name.npos) choices.push_back(std::move(name));
            }
        }
        LocalFree(entries);
        std::sort(choices.begin(), choices.end());
        choices.erase(std::unique(choices.begin(), choices.end()), choices.end());
        return choices;
    }

    bool Write(const std::wstring& name) const {
        const auto available = Choices();
        return std::find(available.begin(), available.end(), name) != available.end() &&
               SUCCEEDED(set_(scope_, name.c_str(), CPT_ICC, subtype_, adapter_, source_));
    }

    static std::wstring Name(std::wstring_view path) {
        return std::wstring(path.substr(path.find_last_of(L"\\/") + 1));
    }

private:
    template<class Fn> Fn Export(const char* name) const {
        return reinterpret_cast<Fn>(GetProcAddress(library_, name));
    }
    HMODULE library_{};
    decltype(&ColorProfileGetDisplayDefault) get_{};
    decltype(&ColorProfileGetDisplayList) list_{};
    decltype(&ColorProfileSetDisplayDefaultAssociation) set_{};
    LUID adapter_{};
    UINT32 source_{};
    COLORPROFILESUBTYPE subtype_{};
    WCS_PROFILE_MANAGEMENT_SCOPE scope_{};
    bool known_{};
};

class DisplayGamma {
    using Ramp = std::array<WORD, 768>;
    struct Store {
        wchar_t panel[128]{};
        Ramp baseline{};
        wchar_t mode[8]{};
    };

public:
    static bool Valid(std::wstring_view mode) {
        return mode == L"normal" || mode == L"warm" || mode == L"cool" || mode == L"eye";
    }

    std::wstring Read(const InternalDisplay& display) const {
        if (!display.IsSdr()) return L"unsupported";
        const auto dc = display.DeviceContext();
        if (!dc) return {};
        Ramp active{}, base{};
        const bool read = GetDeviceGammaRamp(dc, active.data()) && Load(display, dc, active, base);
        DeleteDC(dc);
        return read ? Identify(active, base) : L"unknown";
    }

    bool Write(const InternalDisplay& display, std::wstring_view mode) const {
        if (!Valid(mode) || !display.IsSdr() || display.id.size() >= std::size(Store{}.panel)) return false;
        const auto dc = display.DeviceContext();
        if (!dc) return false;
        Ramp active{}, base{}, observed{};
        bool success = false;
        if (GetDeviceGammaRamp(dc, active.data()) && Load(display, dc, active, base) && Valid(Identify(active, base))) {
            auto target = Transform(base, mode);
            if (SetDeviceGammaRamp(dc, target.data()) && GetDeviceGammaRamp(dc, observed.data()) && target == observed) {
                if (mode == L"normal") {
                    const auto status = RegDeleteKeyValueW(HKEY_CURRENT_USER, key_, L"Baseline");
                    success = status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
                } else {
                    Store store{};
                    wcscpy_s(store.panel, display.id.c_str());
                    store.baseline = base;
                    success = Save(store, mode);
                }
            }
            if (!success) SetDeviceGammaRamp(dc, active.data());
        }
        DeleteDC(dc);
        return success;
    }

    bool Recover(const InternalDisplay& display, bool& changed) const {
        Store store{};
        if (!display.IsSdr() || LoadStore(display, store) != ERROR_SUCCESS) return true;
        const std::wstring_view saved(store.mode);
        if (!saved.empty() && (!Valid(saved) || saved == L"normal")) return true;
        const auto dc = display.DeviceContext();
        if (!dc) return false;
        Ramp current{};
        const bool read = GetDeviceGammaRamp(dc, current.data()) != FALSE;
        DeleteDC(dc);
        if (!read) return false;
        if (saved.empty()) {
            const auto currentMode = Identify(current, store.baseline);
            return !Valid(currentMode) || currentMode == L"normal" || Save(store, currentMode);
        }
        // Windows returned to the baseline we saved. Leave all other curves alone.
        if (current != store.baseline) return true;
        changed = Write(display, saved);
        return changed;
    }

private:
    inline static constexpr wchar_t key_[] = L"Software\\HonorHardwareControl\\DisplayGammaUi";

    static bool Save(Store& store, std::wstring_view mode) {
        std::copy(mode.begin(), mode.end(), store.mode);
        store.mode[mode.size()] = L'\0';
        return RegSetKeyValueW(HKEY_CURRENT_USER, key_, L"Baseline", REG_BINARY,
                              &store, sizeof(store)) == ERROR_SUCCESS;
    }

    static LSTATUS LoadStore(const InternalDisplay& display, Store& store) {
        DWORD size = sizeof(store);
        const auto status = RegGetValueW(HKEY_CURRENT_USER, key_, L"Baseline", RRF_RT_REG_BINARY,
                                         nullptr, &store, &size);
        if (status == ERROR_SUCCESS &&
            ((size != sizeof(store) && size != offsetof(Store, mode)) ||
             store.panel[std::size(store.panel) - 1] || display.id != store.panel ||
             store.mode[std::size(store.mode) - 1])) return ERROR_INVALID_DATA;
        return status;
    }

    static bool Load(const InternalDisplay& display, HDC dc, const Ramp& active, Ramp& base) {
        Store store{};
        const auto status = LoadStore(display, store);
        if (status == ERROR_SUCCESS) {
            base = store.baseline;
            return true;
        }
        if (status != ERROR_FILE_NOT_FOUND && status != ERROR_PATH_NOT_FOUND) return false;
        Values legacy;
        ReadIndependentGamma(legacy, dc);
        const auto entry = legacy.find(L"appearance");
        if (entry == legacy.end() || (entry->second != L"noGammaBaseline" && entry->second != L"normal")) return false;
        base = active;
        return true;
    }

    static Ramp Transform(Ramp ramp, std::wstring_view mode) {
        if (mode == L"normal") return ramp;
        const double green = mode == L"warm" ? 0.92 : mode == L"cool" ? 1.05 : 1.0;
        const double blue = mode == L"cool" ? 1.0 : 0.75;
        for (size_t i = 256; i < ramp.size(); ++i)
            ramp[i] = static_cast<WORD>(std::fmin(65535, std::nearbyint(ramp[i] * (i < 512 ? green : blue))));
        return ramp;
    }

    static std::wstring Identify(const Ramp& active, const Ramp& base) {
        for (const auto* mode : {L"normal", L"warm", L"eye", L"cool"})
            if (Transform(base, mode) == active) return mode;
        return L"unknown";
    }
};

inline void ReadDisplay(Values& values) {
    values[L"panelReadingAuto"] = PanelReadingScheduleActive() ? L"on" : L"off";
    values[L"panelDimming"] = DynamicDimmingActive() ? L"on" : L"off";
    values[L"grayReading"] = DesktopReadingMode().Read();
    values[L"grayReadingOwned"] = OwnsDesktopReadingMode() ? L"1" : L"0";
    InternalDisplay display;
    if (!display.Open()) {
        values[L"hdrRestriction"] = L"noDisplay";
        return;
    }
    values[L"displayId"] = display.id;
    values[L"refresh"] = display.Refresh();
    values[L"hdr"] = display.Hdr(&values[L"hdrRestriction"]);
    const bool sdr = display.IsSdr();
    if (values[L"hdrRestriction"] != L"query") values[L"displaySdr"] = sdr ? L"1" : L"0";
    const bool characterizedPanel = panelLut::SupportsNativePresets(display.id);
    if (characterizedPanel) values[L"panelPresetsSupported"] = L"1";
    if (sdr && IsCharacterizedHonor()) {
        if (characterizedPanel) values[L"panelDimmingCanSet"] = L"1";
        const auto target = display.path.targetInfo.id;
        panelLut::Reader driver;
        const bool bundled = panelLut::HasBundledCalibration(display.id);
        bool factoryDefault{};
        const auto cube = driver.Read(target, characterizedPanel ? &factoryDefault : nullptr);
        const auto factory = factoryDefault ? panelLut::NativeProfile(bundled) : panelLut::Identify(cube, bundled);
        values[L"gamut"] = factory.label;
        if (driver.HasSetter() && factory.Available()) {
            if (characterizedPanel && panelLut::NativeProfile(bundled).Available())
                values[L"gamutChoices"] = std::wstring(panelLut::nativeGamut) + L"\n";
            for (const auto mode : panelLut::factoryGamutModes) {
                if (!factory.SamplesFor(mode).empty())
                    values[L"gamutChoices"] += std::wstring(mode) + L"\n";
            }
            if (std::count(values[L"gamutChoices"].begin(), values[L"gamutChoices"].end(), L'\n') > 1)
                values[L"gamutCanSet"] = L"1";
        }
        if (characterizedPanel) {
            const auto curve = driver.ReadRgbCurve(target);
            panelLut::CurveMode mode;
            if (panelLut::IdentifyCurve(curve, mode)) {
                values[L"panelEye"] = mode.eye ? L"on" : L"off";
                if (mode.eye) values[L"panelEyeStrength"] = std::to_wstring(mode.eyePosition);
                values[L"panelTemperature"] = panelLut::TemperatureName(mode.temperature);
                if (driver.HasSetter()) values[L"panelCurveCanSet"] = L"1";
            }
            std::array<double, 3> rgb{};
            if (panelLut::IdentifyTint(curve, rgb)) {
                values[L"panelTintExact"] = panelLut::EncodeTint(rgb);
                if (values[L"panelTemperature"].empty()) values[L"panelTemperature"] = L"custom";
                for (size_t i = 0; i < rgb.size(); ++i)
                    values[std::wstring(panelLut::tintKeys[i])] = panelLut::TintValue(rgb[i]);
                if (driver.HasSetter()) values[L"panelTintCanSet"] = L"1";
            }
            const bool readingBase = panelLut::Matches(cube, panelLut::ReadingBase());
            const int period = factory.label.empty() && !readingBase ? panelLut::IdentifyReading(cube) : -1;
            if (period >= 0) {
                values[L"gamut"] = L"readingGamut";
                values[L"panelReading"] = panelLut::readingPeriods[period];
            } else if (readingBase || !factory.label.empty()) {
                values[L"panelReading"] = L"off";
            }
            if (driver.HasSetter() && (period >= 0 || readingBase)) values[L"panelReadingCanSet"] = L"1";
        }
    }
    for (const DWORD hz : {60UL, 120UL}) {
        DEVMODEW mode{};
        if (display.LocateMode(hz, mode)) values[L"refreshChoices"] += std::to_wstring(hz) + L"\n";
    }
    if (display.path.flags & DISPLAYCONFIG_PATH_BOOST_REFRESH_RATE) values[L"refresh"] = L"dynamicRefresh";
    const ColorProfiles profiles(display);
    values[L"icc"] = profiles.Read();
    if (!values[L"icc"].empty()) values[L"iccVerified"] = L"1";
    values[L"iccScope"] = profiles.Scope();
    values[L"iccAdmin"] = profiles.NeedsAdmin() ? L"1" : L"0";
    for (const auto& name : profiles.Choices()) values[L"iccChoices"] += name + L"\n";
    if (values[L"icc"].empty()) if (const auto dc = display.DeviceContext()) {
        wchar_t profile[MAX_PATH]{};
        DWORD length = MAX_PATH;
        if (GetICMProfileW(dc, &length, profile)) values[L"icc"] = ColorProfiles::Name(profile);
        DeleteDC(dc);
    }
    values[L"appearance"] = DisplayGamma().Read(display);
}
}

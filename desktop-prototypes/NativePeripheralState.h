#pragma once

#include <windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>
extern "C" {
#include <hidsdi.h>
}

#include "NativeFirmwareState.h"

#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "hid.lib")

namespace devices {
inline std::wstring RegistryString(HKEY root, const wchar_t* key, const wchar_t* name) {
    wchar_t value[256]{};
    DWORD size = sizeof(value);
    return RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS ? value : L"";
}

inline std::wstring FindEdgeReportDevice(USHORT& featureLength) {
    GUID hidGuid{};
    HidD_GetHidGuid(&hidGuid);
    const auto collection = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr, DIGCF_DEVICEINTERFACE | DIGCF_PRESENT);
    if (collection == INVALID_HANDLE_VALUE) return {};
    std::wstring found;
    for (DWORD index = 0;; ++index) {
        SP_DEVICE_INTERFACE_DATA data{sizeof(data)};
        if (!SetupDiEnumDeviceInterfaces(collection, nullptr, &hidGuid, index, &data)) break;
        DWORD size{};
        SetupDiGetDeviceInterfaceDetailW(collection, &data, nullptr, 0, &size, nullptr);
        if (size < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) || size > 32768) continue;
        std::vector<BYTE> buffer(size);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());
        detail->cbSize = sizeof(*detail);
        if (!SetupDiGetDeviceInterfaceDetailW(collection, &data, detail, size, nullptr, nullptr)) continue;
        std::wstring path(detail->DevicePath);
        CharLowerBuffW(path.data(), static_cast<DWORD>(path.size()));
        if (path.find(L"tops0102&col05") == std::wstring::npos &&
            path.find(L"vid_35cc&pid_0104") == std::wstring::npos) continue;
        HANDLE device = CreateFileW(detail->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, 0, nullptr);
        if (device == INVALID_HANDLE_VALUE) continue;
        PHIDP_PREPARSED_DATA preparsed{};
        HIDD_ATTRIBUTES attributes{sizeof(attributes)};
        if (HidD_GetAttributes(device, &attributes) && attributes.VendorID == 0x35cc &&
            attributes.ProductID == 0x0104 && HidD_GetPreparsedData(device, &preparsed)) {
            HIDP_CAPS caps{};
            if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS && caps.UsagePage == 0xFF00 &&
                caps.Usage == 1 && caps.InputReportByteLength == 9 && caps.OutputReportByteLength == 9) {
                if (!found.empty()) {
                    found.clear();
                    HidD_FreePreparsedData(preparsed);
                    CloseHandle(device);
                    break;
                }
                found = detail->DevicePath;
                featureLength = caps.FeatureReportByteLength;
            }
            HidD_FreePreparsedData(preparsed);
        }
        CloseHandle(device);
    }
    SetupDiDestroyDeviceInfoList(collection);
    return found;
}

inline constexpr wchar_t touchpadPreferencesKey[] = L"Software\\HonorHardwareControl\\Touchpad";

struct TouchpadPreference {
    const wchar_t* key;
    const wchar_t* registryName;
    BYTE command;
    BYTE maximum;
};

inline constexpr TouchpadPreference touchpadPreferences[]{
    {L"touchpadHaptics", L"Haptics", 0x02, 2},
    {L"touchpadBrightnessEdge", L"BrightnessEdge", 0x07, 1},
    {L"touchpadVolumeEdge", L"VolumeEdge", 0x08, 1},
    {L"touchpadControlCenterEdge", L"ControlCenterEdge", 0x09, 1},
    {L"touchpadWindowEdge", L"WindowEdge", 0x0A, 1},
};

inline const TouchpadPreference* FindTouchpadPreference(std::wstring_view key) {
    for (const auto& entry : touchpadPreferences) if (key == entry.key) return &entry;
    return nullptr;
}

inline int TouchpadPreferenceValue(const TouchpadPreference& entry, std::wstring_view value) {
    if (entry.maximum == 1) return value == L"on" ? 1 : value == L"off" ? 0 : -1;
    return value.size() == 1 && value.front() >= L'0' && value.front() <= L'2' ? value.front() - L'0' : -1;
}

inline std::wstring ReadTouchpadPreference(const TouchpadPreference& entry) {
    DWORD value{}, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, touchpadPreferencesKey, entry.registryName, RRF_RT_REG_DWORD,
                     nullptr, &value, &size) != ERROR_SUCCESS || value > entry.maximum) return {};
    if (entry.maximum == 1) return value ? L"on" : L"off";
    return std::to_wstring(value);
}

inline std::wstring TouchpadPreferenceDevice() {
    if (!IsCharacterizedHonor()) return {};
    USHORT featureLength{};
    auto path = FindEdgeReportDevice(featureLength);
    return featureLength ? std::wstring{} : path;
}

inline bool SendTouchpadPreference(const std::wstring& path, const TouchpadPreference& entry, BYTE value) {
    const auto device = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (device == INVALID_HANDLE_VALUE) return false;
    OVERLAPPED operation{};
    operation.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    BYTE report[9]{0x0E, entry.command, value};
    DWORD written{};
    bool ok = operation.hEvent && WriteFile(device, report, sizeof(report), &written, &operation);
    if (operation.hEvent && !ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(operation.hEvent, 750) == WAIT_OBJECT_0)
            ok = GetOverlappedResult(device, &operation, &written, FALSE) != FALSE;
        else {
            CancelIoEx(device, &operation);
            GetOverlappedResult(device, &operation, &written, TRUE);
        }
    }
    if (operation.hEvent) CloseHandle(operation.hEvent);
    CloseHandle(device);
    return ok && written == sizeof(report);
}

inline bool WriteTouchpadPreference(const std::wstring& path, const TouchpadPreference& entry,
                                    std::wstring_view choice, bool& sent) {
    const int value = TouchpadPreferenceValue(entry, choice);
    if (value < 0) return false;
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, touchpadPreferencesKey, 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    const DWORD raw = static_cast<DWORD>(value);
    sent = SendTouchpadPreference(path, entry, static_cast<BYTE>(raw));
    const bool saved = sent && RegSetValueExW(key, entry.registryName, 0, REG_DWORD,
        reinterpret_cast<const BYTE*>(&raw), sizeof(raw)) == ERROR_SUCCESS;
    RegCloseKey(key);
    return saved;
}

inline bool ReapplyTouchpadPreferences(const Values& values) {
    const auto path = values.find(L"touchpadPreferenceDevice");
    if (path == values.end() || path->second.empty()) return true;
    const auto master = values.find(L"touchpad");
    if (master != values.end() && master->second == L"off") return true;
    bool ok = true;
    for (const auto& entry : touchpadPreferences) {
        const int value = TouchpadPreferenceValue(entry, ReadTouchpadPreference(entry));
        if (value >= 0) ok = SendTouchpadPreference(path->second, entry, static_cast<BYTE>(value)) && ok;
    }
    return ok;
}

inline void ReadTouchpadPreferences(Values& values) {
    const auto path = TouchpadPreferenceDevice();
    if (!path.empty()) {
        values[L"edges"] = L"hidNoReadback";
        values[L"touchpadPreferenceDevice"] = path;
    }
    for (const auto& entry : touchpadPreferences) values[entry.key] = ReadTouchpadPreference(entry);
}

inline int ObserveEdgeReports(HANDLE stop, DWORD milliseconds) {
    USHORT featureLength{};
    const auto path = FindEdgeReportDevice(featureLength);
    if (path.empty()) return -1;
    const auto device = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (device == INVALID_HANDLE_VALUE) return -1;
    const auto event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const HANDLE events[]{stop, event};
    const auto deadline = GetTickCount64() + milliseconds;
    int seen = event ? 0 : -1;
    while (seen >= 0 && seen != 3 && GetTickCount64() < deadline && WaitForSingleObject(stop, 0) == WAIT_TIMEOUT) {
        BYTE report[9]{};
        OVERLAPPED operation{};
        operation.hEvent = event;
        ResetEvent(event);
        DWORD received{};
        if (!ReadFile(device, report, sizeof(report), &received, &operation)) {
            if (GetLastError() != ERROR_IO_PENDING) { seen = -1; break; }
            const auto now = GetTickCount64();
            if (WaitForMultipleObjects(2, events, FALSE, now < deadline ? static_cast<DWORD>(deadline - now) : 0) !=
                WAIT_OBJECT_0 + 1) {
                CancelIoEx(device, &operation);
                GetOverlappedResult(device, &operation, &received, TRUE);
                break;
            }
            if (!GetOverlappedResult(device, &operation, &received, FALSE)) { seen = -1; break; }
        }
        if (received != sizeof(report) || report[0] != 0x0E || (report[2] != 1 && report[2] != 2)) continue;
        if (report[1] == 0x03) seen |= 1;
        if (report[1] == 0x04) seen |= 2;
    }
    if (event) CloseHandle(event);
    CloseHandle(device);
    return seen;
}

inline constexpr wchar_t cameraConsent[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\webcam";
inline constexpr wchar_t honorCameraConfig[] = L"SOFTWARE\\HONOR\\ASvidDMFT\\Settings";

inline std::wstring CameraConsentPath(std::wstring_view key) {
    return key == L"cameraDesktop" ? std::wstring(cameraConsent) + L"\\NonPackaged" : cameraConsent;
}

inline std::wstring ReadCameraConsent(std::wstring_view key) {
    if (key == L"honorCamera") {
        DWORD raw{}, size = sizeof(raw);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, honorCameraConfig, L"CameraStatus", RRF_RT_REG_DWORD,
                         nullptr, &raw, &size) != ERROR_SUCCESS || raw > 1) return {};
        return raw ? L"on" : L"off";
    }
    const auto permission = RegistryString(HKEY_CURRENT_USER, CameraConsentPath(key).c_str(), L"Value");
    if (_wcsicmp(permission.c_str(), L"Allow") == 0) return L"on";
    if (_wcsicmp(permission.c_str(), L"Deny") == 0) return L"off";
    return {};
}

inline bool WriteCameraConsent(std::wstring_view key, bool enabled) {
    HKEY owner{}, root = HKEY_CURRENT_USER;
    auto path = CameraConsentPath(key);
    if (key == L"honorCamera") { root = HKEY_LOCAL_MACHINE; path = honorCameraConfig; }
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_SET_VALUE, &owner) != ERROR_SUCCESS) return false;
    DWORD raw = enabled ? 1 : 0;
    const std::wstring consent = enabled ? L"Allow" : L"Deny";
    const auto status = key == L"honorCamera" ?
        RegSetValueExW(owner, L"CameraStatus", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&raw), sizeof(raw)) :
        RegSetValueExW(owner, L"Value", 0, REG_SZ, reinterpret_cast<const BYTE*>(consent.c_str()),
                       static_cast<DWORD>((consent.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(owner);
    return status == ERROR_SUCCESS;
}

inline std::wstring BuiltInState(DEVINST device) {
    ULONG status{}, problem{};
    if (CM_Get_DevNode_Status(&status, &problem, device, 0) != CR_SUCCESS) return L"unknown";
    if (problem == CM_PROB_DISABLED) return L"off";
    if (problem != 0) return L"PnP " + std::to_wstring(problem);
    return (status & DN_STARTED) ? L"on" : L"unknown";
}

inline void ReadBuiltInDevices(Values& values) {
    if (!IsCharacterizedHonor()) return;
    const auto devices = SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (devices == INVALID_HANDLE_VALUE) return;
    constexpr struct { const wchar_t* key; std::wstring_view prefix; } builtIn[] = {
        {L"cameraDevice", L"USB\\VID_3277&PID_00A8&MI_00\\"},
        {L"screenTouch", L"HID\\FTSC1000&COL01\\"}
    };
    bool complete = false;
    for (DWORD index = 0;; ++index) {
        SP_DEVINFO_DATA info{sizeof(info)};
        if (!SetupDiEnumDeviceInfo(devices, index, &info)) {
            complete = GetLastError() == ERROR_NO_MORE_ITEMS;
            break;
        }
        wchar_t id[MAX_DEVICE_ID_LEN]{};
        if (!SetupDiGetDeviceInstanceIdW(devices, &info, id, MAX_DEVICE_ID_LEN, nullptr)) continue;
        for (const auto& spec : builtIn) {
            if (CompareStringOrdinal(id, static_cast<int>(spec.prefix.size()), spec.prefix.data(),
                static_cast<int>(spec.prefix.size()), TRUE) != CSTR_EQUAL) continue;
            auto& identity = values[std::wstring(spec.key) + L"Id"];
            if (values.count(spec.key)) {
                values[spec.key] = L"unknown";
                identity.clear();
                continue;
            }
            identity = id;
            values[spec.key] = BuiltInState(info.DevInst);
        }
    }
    SetupDiDestroyDeviceInfoList(devices);
    if (complete) for (const auto& spec : builtIn)
        if (!values.count(spec.key)) values[spec.key] = L"notPresent";
}

inline CONFIGRET WriteBuiltInDevice(std::wstring id, bool enabled) {
    DEVINST device{};
    const auto located = CM_Locate_DevNodeW(&device, id.data(), CM_LOCATE_DEVNODE_NORMAL);
    if (located != CR_SUCCESS) return located;
    return enabled ? CM_Enable_DevNode(device, 0) :
                     CM_Disable_DevNode(device, CM_DISABLE_PERSIST | CM_DISABLE_UI_NOT_OK);
}

inline bool IsCameraPreference(std::wstring_view key) {
    return key == L"camera" || key == L"cameraDesktop" || key == L"honorCamera";
}

inline void ReadCameraPreferences(Values& values) {
    for (const auto* key : {L"camera", L"cameraDesktop", L"honorCamera"})
        values[key] = ReadCameraConsent(key);
}

inline void ReadPeripherals(Values& values) {
    ReadCameraPreferences(values);
    ReadBuiltInDevices(values);
    if (IsCharacterizedHonor()) ReadTouchpadPreferences(values);
}

inline void ReadSavedDisplayChoices(Values& values) {
    constexpr wchar_t key[] = L"SOFTWARE\\HONOR\\PCManager\\LCDEnhancement";
    for (const auto& [field, item] : {
             std::pair{L"savedEye", L"EyeProtectSwitch"}, std::pair{L"savedEbook", L"EBookSwitch"}}) {
        const auto selected = RegistryString(HKEY_LOCAL_MACHINE, key, item);
        if (selected == L"0") values[field] = L"off";
        if (selected == L"1") values[field] = L"on";
    }
    const auto gamut = RegistryString(HKEY_LOCAL_MACHINE, key, L"ColorMode");
    if (gamut == L"Native") values[L"savedGamut"] = L"Native";
    else if (gamut == L"0") values[L"savedGamut"] = L"sRGB";
    else if (gamut == L"1") values[L"savedGamut"] = L"Photo P3-D65";
    else if (!gamut.empty() && gamut.size() <= 2 && gamut.find_first_not_of(L"0123456789") == std::wstring::npos)
        values[L"savedGamut"] = L"ID " + gamut;
    const auto temperature = RegistryString(HKEY_LOCAL_MACHINE, key, L"ColorTemperatureMode");
    if (temperature == L"0") values[L"savedTemperature"] = L"normal";
    else if (temperature == L"2") values[L"savedTemperature"] = L"warm";
    else if (!temperature.empty() && temperature.size() == 1 && temperature[0] >= L'0' && temperature[0] <= L'9')
        values[L"savedTemperature"] = L"ID " + temperature;
}
}

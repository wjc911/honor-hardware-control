#pragma once

#include <windows.h>
#include <powrprof.h>
#include <wbemidl.h>
#include <wrl/client.h>
#include <wincrypt.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "powrprof.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "crypt32.lib")

namespace devices {
inline constexpr GUID brightnessNotice{0x8ffee2c6, 0x2d01, 0x46be, {0xad,0xb9,0x39,0x8a,0xdd,0xc5,0xb4,0xff}};
inline constexpr GUID sessionDisplayNotice{0x2b84c20e, 0xad23, 0x4ddf, {0x93,0xdb,0x05,0xff,0xbd,0x7e,0xfc,0xa5}};
inline constexpr GUID planNotice{0x31f9f286, 0x5084, 0x42fe, {0xb7,0x20,0x2b,0x02,0x64,0x99,0x37,0x63}};
inline constexpr GUID sourceNotice{0x5d3e9a59, 0xe9d5, 0x4b00, {0xa6,0xbd,0xff,0x34,0xff,0x51,0x65,0x48}};
inline constexpr GUID processor{0x54533251, 0x82be, 0x4824, {0x96,0xc1,0x47,0xb6,0x0b,0x74,0x0d,0x00}};
inline constexpr GUID display{0x7516b95f, 0xf776, 0x4464, {0x8c,0x53,0x06,0x16,0x7f,0x40,0xcc,0x99}};
inline constexpr WPARAM brightnessWatchReady = 101;
inline constexpr WPARAM brightnessWatchEnded = 102;

inline bool IsCharacterizedHonor() {
    constexpr wchar_t key[] = L"HARDWARE\\DESCRIPTION\\System\\BIOS";
    wchar_t product[40]{}, sku[40]{};
    DWORD size = sizeof(product);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"SystemProductName", RRF_RT_REG_SZ, nullptr, product, &size)
        != ERROR_SUCCESS) return false;
    size = sizeof(sku);
    return RegGetValueW(HKEY_LOCAL_MACHINE, key, L"SystemSKU", RRF_RT_REG_SZ, nullptr, sku, &size)
        == ERROR_SUCCESS && std::wstring_view(product) == L"MRB-XXX" && std::wstring_view(sku) == L"C233";
}

class WriteLock {
public:
    explicit WriteLock(const wchar_t* name) : handle_(CreateMutexW(nullptr, FALSE, name)) {
        const auto wait = handle_ ? WaitForSingleObject(handle_, 0) : WAIT_FAILED;
        locked_ = wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    }
    ~WriteLock() { if (locked_) ReleaseMutex(handle_); if (handle_) CloseHandle(handle_); }
    bool Locked() const { return locked_; }
    WriteLock(const WriteLock&) = delete;
private:
    HANDLE handle_{};
    bool locked_{};
};

inline constexpr wchar_t settingsApplyMutex[] = L"Local\\HonorHardwareSettingsApply";

using Values = std::map<std::wstring, std::wstring>;
using Microsoft::WRL::ComPtr;

struct Bstr {
    BSTR value;
    explicit Bstr(const wchar_t* text) : value(SysAllocString(text)) {}
    Bstr(const Bstr&) = delete;
    ~Bstr() { SysFreeString(value); }
};

inline HRESULT ConnectWmi(ComPtr<IWbemServices>& services) {
    ComPtr<IWbemLocator> locator;
    HRESULT hr = CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&locator));
    if (FAILED(hr)) return hr;
    Bstr space(L"ROOT\\WMI");
    hr = locator->ConnectServer(space.value, nullptr, nullptr, nullptr, WBEM_FLAG_CONNECT_USE_MAX_WAIT,
                                nullptr, nullptr, &services);
    if (FAILED(hr)) return hr;
    return CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                             RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
}

class Brightness {
public:
    bool Connect() {
        return SUCCEEDED(ConnectWmi(services_));
    }

    int Read() {
        auto monitor = Active(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
        VARIANT value{};
        if (!monitor || FAILED(monitor->Get(L"CurrentBrightness", 0, &value, nullptr, nullptr))) return -1;
        const int result = value.vt == VT_UI1 ? value.bVal : -1;
        VariantClear(&value);
        return result >= 0 && result <= 100 ? result : -1;
    }

    bool Write(int percent) {
        auto monitor = Active(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE");
        if (!monitor) return false;
        VARIANT path{};
        if (FAILED(monitor->Get(L"__PATH", 0, &path, nullptr, nullptr))) return false;
        const bool ok = path.vt == VT_BSTR && Invoke(path.bstrVal, percent);
        VariantClear(&path);
        return ok;
    }

    void Watch(HWND target, UINT message, HANDLE stop, LPARAM cookie) {
        Bstr language(L"WQL"), query(L"SELECT Brightness FROM WmiMonitorBrightnessEvent WHERE Active=TRUE");
        ComPtr<IEnumWbemClassObject> events;
        if (FAILED(services_->ExecNotificationQuery(language.value, query.value,
            WBEM_FLAG_RETURN_IMMEDIATELY | WBEM_FLAG_FORWARD_ONLY, nullptr, &events))) return;
        PostMessageW(target, message, brightnessWatchReady, cookie);
        while (WaitForSingleObject(stop, 0) == WAIT_TIMEOUT) {
            ComPtr<IWbemClassObject> event;
            ULONG count{};
            if (FAILED(events->Next(WBEM_INFINITE, 1, &event, &count)) || count != 1) break;
            VARIANT value{};
            if (SUCCEEDED(event->Get(L"Brightness", 0, &value, nullptr, nullptr)) &&
                value.vt == VT_UI1 && value.bVal <= 100)
                PostMessageW(target, message, value.bVal, cookie);
            VariantClear(&value);
        }
    }

private:
    ComPtr<IWbemClassObject> Active(const wchar_t* query) {
        Bstr language(L"WQL"), statement(query);
        ComPtr<IEnumWbemClassObject> rows;
        if (FAILED(services_->ExecQuery(language.value, statement.value,
            WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &rows))) return {};
        ComPtr<IWbemClassObject> item, other;
        ULONG count{};
        if (FAILED(rows->Next(1500, 1, &item, &count)) || count != 1) return {};
        // The WMI panel path must be unambiguous before it can be read or written.
        if (rows->Next(1500, 1, &other, &count) != WBEM_S_FALSE || count != 0) return {};
        return item;
    }

    bool Invoke(BSTR path, int percent) {
        Bstr name(L"WmiMonitorBrightnessMethods"), method(L"WmiSetBrightness");
        ComPtr<IWbemClassObject> type, signature, arguments;
        if (FAILED(services_->GetObject(name.value, 0, nullptr, &type, nullptr)) ||
            FAILED(type->GetMethod(method.value, 0, &signature, nullptr)) ||
            FAILED(signature->SpawnInstance(0, &arguments))) return false;
        VARIANT timeout{}, brightness{};
        timeout.vt = VT_I4;
        brightness.vt = VT_UI1;
        brightness.bVal = static_cast<BYTE>(percent);
        return SUCCEEDED(arguments->Put(L"Timeout", 0, &timeout, 0)) &&
               SUCCEEDED(arguments->Put(L"Brightness", 0, &brightness, 0)) &&
               SUCCEEDED(services_->ExecMethod(path, method.value, 0, nullptr, arguments.Get(), nullptr, nullptr));
    }

    ComPtr<IWbemServices> services_;
};

class BrightnessNotifications {
public:
    ~BrightnessNotifications() { Stop(); }

    bool Start(HWND target, UINT message, LPARAM cookie = 0) {
        if (worker_.joinable()) return false;
        stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stop_) return false;

        HANDLE stop{};
        const HANDLE self = GetCurrentProcess();
        if (!DuplicateHandle(self, stop_, self, &stop, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            CloseHandle(std::exchange(stop_, nullptr));
            return false;
        }
        try {
            worker_ = std::thread([=] {
                if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
                    if (SUCCEEDED(CoEnableCallCancellation(nullptr))) {
                        {
                            Brightness monitor;
                            if (monitor.Connect()) monitor.Watch(target, message, stop, cookie);
                        }
                        CoDisableCallCancellation(nullptr);
                    }
                    CoUninitialize();
                }
                if (WaitForSingleObject(stop, 0) == WAIT_TIMEOUT)
                    PostMessageW(target, message, brightnessWatchEnded, cookie);
                CloseHandle(stop);
            });
        } catch (const std::system_error&) {
            CloseHandle(stop);
            CloseHandle(std::exchange(stop_, nullptr));
            return false;
        }
        return true;
    }

    void Stop() {
        if (!worker_.joinable()) return;
        SetEvent(stop_);
        CloseHandle(std::exchange(stop_, nullptr));
        const HANDLE thread = worker_.native_handle();
        const auto id = GetThreadId(thread);
        const auto result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (int attempt = 0; attempt < 10; ++attempt) {
            CoCancelCall(id, 0);
            if (WaitForSingleObject(thread, 20) == WAIT_OBJECT_0) {
                worker_.join();
                break;
            }
        }
        if (SUCCEEDED(result)) CoUninitialize();
        // The worker owns its stop handle and uses only captured values.
        if (worker_.joinable()) worker_.detach();
    }

private:
    std::thread worker_;
    HANDLE stop_{};
};

inline constexpr struct PowerIndex { const wchar_t* key; const wchar_t* guid; } powerIndices[] = {
        {L"Epp", L"{36687f9e-e3a5-4dbf-b1dc-15eb381c6863}"},
        {L"Min", L"{893dee8e-2bef-41e0-89c6-b55d0929964c}"},
        {L"Max", L"{bc5038f7-23e0-4960-96da-33abaf5935ec}"},
        {L"Boost", L"{be337238-0d82-4146-a960-4f3749d470c7}"},
        {L"ParkMin", L"{0cc5b647-c1df-4637-891a-dec35c318583}"},
        {L"ParkMax", L"{ea062031-0e34-4ff1-9b6d-eb1059334028}"},
        {L"Epp1", L"{36687f9e-e3a5-4dbf-b1dc-15eb381c6864}"},
        {L"Min1", L"{893dee8e-2bef-41e0-89c6-b55d0929964d}"},
        {L"Max1", L"{bc5038f7-23e0-4960-96da-33abaf5935ed}"},
        {L"ParkMin1", L"{0cc5b647-c1df-4637-891a-dec35c318584}"},
        {L"ParkMax1", L"{ea062031-0e34-4ff1-9b6d-eb1059334029}"},
        {L"Long", L"{93b8b6dc-0698-4d1c-9ee4-0644e900c85d}"},
        {L"Short", L"{bae08b81-2d5e-4688-ad6a-13243356654b}"},
        {L"Cooling", L"{94d3a615-a899-4ac5-ae2b-e4d8f634367f}"},
        {L"dcBrightness", L"{aded5e82-b909-4619-9949-f5d71dac0bcb}"},
        {L"dcAdaptive", L"{fbd9aa66-9553-4097-ba44-ed6e9d65eab8}"}
};

inline bool ActivePlan(GUID& result) {
    GUID* scheme{};
    if (PowerGetActiveScheme(nullptr, &scheme) != ERROR_SUCCESS || !scheme) return false;
    result = *scheme;
    LocalFree(scheme);
    return true;
}

inline std::wstring PlanId(const GUID& plan) {
    wchar_t guid[40]{};
    return StringFromGUID2(plan, guid, static_cast<int>(std::size(guid))) ? guid : L"";
}

inline constexpr GUID balancedPowerPlan{0x381b4222,0xf694,0x41f0,{0x96,0x85,0xff,0x5b,0xb2,0x60,0xdf,0x2e}};
inline constexpr GUID highPerformancePlan{0x8c5e7fda,0xe8bf,0x4a96,{0x9a,0x85,0xa6,0xe2,0x3a,0x8c,0x63,0x5c}};

inline bool ReadPowerPlanName(const GUID& plan, std::wstring& label) {
    wchar_t name[256]{};
    DWORD size = sizeof(name);
    if (PowerReadFriendlyName(nullptr, &plan, nullptr, nullptr, reinterpret_cast<BYTE*>(name), &size) != ERROR_SUCCESS)
        return false;
    label = name;
    return !label.empty();
}

inline std::map<std::wstring, std::wstring> AvailablePowerPlans() {
    std::map<std::wstring, std::wstring> plans;
    for (ULONG index = 0;; ++index) {
        GUID plan{};
        DWORD size = sizeof(plan);
        if (PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, index,
                           reinterpret_cast<BYTE*>(&plan), &size) != ERROR_SUCCESS) break;
        std::wstring label;
        if (ReadPowerPlanName(plan, label)) plans[PlanId(plan)] = std::move(label);
    }
    // The characterized laptop can activate this stock scheme even when
    // ACCESS_SCHEME omits it on Modern Standby.
    if (IsCharacterizedHonor()) {
        const auto id = PlanId(highPerformancePlan);
        std::wstring label;
        if (!plans.count(id) && ReadPowerPlanName(highPerformancePlan, label)) plans[id] = std::move(label);
    }
    for (auto& [id, label] : plans)
        std::replace_if(label.begin(), label.end(), [](wchar_t c) { return c == L'\r' || c == L'\n' || c == L'\t'; }, L' ');
    return plans;
}

inline void ReadPower(Values& values) {
    GUID scheme{};
    if (!ActivePlan(scheme)) return;
    values[L"planId"] = PlanId(scheme);
    values[L"plan"] = values[L"planId"];
    for (const auto& [id, name] : AvailablePowerPlans()) {
        values[L"planChoices"] += id + L"\n";
        values[L"planLabels"] += name + L"\n";
    }
    for (const auto& spec : powerIndices) {
        GUID setting{};
        if (FAILED(CLSIDFromString(spec.guid, &setting))) continue;
        const std::wstring_view key(spec.key);
        const bool screen = key.substr(0, 2) == L"dc";
        DWORD value{};
        if (!screen && PowerReadACValueIndex(nullptr, &scheme, &processor, &setting, &value) == ERROR_SUCCESS)
            values[std::wstring(L"ac") + spec.key] = key == L"Cooling" ? (value ? L"active" : L"passive") : std::to_wstring(value);
        if (PowerReadDCValueIndex(nullptr, &scheme, screen ? &display : &processor, &setting, &value) == ERROR_SUCCESS)
            values[screen ? std::wstring(key) : std::wstring(L"dc") + spec.key] =
                key == L"Cooling" ? (value ? L"active" : L"passive") :
                key == L"dcAdaptive" ? (value ? L"on" : L"off") : std::to_wstring(value);
    }
}

inline void ReadIndependentGamma(Values& values, HDC output) {
    std::array<WORD, 768> current{}, saved{};
    if (!GetDeviceGammaRamp(output, current.data())) return;
    constexpr wchar_t key[] = L"Software\\HonorHardwareControl\\DisplayGamma";
    wchar_t encoded[2200]{};
    DWORD bytes = sizeof(encoded);
    const auto result = RegGetValueW(HKEY_CURRENT_USER, key, L"Baseline", RRF_RT_REG_SZ, nullptr, encoded, &bytes);
    if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) {
        values[L"appearance"] = L"noGammaBaseline";
        return;
    }
    bytes = sizeof(saved);
    if (result != ERROR_SUCCESS ||
        !CryptStringToBinaryW(encoded, 0, CRYPT_STRING_BASE64, reinterpret_cast<BYTE*>(saved.data()),
                             &bytes, nullptr, nullptr) || bytes != sizeof(saved)) return;
    if (current == saved) {
        values[L"appearance"] = L"normal";
        return;
    }
    const auto setting = [&](const wchar_t* name) {
        wchar_t value[32]{};
        DWORD size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS
            ? std::wstring(value) : std::wstring();
    };
    const auto mode = setting(L"Mode"), temperature = setting(L"Temperature");
    double green = 1, blue = 1;
    const wchar_t* detected{};
    if (mode == L"EyeProtect") {
        const auto scale = setting(L"BlueScale");
        wchar_t* end{};
        blue = std::wcstod(scale.c_str(), &end);
        if (end != scale.c_str() && *end == L'\0' && blue >= 0.10 && blue <= 1) detected = L"eye";
    } else if (mode == L"ColorTemperature") {
        if (temperature == L"Warm") { green = 0.92; blue = 0.75; detected = L"warm"; }
        else if (temperature == L"Cool") { green = 1.05; detected = L"cool"; }
    }
    if (detected) {
        for (size_t i = 256; i < saved.size(); ++i)
            saved[i] = static_cast<WORD>(std::fmin(65535, std::nearbyint(saved[i] * (i < 512 ? green : blue))));
        if (current == saved) {
            values[L"appearance"] = detected;
            return;
        }
    }
    values[L"appearance"] = L"unknown";
}

}

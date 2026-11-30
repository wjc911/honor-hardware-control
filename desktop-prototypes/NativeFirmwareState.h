#pragma once

#include <array>
#include <cstring>

#include "NativeDeviceState.h"

namespace devices {
struct ChargeWindow {
    int start{}, stop{};

    static bool Parse(std::wstring_view value, ChargeWindow& window) {
        if (value == L"full") { window = {0, 100}; return true; }
        if (value == L"protect") { window = {40, 70}; return true; }
        if (value == L"travel") { window = {70, 90}; return true; }
        return ParsePercentages(value, window) && window.Key() == value;
    }

    static bool ParseReadback(std::wstring_view value, ChargeWindow& window) {
        if (Parse(value, window)) return true;
        // ReadControls appends the raw mode when it disagrees with the reported thresholds.
        const auto mode = value.find(L"%  (0x");
        if (mode == value.npos || value.size() - mode != 9 || value.back() != L')' ||
            value.substr(mode + 6, 2).find_first_not_of(L"0123456789ABCDEF") != value.npos) return false;
        return ParsePercentages(value.substr(0, mode + 1), window);
    }

    int Mode() const {
        if (start == 40 && stop == 70) return 1;
        if (start == 70 && stop == 90) return 2;
        if (start == 95 && stop == 100) return 3;
        return 0;
    }

    std::wstring Key() const {
        if (start == 0 && stop == 100) return L"full";
        if (Mode() == 1) return L"protect";
        if (Mode() == 2) return L"travel";
        return std::to_wstring(start) + L"–" + std::to_wstring(stop) + L"%";
    }

private:
    static bool ParsePercentages(std::wstring_view value, ChargeWindow& window) {
        const auto dash = value.find(L'–');
        if (dash == value.npos || dash >= value.size() - 1 || value.back() != L'%') return false;
        const auto parse = [](std::wstring_view number) {
            if (number.empty() || number.size() > 3) return -1;
            int result{};
            for (const auto c : number) {
                if (c < L'0' || c > L'9') return -1;
                result = result * 10 + c - L'0';
            }
            return result;
        };
        window = {parse(value.substr(0, dash)), parse(value.substr(dash + 1, value.size() - dash - 2))};
        return window.start >= 0 && window.start < window.stop && window.stop <= 100;
    }
};

struct TurboPolicy {
    BYTE itm{}, epo{};
    GUID plan{};

    bool operator==(const TurboPolicy& other) const {
        return itm == other.itm && epo == other.epo && plan == other.plan;
    }
};

inline constexpr TurboPolicy turboBalanced{0, 3, balancedPowerPlan};
inline constexpr TurboPolicy turboPerformance{105, 1, highPerformancePlan};

inline constexpr unsigned keyboardTimeoutSeconds[]{5, 10, 15, 30, 60, 300, 0};

inline bool IsKeyboardTimeout(unsigned seconds) {
    return std::find(std::begin(keyboardTimeoutSeconds), std::end(keyboardTimeoutSeconds), seconds) !=
           std::end(keyboardTimeoutSeconds);
}

inline constexpr const wchar_t* smartFanTables[]{
    L"A0", L"A1", L"A2", L"A3", L"A4", L"A5", L"A6", L"A7", L"A8", L"A9", L"AA", L"AB", L"AC"
};

inline int PackagePowerSource() {
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status) || status.ACLineStatus > 1) return -1;
    return status.ACLineStatus;
}

inline bool SupportsPackageLimitWrites() {
    wchar_t version[16]{};
    DWORD bytes = sizeof(version);
    return IsCharacterizedHonor() &&
        RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", L"BIOSVersion",
                     RRF_RT_REG_SZ, nullptr, version, &bytes) == ERROR_SUCCESS &&
        std::wstring_view(version) == L"2.06";
}

struct PackageLimits {
    int sustained{}, burst{};  // Firmware stores eighths of a watt.

    inline static constexpr int fractions[]{0, 12, 25, 37, 50, 62, 75, 87};

    bool operator==(const PackageLimits& other) const {
        return sustained == other.sustained && burst == other.burst;
    }

    static int Decode(BYTE whole, BYTE fraction) {
        const auto position = std::find(std::begin(fractions), std::end(fractions), fraction);
        return position == std::end(fractions) ? -1 : 8 * whole + static_cast<int>(position - std::begin(fractions));
    }

    static std::wstring Watts(int eighths) {
        auto value = std::to_wstring(eighths / 8);
        const int fraction = fractions[eighths % 8];
        if (fraction) value += L"." + std::to_wstring(fraction);
        return value;
    }

    bool WithinFactoryRange(int source) const {
        return source >= 0 && sustained >= (source == 1 ? 18 : 9) * 8 && sustained <= 28 * 8 &&
               burst >= (std::max)(sustained, 12 * 8) && burst <= 40 * 8;
    }
};

class HonorFirmwareReader {
public:
    HRESULT Open() {
        auto hr = ConnectWmi(wmi_);
        if (FAILED(hr)) return hr;
        ComPtr<IWbemClassObject> type;
        Bstr className(L"OemWMIMethod"), language(L"WQL");
        hr = wmi_->GetObject(className.value, 0, nullptr, &type, nullptr);
        if (FAILED(hr)) return hr;
        hr = type->GetMethod(L"OemWMIfun", 0, &signature_, nullptr);
        if (FAILED(hr)) return hr;
        Bstr query(L"SELECT * FROM OemWMIMethod WHERE Active=TRUE");
        ComPtr<IEnumWbemClassObject> rows;
        hr = wmi_->ExecQuery(language.value, query.value, WBEM_FLAG_RETURN_IMMEDIATELY | WBEM_FLAG_FORWARD_ONLY,
                             nullptr, &rows);
        if (FAILED(hr)) return hr;
        for (;;) {
            ComPtr<IWbemClassObject> row;
            ULONG count{};
            hr = rows->Next(1500, 1, &row, &count);
            if (hr == WBEM_S_FALSE) break;
            if (hr != S_OK || count != 1) return FAILED(hr) ? hr : E_FAIL;
            VARIANT name{}, path{};
            if (SUCCEEDED(row->Get(L"InstanceName", 0, &name, nullptr, nullptr)) && name.vt == VT_BSTR &&
                SUCCEEDED(row->Get(L"__PATH", 0, &path, nullptr, nullptr)) && path.vt == VT_BSTR) {
                for (size_t i = 0; i < paths_.size(); ++i) {
                    constexpr const wchar_t* ids[]{L"ACPI\\PNP0C14\\HWMI_0", L"ACPI\\PNP0C14\\HWMI_1"};
                    if (_wcsicmp(name.bstrVal, ids[i]) == 0) paths_[i] = path.bstrVal;
                }
            }
            VariantClear(&path);
            VariantClear(&name);
        }
        return paths_[0].empty() || paths_[1].empty() ? E_FAIL : S_OK;
    }

    template<size_t N>
    bool Read(DWORD command, std::array<BYTE, N>& result) {
        std::array<BYTE, N> other{};
        return ReadOne(paths_[0], command, result.data(), N) &&
               ReadOne(paths_[1], command, other.data(), N) && result == other;
    }

    bool AccessDenied() const { return denied_; }

    void ReadControls(Values& values) {
        std::array<BYTE, 2> mode{}, backlight{}, lid{}, touchpad{};
        std::array<BYTE, 3> limits{};
        if (Read(0x1603, mode) && Read(0x1103, limits) && limits[1] < limits[2] && limits[2] <= 100) {
            const ChargeWindow window{limits[1], limits[2]};
            if (mode[1] == window.Mode()) values[L"charge"] = window.Key();
            else values[L"charge"] = std::to_wstring(limits[1]) + L"–" + std::to_wstring(limits[2]) + L"%"
                                     + L"  (0x" + std::wstring(1, L"0123456789ABCDEF"[mode[1] >> 4])
                                     + std::wstring(1, L"0123456789ABCDEF"[mode[1] & 15]) + L")";
        }
        if (Read(0x1306, backlight)) {
            const auto raw = backlight[1];
            if (raw >= 2 && raw <= 4) {
                constexpr const wchar_t* modes[]{L"off", L"low", L"high"};
                values[L"keyboard"] = modes[raw - 2];
            } else if (raw == 0x10) values[L"keyboard"] = L"auto";
        }
        if (Read(0x1E06, lid) && lid[1] <= 1) values[L"lid"] = lid[1] ? L"on" : L"off";
        if (Read(0x0F02, touchpad) && touchpad[1] <= 1) values[L"touchpad"] = touchpad[1] ? L"on" : L"off";
    }

    std::wstring ReadKeyboardOption(std::wstring_view key) {
        if (key == L"fnPriority") {
            std::array<BYTE, 2> reply{};
            if (!Read(0x0604, reply) || (reply[1] != 1 && reply[1] != 2)) return {};
            return reply[1] == 1 ? L"hotkey" : L"function";
        }
        std::array<BYTE, 3> reply{};
        if (!Read(0x1206, reply)) return {};
        const unsigned seconds = reply[1] | (reply[2] << 8);
        return IsKeyboardTimeout(seconds) ? std::to_wstring(seconds) : std::wstring{};
    }

    std::wstring ReadSmartFan() {
        std::array<BYTE, 2> first{}, second{};
        if (!Read(0x0B07, first) || !Read(0x0D07, second) || first != second ||
            first[1] < 0xA0 || first[1] > 0xAC) return {};
        return smartFanTables[first[1] - 0xA0];
    }

    static DWORD WriteRequest(std::wstring_view key, std::wstring_view value) {
        if (key == L"charge") {
            ChargeWindow window;
            if (ChargeWindow::Parse(value, window))
                return 0x1003 | (static_cast<DWORD>(window.start) << 16) | (static_cast<DWORD>(window.stop) << 24);
        } else if (key == L"keyboard") {
            if (value == L"off") return 0x021406;
            if (value == L"low") return 0x031406;
            if (value == L"high") return 0x041406;
            if (value == L"auto") return 0x101406;
        } else if (key == L"keyboardTimeout") {
            if (value.empty() || value.size() > 3) return 0;
            DWORD seconds{};
            for (const auto c : value) {
                if (c < L'0' || c > L'9') return 0;
                seconds = 10 * seconds + c - L'0';
            }
            if (IsKeyboardTimeout(seconds) && std::to_wstring(seconds) == value)
                return 0x1106 | (seconds << 16);
        } else if (key == L"fnPriority") {
            if (value == L"hotkey") return 0x010704;
            if (value == L"function") return 0x020704;
        } else if (key == L"smartFan") {
            for (DWORD i = 0; i < std::size(smartFanTables); ++i)
                if (value == smartFanTables[i]) return 0x0807 | ((0xA0 + i) << 16);
        } else if (key == L"lid") {
            if (value == L"on") return 0x11D06;
            if (value == L"off") return 0x1D06;
        } else if (key == L"touchpad") {
            if (value == L"on") return 0x11002;
            if (value == L"off") return 0x1002;
        } else if (key == L"screenTouchGate") {
            if (value == L"on") return 0x11502;
            if (value == L"off") return 0x1502;
        }
        return 0;
    }

    bool WriteMicMuteLed(bool muted) {
        // SMLS on MRB/C233 reads the LED level from the third byte of the WMI request.
        return Write(0x0B04 | (static_cast<DWORD>(muted) << 16));
    }

    bool WriteControl(std::wstring_view key, std::wstring_view value) {
        const auto command = WriteRequest(key, value);
        if (!command) return false;
        if (key == L"smartFan") {
            std::array<BYTE, 2> reply{};
            return ReadOne(paths_[0], command, reply.data(), reply.size()) && reply[1] == (command >> 16);
        }
        if (key != L"keyboardTimeout") return Write(command);
        // Two EC bytes are written separately. Read the whole value after settling.
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (!Write(command)) return false;
            Sleep(300);
            if (ReadKeyboardOption(key) == value) return true;
        }
        return false;
    }

    struct FanSpeed {
        unsigned actual{}, automatic{};
    };

    bool ReadFan(unsigned index, FanSpeed& speed) {
        std::array<BYTE, 5> reply{};
        if (index > 1 || !ReadOne(paths_[0], 0x0802 | (index << 16), reply.data(), reply.size())) return false;
        speed = {reply[1] | (static_cast<unsigned>(reply[2]) << 8),
                 reply[3] | (static_cast<unsigned>(reply[4]) << 8)};
        return true;
    }

    bool SetFanBoost(unsigned index, unsigned hundreds) {
        return index <= 1 && hundreds >= 25 && hundreds <= 39 &&
               Write(0x1404 | (index << 16) | (hundreds << 24));
    }

    bool RestoreAutomaticFans() {
        return Write(0xFE1404);
    }

    std::wstring ReadTouchscreenGate() {
        // WMAA 02/14 calls GTPL, which reads the EC TPLS bit.
        std::array<BYTE, 2> reply{};
        if (!Read(0x1402, reply) || reply[1] > 1) return {};
        return reply[1] ? L"on" : L"off";
    }

    bool ReadPackageLimits(PackageLimits& limits) {
        std::array<BYTE, 3> sustained{}, burst{};
        // Slot 0 returns the BIOS default, regardless of current RAPL settings.
        if (!Read(0x010C03, sustained) || !Read(0x020C03, burst)) return false;
        limits = {PackageLimits::Decode(sustained[1], sustained[2]), PackageLimits::Decode(burst[1], burst[2])};
        return limits.sustained >= 0 && limits.burst >= 0;
    }

    bool WritePackageLimits(const PackageLimits& limits, int source) {
        if (!SupportsPackageLimitWrites() || PackagePowerSource() != source || !limits.WithinFactoryRange(source))
            return false;
        const auto sustained = static_cast<DWORD>(28 * 8 - limits.sustained);
        const auto burst = static_cast<DWORD>(43 * 8 - limits.burst);
        return Write(0x0D03 | (sustained << 16) | (burst << 24));
    }

    bool WriteSceneEpo(BYTE value) {
        return Write(0x080F03 | (static_cast<DWORD>(value) << 24));
    }

    bool WriteHdrApl(unsigned mode) {
        constexpr DWORD requests[]{0x020B1806, 0x010B1806, 0x010A1806};
        return mode < std::size(requests) && SupportsPackageLimitWrites() && Write(requests[mode]);
    }

    bool ReadTurbo(TurboPolicy& policy) {
        std::array<BYTE, 2> itm{}, epo{};
        if (!Read(0x050E03, itm) || !Read(0x080E03, epo) || !ActivePlan(policy.plan)) return false;
        policy.itm = itm[1];
        policy.epo = epo[1];
        return true;
    }

    bool WriteTurbo(const TurboPolicy& policy) {
        return Write(0x080F03 | (static_cast<DWORD>(policy.epo) << 24)) &&
               Write(0x050F03 | (static_cast<DWORD>(policy.itm) << 24)) &&
               PowerSetActiveScheme(nullptr, &policy.plan) == ERROR_SUCCESS;
    }

private:
    bool Write(DWORD command) {
        BYTE response{};
        return ReadOne(paths_[0], command, &response, 1);
    }

    bool ReadOne(const std::wstring& path, DWORD command, BYTE* result, size_t count) {
        ComPtr<IWbemClassObject> arguments, reply;
        if (FAILED(signature_->SpawnInstance(0, &arguments))) return false;
        VARIANT input{};
        input.vt = VT_ARRAY | VT_UI1;
        input.parray = SafeArrayCreateVector(VT_UI1, 0, 64);
        if (!input.parray) return false;
        void* bytes{};
        HRESULT hr = SafeArrayAccessData(input.parray, &bytes);
        if (SUCCEEDED(hr)) {
            std::memcpy(bytes, &command, sizeof(command));
            SafeArrayUnaccessData(input.parray);
            hr = arguments->Put(L"u8Input", 0, &input, 0);
        }
        VariantClear(&input);
        if (FAILED(hr)) return false;
        Bstr object(path.c_str()), method(L"OemWMIfun");
        hr = wmi_->ExecMethod(object.value, method.value, 0, nullptr, arguments.Get(), &reply, nullptr);
        if (hr == E_ACCESSDENIED || hr == WBEM_E_ACCESS_DENIED) denied_ = true;
        if (FAILED(hr) || !reply) return false;
        VARIANT output{};
        bool valid = false;
        if (SUCCEEDED(reply->Get(L"u8Output", 0, &output, nullptr, nullptr)) &&
            output.vt == (VT_ARRAY | VT_UI1) && output.parray && SafeArrayGetDim(output.parray) == 1) {
            LONG low{}, high{};
            if (SUCCEEDED(SafeArrayGetLBound(output.parray, 1, &low)) &&
                SUCCEEDED(SafeArrayGetUBound(output.parray, 1, &high)) &&
                high >= low && static_cast<size_t>(high - low + 1) >= count &&
                SUCCEEDED(SafeArrayAccessData(output.parray, &bytes))) {
                std::memcpy(result, bytes, count);
                SafeArrayUnaccessData(output.parray);
                valid = result[0] == 0;
            }
        }
        VariantClear(&output);
        return valid;
    }

    ComPtr<IWbemServices> wmi_;
    ComPtr<IWbemClassObject> signature_;
    std::array<std::wstring, 2> paths_;
    bool denied_{};
};

inline void ReadHonorFirmware(Values& values) {
    if (!IsCharacterizedHonor()) return;
    HonorFirmwareReader reader;
    const HRESULT hr = reader.Open();
    const wchar_t* firmwareFields[]{L"charge", L"lid", L"keyboard", L"turboState", L"firmwarePl1", L"firmwarePl2", L"touchpad", L"screenTouchGate",
        L"fnPriority", L"keyboardTimeout", L"smartFan"};
    if (SUCCEEDED(hr)) {
        // These requests are the verified getters for MRB-XXX/C233.
        reader.ReadControls(values);
        for (const auto* key : {L"fnPriority", L"keyboardTimeout"}) {
            auto value = reader.ReadKeyboardOption(key);
            if (!value.empty()) values[key] = std::move(value);
        }
        auto fanTable = reader.ReadSmartFan();
        if (!fanTable.empty()) values[L"smartFan"] = std::move(fanTable);
        auto gate = reader.ReadTouchscreenGate();
        if (!gate.empty()) values[L"screenTouchGate"] = std::move(gate);
        PackageLimits limits;
        if (reader.ReadPackageLimits(limits)) {
            values[L"firmwarePl1"] = PackageLimits::Watts(limits.sustained);
            values[L"firmwarePl2"] = PackageLimits::Watts(limits.burst);
            const int source = PackagePowerSource();
            if (!SupportsPackageLimitWrites()) values[L"packageLimitRestriction"] = L"model";
            else if (source < 0) values[L"packageLimitRestriction"] = L"source";
            else if (!limits.WithinFactoryRange(source)) values[L"packageLimitRestriction"] = L"range";
            else values[L"packagePowerSource"] = std::to_wstring(source);
        }
        TurboPolicy turbo;
        if (reader.ReadTurbo(turbo)) {
            if (turbo == turboBalanced) values[L"turboState"] = L"off";
            else if (turbo == turboPerformance) values[L"turboState"] = L"on";
            else values[L"turboState"] = L"ITM " + std::to_wstring(turbo.itm) + L" / EPO " + std::to_wstring(turbo.epo);
        }
    }
    if (hr == E_ACCESSDENIED || hr == WBEM_E_ACCESS_DENIED || reader.AccessDenied())
        for (const auto* key : firmwareFields) if (!values.count(key)) values[key] = L"requiresElevation";
}
}

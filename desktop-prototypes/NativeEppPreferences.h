#pragma once

#include "NativeDeviceState.h"

namespace devices {

inline constexpr wchar_t eppPreferenceKey[] = L"Software\\HonorHardwareControl\\EppPreferences";
inline constexpr wchar_t systemPolicyMutex[] = L"Local\\HonorSystemPolicy";
inline constexpr GUID eppSettings[]{
    {0x36687f9e,0xe3a5,0x4dbf,{0xb1,0xdc,0x15,0xeb,0x38,0x1c,0x68,0x63}},
    {0x36687f9e,0xe3a5,0x4dbf,{0xb1,0xdc,0x15,0xeb,0x38,0x1c,0x68,0x64}},
};

// EPP and EPP1 for AC, then EPP and EPP1 for DC. 255 means the user has not set a preference.
using EppPreferences = std::array<BYTE, 4>;
inline constexpr BYTE eppUnset = 255;
inline constexpr EppPreferences noEppPreferences{eppUnset, eppUnset, eppUnset, eppUnset};

inline int EppSlot(std::wstring_view key) {
    if (key == L"acEpp") return 0;
    if (key == L"acEpp1") return 1;
    if (key == L"dcEpp") return 2;
    if (key == L"dcEpp1") return 3;
    return -1;
}

inline EppPreferences ReadEppPreferences(const GUID& plan) {
    auto values = noEppPreferences;
    DWORD size = sizeof(values);
    if (RegGetValueW(HKEY_CURRENT_USER, eppPreferenceKey, PlanId(plan).c_str(), RRF_RT_REG_BINARY,
                     nullptr, values.data(), &size) != ERROR_SUCCESS || size != sizeof(values)) return noEppPreferences;
    for (auto& value : values) if (value > 100) value = eppUnset;
    return values;
}

inline bool SaveEppPreferences(const GUID& plan, const EppPreferences& values) {
    const auto name = PlanId(plan);
    if (values == noEppPreferences) {
        const auto status = RegDeleteKeyValueW(HKEY_CURRENT_USER, eppPreferenceKey, name.c_str());
        return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
    }
    return RegSetKeyValueW(HKEY_CURRENT_USER, eppPreferenceKey, name.c_str(), REG_BINARY,
                          values.data(), sizeof(values)) == ERROR_SUCCESS;
}

inline int CurrentPowerSource() {
    SYSTEM_POWER_STATUS power{};
    return GetSystemPowerStatus(&power) && power.ACLineStatus <= 1 ? power.ACLineStatus : -1;
}

inline bool ReadEpp(const GUID& plan, size_t slot, DWORD& value) {
    const auto api = slot < 2 ? PowerReadACValueIndex : PowerReadDCValueIndex;
    return api(nullptr, &plan, &processor, &eppSettings[slot % 2], &value) == ERROR_SUCCESS && value <= 100;
}

inline bool WriteEpp(const GUID& plan, size_t slot, DWORD value) {
    const auto api = slot < 2 ? PowerWriteACValueIndex : PowerWriteDCValueIndex;
    return api(nullptr, &plan, &processor, &eppSettings[slot % 2], value) == ERROR_SUCCESS;
}

inline UINT EppRestoredMessage() {
    static const UINT message = RegisterWindowMessageW(L"HonorControl-EppRestored");
    return message;
}

enum class EppRecoveryResult { unchanged, restored, retry };

inline EppRecoveryResult RecoverEpp(const GUID& plan, int source) {
    const WriteLock settings(settingsApplyMutex);
    if (!settings.Locked()) return EppRecoveryResult::retry;
    const WriteLock policy(systemPolicyMutex);
    if (!policy.Locked()) return EppRecoveryResult::retry;
    const auto desired = ReadEppPreferences(plan);
    if (desired == noEppPreferences) return EppRecoveryResult::unchanged;
    const auto stillActive = [&] {
        GUID active{};
        return CurrentPowerSource() == source && ActivePlan(active) && active == plan;
    };
    if (!stillActive()) return EppRecoveryResult::retry;

    std::array<DWORD, 4> before{};
    std::array<bool, 4> written{};
    for (size_t slot = 0; slot < desired.size(); ++slot)
        if (desired[slot] != eppUnset && !ReadEpp(plan, slot, before[slot])) return EppRecoveryResult::retry;
    const auto rollback = [&] {
        bool any{};
        for (size_t slot = 0; slot < desired.size(); ++slot) {
            DWORD live{};
            if (written[slot] && ReadEpp(plan, slot, live) && live == desired[slot])
                any = WriteEpp(plan, slot, before[slot]) || any;
        }
        if (any && stillActive()) PowerSetActiveScheme(nullptr, &plan);
        return EppRecoveryResult::retry;
    };
    for (size_t slot = 0; slot < desired.size(); ++slot) {
        if (desired[slot] == eppUnset || desired[slot] == before[slot]) continue;
        DWORD live{};
        if (!stillActive() || !ReadEpp(plan, slot, live) || live != before[slot]) return rollback();
        written[slot] = true;
        if (!WriteEpp(plan, slot, desired[slot])) return rollback();
    }
    if (std::none_of(written.begin(), written.end(), [](bool changed) { return changed; }))
        return EppRecoveryResult::unchanged;
    if (!stillActive() || PowerSetActiveScheme(nullptr, &plan) != ERROR_SUCCESS) return rollback();
    for (size_t slot = 0; slot < desired.size(); ++slot) {
        DWORD live{};
        if (desired[slot] != eppUnset && (!ReadEpp(plan, slot, live) || live != desired[slot]))
            return EppRecoveryResult::retry;
    }
    return EppRecoveryResult::restored;
}

}

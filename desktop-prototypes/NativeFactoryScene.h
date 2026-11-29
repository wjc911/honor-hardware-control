#pragma once

#include <sstream>

#include "NativeFirmwareState.h"

namespace devices {
struct FactorySceneProfile {
    const wchar_t* id;
    int source;
    DWORD epp;
    BYTE epo;
    BYTE fan;
};

// MooreB scene -1 entries. AC saving and balanced produce the same settings.
inline constexpr FactorySceneProfile factorySceneProfiles[]{
    {L"acBalanced", 1, 108, 3, 0},
    {L"acPerformance", 1, 36, 1, 2},
    {L"dcSaving1", 0, 109, 7, 0},
    {L"dcSaving2", 0, 109, 6, 0},
    {L"dcSaving3", 0, 109, 5, 0},
    {L"dcBalanced1", 0, 109, 32, 0},
    {L"dcBalanced2", 0, 109, 25, 0},
    {L"dcBalanced3", 0, 109, 24, 0},
    {L"dcPerformance", 0, 109, 3, 2},
};

inline constexpr GUID sceneEppSettings[]{
    {0x36687f9e,0xe3a5,0x4dbf,{0xb1,0xdc,0x15,0xeb,0x38,0x1c,0x68,0x63}},
    {0x36687f9e,0xe3a5,0x4dbf,{0xb1,0xdc,0x15,0xeb,0x38,0x1c,0x68,0x64}},
};

struct FactorySceneState {
    std::array<DWORD, 2> epp{};
    BYTE itm{}, epo{}, fan{};

    bool operator==(const FactorySceneState& rhs) const {
        return epp == rhs.epp && itm == rhs.itm && epo == rhs.epo && fan == rhs.fan;
    }

    std::wstring Key() const {
        return std::to_wstring(epp[0]) + L" " + std::to_wstring(epp[1]) + L" " +
               std::to_wstring(itm) + L" " + std::to_wstring(epo) + L" " + std::to_wstring(fan);
    }

    bool Parse(const std::wstring& text) {
        std::wistringstream input(text);
        unsigned a{}, b{}, c{};
        if (!(input >> epp[0] >> epp[1] >> a >> b >> c) || epp[0] > 100 || epp[1] > 100 ||
            a > 255 || b > 255 || c >= std::size(smartFanTables)) return false;
        itm = static_cast<BYTE>(a);
        epo = static_cast<BYTE>(b);
        fan = static_cast<BYTE>(c);
        return Key() == text;
    }

    static FactorySceneState FromProfile(const FactorySceneProfile& profile, BYTE itm) {
        const DWORD epp = profile.epp * 100 / 255;
        return {{epp, epp}, itm, profile.epo, profile.fan};
    }

    std::wstring Mode(int source) const {
        for (const auto& profile : factorySceneProfiles)
            if (profile.source == source && *this == FromProfile(profile, itm)) return profile.id;
        return L"custom";
    }
};

class FactorySceneControl {
public:
    bool Open() {
        return SupportsPackageLimitWrites() && (source_ = PackagePowerSource()) >= 0 &&
               ActivePlan(plan_) && SUCCEEDED(firmware_.Open());
    }

    int Source() const { return source_; }
    std::wstring Plan() const { return PlanId(plan_); }

    bool Read(FactorySceneState& state) {
        TurboPolicy turbo;
        if (PackagePowerSource() != source_ || !firmware_.ReadTurbo(turbo) || turbo.plan != plan_) return false;
        const auto read = source_ ? PowerReadACValueIndex : PowerReadDCValueIndex;
        for (size_t i = 0; i < state.epp.size(); ++i)
            if (read(nullptr, &plan_, &processor, &sceneEppSettings[i], &state.epp[i]) != ERROR_SUCCESS ||
                state.epp[i] > 100) return false;
        const auto fan = firmware_.ReadSmartFan();
        for (BYTE index = 0; index < std::size(smartFanTables); ++index) {
            if (fan != smartFanTables[index]) continue;
            state.itm = turbo.itm;
            state.epo = turbo.epo;
            state.fan = index;
            return true;
        }
        return false;
    }

    bool Write(const FactorySceneState& expected, const FactorySceneState& target) {
        FactorySceneState live;
        if (!Read(live) || !(live == expected) || live.itm != target.itm) return false;
        for (const DWORD index : {3u, 4u, 6u}) {
            std::array<BYTE, 2> value{};
            if (!firmware_.Read(0x0E03 | (index << 16), value) || value[1] == 1 || (index == 6 && value[1] == 2))
                return false;
        }
        if (expected.epo != target.epo) {
            if (!firmware_.WriteSceneEpo(target.epo)) return false;
            // The ODVP notification can reset the active scheme's EPP defaults.
            Sleep(170);
        }
        GUID active{};
        if (PackagePowerSource() != source_ || !ActivePlan(active) || active != plan_) return false;
        const auto write = source_ ? PowerWriteACValueIndex : PowerWriteDCValueIndex;
        for (size_t i = 0; i < target.epp.size(); ++i)
            if (write(nullptr, &plan_, &processor, &sceneEppSettings[i], target.epp[i]) != ERROR_SUCCESS) return false;
        if (PowerSetActiveScheme(nullptr, &plan_) != ERROR_SUCCESS) return false;
        return expected.fan == target.fan || firmware_.WriteControl(L"smartFan", smartFanTables[target.fan]);
    }

private:
    int source_{-1};
    GUID plan_{};
    HonorFirmwareReader firmware_;
};

inline void ReadFactoryScene(Values& values) {
    FactorySceneControl control;
    FactorySceneState state;
    if (!control.Open() || !control.Read(state) || values[L"planId"] != control.Plan()) return;
    values[L"factoryScene"] = state.Mode(control.Source());
    values[L"factorySceneRaw"] = state.Key();
    values[L"factorySceneSource"] = std::to_wstring(control.Source());
}
}

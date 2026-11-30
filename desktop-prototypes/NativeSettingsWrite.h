#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

#include "NativeAudioState.h"
#include "NativeDisplayRecovery.h"
#include "NativeEppPreferences.h"
#include "NativeFanBoost.h"
#include "NativeFactoryScene.h"
#include "NativeFirmwareState.h"
#include "NativeHdrApl.h"
#include "NativeGraphicsState.h"
#include "NativePeripheralState.h"

namespace devices {
enum class Backend { none, brightness, firmware, power, plan, graphics, apo, mute, dts, screen, reading, privacy, device, touchpadPreference, turbo, package, factoryScene, fanBoost, realtekEffects };

struct Change {
    std::wstring key, before, after;
};
using Changes = std::vector<Change>;

inline std::wstring Value(const Values& values, std::wstring_view key) {
    const auto found = values.find(std::wstring(key));
    return found == values.end() ? L"" : found->second;
}

inline int IntValue(std::wstring_view value) {
    if (value.empty() || value.size() > 5) return -1;
    int result{};
    for (const auto c : value) {
        if (c < L'0' || c > L'9') return -1;
        result = result * 10 + c - L'0';
    }
    return result;
}

inline bool HasAdministratorToken() {
    SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
    PSID admins{};
    BOOL member{};
    if (AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &admins)) {
        CheckTokenMembership(nullptr, admins, &member);
        FreeSid(admins);
    }
    return member != FALSE;
}

inline const PowerIndex* FindPowerIndex(std::wstring_view key) {
    if (key == L"dcAdaptive" || key == L"dcBrightness") {
        for (const auto& candidate : powerIndices) if (key == candidate.key) return &candidate;
    } else if (key.substr(0, 2) == L"ac" || key.substr(0, 2) == L"dc") {
        for (const auto& candidate : powerIndices)
            if (std::wstring_view(candidate.key).substr(0, 2) != L"dc" && key.substr(2) == candidate.key)
                return &candidate;
    }
    return nullptr;
}

inline bool IsHeadphoneControl(std::wstring_view key) {
    return key == L"headphonePath" || key == L"headphoneApo" || key == L"headphoneDtsMode";
}

inline Backend Writer(std::wstring_view key) {
    if (key == L"brightness") return Backend::brightness;
    if (FindTouchpadPreference(key)) return Backend::touchpadPreference;
    if (key == L"turboState") return Backend::turbo;
    if (key == L"firmwarePl1" || key == L"firmwarePl2") return Backend::package;
    if (key == L"fanBoost") return Backend::fanBoost;
    if (key == L"factoryScene") return Backend::factoryScene;
    if (key == L"charge" || key == L"keyboard" || key == L"lid" || key == L"touchpad" ||
        key == L"screenTouchGate" || key == L"fnPriority" || key == L"keyboardTimeout" ||
        key == L"smartFan") return Backend::firmware;
    if (key == L"gpuMin" || key == L"gpuMax") return Backend::graphics;
    if (key == L"speakerApo" || IsHeadphoneControl(key)) return Backend::apo;
    if (key == L"mute") return Backend::mute;
    if (key == L"micScene" || key == L"callNoise") return Backend::realtekEffects;
    if (key == L"dts" || key == L"dtsMode") return Backend::dts;
    if (key == L"refresh" || key == L"hdr" || key == L"appearance" || key == L"icc" || key == L"gamut" ||
        panelLut::IsCurveSetting(key) || key == L"panelReading" || key == L"panelReadingAuto" || key == L"panelDimming" || key == L"hdrApl") return Backend::screen;
    if (key == L"grayReading") return Backend::reading;
    if (key == L"camera" || key == L"cameraDesktop" || key == L"honorCamera") return Backend::privacy;
    if (key == L"screenTouch" || key == L"cameraDevice") return Backend::device;
    if (key == L"plan") return Backend::plan;
    if (FindPowerIndex(key)) return Backend::power;
    return Backend::none;
}

inline bool NeedsAdministrator(std::wstring_view key, const Values& snapshot) {
    const auto backend = Writer(key);
    return backend == Backend::firmware || backend == Backend::turbo || backend == Backend::graphics || backend == Backend::apo ||
           backend == Backend::device || backend == Backend::factoryScene || backend == Backend::package || backend == Backend::fanBoost || key == L"hdrApl" || key == L"honorCamera" ||
           (key == L"icc" && Value(snapshot, L"iccAdmin") == L"1");
}

inline std::wstring EditScope(std::wstring_view key, const Values& snapshot) {
    switch (Writer(key)) {
    case Backend::firmware: return key == L"screenTouchGate" ? Value(snapshot, L"screenTouchId") : L"";
    case Backend::factoryScene:
    case Backend::power: return Value(snapshot, L"planId");
    case Backend::mute:
    case Backend::dts: return Value(snapshot, L"audioOutputId");
    case Backend::apo: return IsHeadphoneControl(key) ? Value(snapshot, L"audioOutputId") : L"";
    case Backend::screen:
        return Value(snapshot, L"displayId") + (key == L"icc" ? L"\n" + Value(snapshot, L"iccScope") : L"");
    case Backend::device:
    case Backend::realtekEffects: return Value(snapshot, std::wstring(key) + L"Id");
    case Backend::touchpadPreference: return Value(snapshot, L"touchpadPreferenceDevice");
    default: return {};
    }
}

inline bool Listed(const std::wstring& entries, std::wstring_view value) {
    if (value.empty() || value.find(L'\n') != value.npos) return false;
    return (L"\n" + entries).find(L"\n" + std::wstring(value) + L"\n") != std::wstring::npos;
}

inline bool OnOff(std::wstring_view value) {
    return value == L"on" || value == L"off";
}

inline int PowerNumeric(std::wstring_view key, std::wstring_view value) {
    if (key.substr(2) == L"Cooling") return value == L"active" ? 1 : value == L"passive" ? 0 : -1;
    if (key == L"dcAdaptive") return value == L"on" ? 1 : value == L"off" ? 0 : -1;
    const int number = IntValue(value);
    const auto shortKey = key.substr(2);
    const int ceiling = shortKey == L"Boost" ? 6 : shortKey == L"Long" || shortKey == L"Short" ? 5 : 100;
    return number <= ceiling ? number : -1;
}

inline bool CanEdit(std::wstring_view key, std::wstring_view current, const Values& snapshot, bool admin) {
    const auto backend = Writer(key);
    if (backend == Backend::touchpadPreference) return !EditScope(key, snapshot).empty();
    if (current.empty() || (NeedsAdministrator(key, snapshot) && !admin)) return false;
    switch (backend) {
    case Backend::brightness: return IntValue(current) >= 0 && IntValue(current) <= 100;
    case Backend::firmware: return HonorFirmwareReader::WriteRequest(key, current) != 0 &&
        (key != L"screenTouchGate" || !EditScope(key, snapshot).empty());
    case Backend::package: return !Value(snapshot, L"packagePowerSource").empty() && Value(snapshot, key) == current;
    case Backend::factoryScene: return !Value(snapshot, L"factorySceneRaw").empty() &&
        IntValue(Value(snapshot, L"factorySceneSource")) == PackagePowerSource();
    case Backend::fanBoost: return IsCharacterizedHonor() && OnOff(current);
    case Backend::turbo: {
        const auto choices = Value(snapshot, L"planChoices");
        return OnOff(current) && Listed(choices, PlanId(highPerformancePlan)) && Listed(choices, PlanId(balancedPowerPlan));
    }
    case Backend::power: return PowerNumeric(key, current) >= 0 && !Value(snapshot, L"planId").empty();
    case Backend::plan: {
        const auto choices = Value(snapshot, L"planChoices");
        return std::count(choices.begin(), choices.end(), L'\n') > 1 && Listed(choices, current);
    }
    case Backend::graphics: return Value(snapshot, L"gpuCanControl") == L"1" &&
         IntValue(Value(snapshot, L"gpuMin")) >= 0 && IntValue(Value(snapshot, L"gpuMax")) >= 0;
    case Backend::apo:
        if (IsHeadphoneControl(key)) {
            if (Value(snapshot, L"headphoneCanSet") != L"1" || EditScope(key, snapshot).empty()) return false;
            if (key == L"headphoneApo") return HeadphoneFormId(current) >= 0;
            if (key == L"headphoneDtsMode") return DtsOperatingModeId(current) >= 0 && current != L"off";
            return current == L"Spatial" || current == L"Stereo" || current == L"DTS" || current == L"conflict";
        }
        return ApoPresets::Mode(true, current) != 0 && Value(snapshot, L"speakerApoCanSet") == L"1";
    case Backend::mute: return (current == L"on" || current == L"off") && !Value(snapshot, L"audioOutputId").empty();
    case Backend::dts: return (key == L"dts" ? OnOff(current) : current == L"music" || current == L"movie") &&
                              Value(snapshot, L"dtsCanControl") == L"1" && !EditScope(key, snapshot).empty();
    case Backend::privacy: return OnOff(current);
    case Backend::realtekEffects:
        return !EditScope(key, snapshot).empty() && (key == L"callNoise" ? OnOff(current) :
            current == L"SinglePlayer" || current == L"Multiplayer" || current == L"AmbientSound");
    case Backend::reading: return current == L"off" ||
        (current == L"on" && Value(snapshot, L"grayReadingOwned") == L"1");
    case Backend::device: return OnOff(current) && !EditScope(key, snapshot).empty();
    case Backend::screen: {
        if (key == L"panelReadingAuto" || key == L"panelDimming") {
            const auto* capability = key == L"panelReadingAuto" ? L"panelReadingCanSet" : L"panelDimmingCanSet";
            return OnOff(current) && (current == L"on" || Value(snapshot, capability) == L"1");
        }
        if (Value(snapshot, L"displayId").empty()) return false;
        if (key == L"hdr") return OnOff(current);
        if (key == L"hdrApl") return OnOff(current) && SupportsPackageLimitWrites() &&
            panelLut::SupportsNativePresets(Value(snapshot, L"displayId"));
        if (key == L"gamut") return Value(snapshot, L"panelReadingAuto") != L"on" &&
            Value(snapshot, L"gamutCanSet") == L"1" &&
            panelLut::IsFactoryGamut(current) && Listed(Value(snapshot, L"gamutChoices"), current);
        if (key == L"panelEye") return OnOff(current) && Value(snapshot, L"panelCurveCanSet") == L"1";
        if (key == L"panelEyeStrength")
            return IntValue(current) >= 0 && IntValue(current) <= panelLut::eyeLast &&
                Value(snapshot, L"panelCurveCanSet") == L"1";
        if (key == L"panelTemperature")
            return current == L"custom" ? Value(snapshot, L"panelTintCanSet") == L"1" :
                (current == L"normal" || current == L"warm" || current == L"cool") &&
                Value(snapshot, L"panelCurveCanSet") == L"1";
        if (panelLut::TintIndex(key) >= 0)
            return IntValue(current) >= panelLut::tintMinimum && IntValue(current) <= panelLut::tintMaximum &&
                Value(snapshot, L"panelTintCanSet") == L"1";
        if (key == L"panelReading")
            return (current == L"off" || panelLut::ReadingPeriod(current) >= 0) &&
                Value(snapshot, L"panelReadingCanSet") == L"1";
        if (key == L"appearance") return DisplayGamma::Valid(current);
        const auto choices = Value(snapshot, std::wstring(key) + L"Choices");
        return std::count(choices.begin(), choices.end(), L'\n') > 1 && Listed(choices, current) &&
               (key != L"icc" || Value(snapshot, L"iccVerified") == L"1");
    }
    default: return false;
    }
}

struct WriteStep {
    std::function<bool()> unchanged, apply, verified;
    std::function<bool(bool)> restore;
};

inline bool AwaitState(const std::function<bool()>& read) {
    if (read()) return true;
    for (int attempt = 0; attempt < 2; ++attempt) {
        Sleep(85);
        if (read()) return true;
    }
    return false;
}

inline WriteStep SingleStep(const Change& change, const std::function<std::wstring()>& read,
                            const std::function<bool(std::wstring_view)>& write) {
    const auto before = [read, original = change.before] { return read() == original; };
    const auto after = [read, target = change.after] { return read() == target; };
    return {before, [write, change] { return write(change.after); }, after,
        [before, after, write, change](bool partial) {
            if (before()) return true;
            if (!partial && !after()) return false;
            write(change.before);
            return AwaitState(before);
        }};
}

class PowerEdit {
    struct Index {
        bool ac{};
        const GUID* group{};
        GUID setting{};
        DWORD before{}, after{};
        bool attempted{};
    };
public:
    bool Prepare(const Changes& changes, const Values& expected) {
        if (!ActivePlan(plan_) || PlanId(plan_) != Value(expected, L"planId")) return false;
        for (const auto& change : changes) {
            const auto* spec = FindPowerIndex(change.key);
            if (!spec) continue;
            const auto before = PowerNumeric(change.key, change.before), after = PowerNumeric(change.key, change.after);
            Index row;
            if (before < 0 || after < 0 || FAILED(CLSIDFromString(spec->guid, &row.setting))) return false;
            row.ac = change.key.substr(0, 2) == L"ac";
            row.group = std::wstring_view(spec->key).substr(0, 2) == L"dc" ? &display : &processor;
            row.before = static_cast<DWORD>(before);
            row.after = static_cast<DWORD>(after);
            indices_.push_back(row);
        }
        // Re-evaluate each coupled limit against the plan at application time.
        Values planValues;
        ReadPower(planValues);
        if (Value(planValues, L"planId") != PlanId(plan_)) return false;
        for (const auto& change : changes) if (Writer(change.key) == Backend::power) planValues[change.key] = change.after;
        for (const wchar_t* source : {L"ac", L"dc"}) {
            for (const auto& [low, high] : {std::pair{L"Min", L"Max"}, std::pair{L"Min1", L"Max1"},
                                           std::pair{L"ParkMin", L"ParkMax"}, std::pair{L"ParkMin1", L"ParkMax1"}}) {
                const auto min = IntValue(Value(planValues, std::wstring(source) + low));
                const auto max = IntValue(Value(planValues, std::wstring(source) + high));
                if (min >= 0 && max >= 0 && min > max) return false;
            }
        }
        return !indices_.empty();
    }

    bool Matches(bool target) const {
        if (!SamePlan()) return false;
        for (const auto& index : indices_) {
            DWORD actual{};
            if (!Get(index, actual) || actual != (target ? index.after : index.before)) return false;
        }
        return true;
    }

    bool Apply() {
        for (auto& index : indices_) {
            DWORD current{};
            if (!SamePlan() || !Get(index, current) || current != index.before) return false;
            index.attempted = true;
            if (!Set(index, index.after)) return false;
        }
        return SamePlan() && PowerSetActiveScheme(nullptr, &plan_) == ERROR_SUCCESS;
    }

    bool Restore() const {
        bool restored = true, needsApply = false;
        for (auto it = indices_.rbegin(); it != indices_.rend(); ++it) {
            if (!it->attempted) continue;
            DWORD actual{};
            if (!Get(*it, actual)) { restored = false; continue; }
            if (actual == it->before) continue;
            if (actual != it->after || !Set(*it, it->before) || !Get(*it, actual) || actual != it->before)
                restored = false;
            else needsApply = true;
        }
        return (!needsApply || !SamePlan() || PowerSetActiveScheme(nullptr, &plan_) == ERROR_SUCCESS) && restored;
    }

private:
    bool SamePlan() const { GUID now{}; return ActivePlan(now) && now == plan_; }
    bool Get(const Index& row, DWORD& value) const {
        const auto read = row.ac ? PowerReadACValueIndex : PowerReadDCValueIndex;
        return read(nullptr, &plan_, row.group, &row.setting, &value) == ERROR_SUCCESS;
    }
    bool Set(const Index& row, DWORD value) const {
        const auto write = row.ac ? PowerWriteACValueIndex : PowerWriteDCValueIndex;
        return write(nullptr, &plan_, row.group, &row.setting, value) == ERROR_SUCCESS;
    }
    GUID plan_{};
    std::vector<Index> indices_;
};

enum class WriteResult { verified, conflict, failedRestored, rollbackUnconfirmed, cameraInUse };

inline HeadphoneEffectsState HeadphoneEditTarget(const Change& change, HeadphoneEffectsState before,
                                                const Values& expected) {
    const auto restore = Value(expected, L"headphoneRestoreHisten");
    if (!restore.empty()) return {IntValue(restore), DtsOperatingModeId(Value(expected, L"headphoneRestoreDts"))};
    if (change.key == L"headphoneApo") return {HeadphoneFormId(change.after), dtsOffMode};
    if (change.key == L"headphoneDtsMode") return {0, DtsOperatingModeId(change.after)};
    if (change.after == L"Stereo") return {5, dtsOffMode};
    if (change.after == L"Spatial") return {before.histen >= 1 && before.histen <= 4 ? before.histen : 1, dtsOffMode};
    if (change.after == L"DTS") return {0, before.dts != dtsOffMode ? before.dts : dtsAutomaticMode};
    return {};
}

inline WriteResult ApplySettings(const Changes& changes, const Values& expected) {
    if (changes.empty()) return WriteResult::conflict;
    const bool sceneChange = changes.size() == 1 && changes.front().key == L"factoryScene";
    if (!sceneChange && std::any_of(changes.begin(), changes.end(), [](const auto& row) {
            return row.key == L"factoryScene";
        })) return WriteResult::conflict;
    const bool admin = HasAdministratorToken();
    const auto includes = [&](Backend backend) {
        return std::any_of(changes.begin(), changes.end(), [&](const auto& row) { return Writer(row.key) == backend; });
    };
    WriteLock transaction(settingsApplyMutex);
    const bool hasTurbo = includes(Backend::turbo);
    const bool hasPackage = includes(Backend::package);
    const auto firmwareLock = includes(Backend::firmware) || hasTurbo || hasPackage || sceneChange ? std::make_unique<WriteLock>(L"Local\\HonorDeviceControls") : nullptr;
    const auto powerLock = includes(Backend::power) || includes(Backend::plan) || hasTurbo || hasPackage || sceneChange ?
        std::make_unique<WriteLock>(systemPolicyMutex) : nullptr;
    const auto cameraLock = std::any_of(changes.begin(), changes.end(), [](const auto& row) {
        return row.key == L"camera" || row.key == L"cameraDesktop" || row.key == L"honorCamera" || row.key == L"cameraDevice";
    }) ? std::make_unique<WriteLock>(L"Local\\HonorCameraSettings") : nullptr;
    if (!transaction.Locked() || (firmwareLock && !firmwareLock->Locked()) ||
        (powerLock && !powerLock->Locked()) || (cameraLock && !cameraLock->Locked()))
        return WriteResult::conflict;
    for (const auto& row : changes) if (!CanEdit(row.key, row.before, expected, admin)) return WriteResult::conflict;
    const auto changesKey = [&](std::wstring_view key) {
        return std::any_of(changes.begin(), changes.end(), [&](const auto& row) { return row.key == key; });
    };
    const bool modeChange = changesKey(L"refresh") || changesKey(L"hdr") || changesKey(L"icc");
    const bool hasCurve = std::any_of(changes.begin(), changes.end(), [](const auto& row) {
        return panelLut::IsCurveSetting(row.key);
    });
    if ((changesKey(L"appearance") && (modeChange || changesKey(L"gamut"))) ||
        (changesKey(L"gamut") && (modeChange || changesKey(L"grayReading"))) ||
        (changesKey(L"panelReadingAuto") && (modeChange || changesKey(L"panelReading") || changesKey(L"gamut"))) ||
        ((hasCurve || changesKey(L"panelReading")) &&
         (modeChange || changesKey(L"appearance") || changesKey(L"gamut") || changesKey(L"grayReading"))) ||
        (changesKey(L"icc") && changesKey(L"hdr")) ||
        (changesKey(L"plan") && includes(Backend::power)) ||
        (hasTurbo && (includes(Backend::plan) || includes(Backend::power) || hasPackage)) ||
        (hasPackage && (includes(Backend::plan) || includes(Backend::power)))) return WriteResult::conflict;

    if (std::count_if(changes.begin(), changes.end(), [](const auto& row) {
            return IsHeadphoneControl(row.key);
        }) > 1) return WriteResult::conflict;

    std::vector<WriteStep> steps;
    bool cameraVeto{};
    GUID eppPlan{};
    auto eppBefore = noEppPreferences, eppAfter = noEppPreferences;
    if (sceneChange || std::any_of(changes.begin(), changes.end(), [](const auto& row) { return EppSlot(row.key) >= 0; })) {
        if (FAILED(CLSIDFromString(Value(expected, L"planId").c_str(), &eppPlan))) return WriteResult::conflict;
        eppBefore = eppAfter = ReadEppPreferences(eppPlan);
        for (const auto& row : changes) {
            const int slot = EppSlot(row.key);
            if (slot < 0) continue;
            const int value = PowerNumeric(row.key, row.after);
            if (value < 0 || value > 100) return WriteResult::conflict;
            eppAfter[slot] = static_cast<BYTE>(value);
        }
    }
    if (includes(Backend::power)) {
        auto power = std::make_shared<PowerEdit>();
        if (!power->Prepare(changes, expected)) return WriteResult::conflict;
        steps.push_back({[power] { return power->Matches(false); }, [power] { return power->Apply(); },
                         [power] { return power->Matches(true); }, [power](bool) { return power->Restore(); }});
    }
    if (sceneChange) {
        if (FanBoostActive()) return WriteResult::conflict;
        const auto& row = changes.front();
        auto control = std::make_shared<FactorySceneControl>();
        FactorySceneState before, after;
        if (!control->Open() || control->Plan() != Value(expected, L"planId") ||
            control->Source() != IntValue(Value(expected, L"factorySceneSource")) ||
            !control->Read(before) || before.Key() != Value(expected, L"factorySceneRaw") ||
            before.Mode(control->Source()) != row.before) return WriteResult::conflict;
        const auto undo = Value(expected, L"factorySceneUndo");
        if (!undo.empty()) {
            if (!after.Parse(undo) || after.itm != before.itm) return WriteResult::conflict;
        } else {
            const auto found = std::find_if(std::begin(factorySceneProfiles), std::end(factorySceneProfiles), [&](const auto& profile) {
                return profile.source == control->Source() && row.after == profile.id;
            });
            if (found == std::end(factorySceneProfiles)) return WriteResult::conflict;
            after = FactorySceneState::FromProfile(*found, before.itm);
        }
        if (after.Mode(control->Source()) != row.after) return WriteResult::conflict;
        // Choosing a scene hands its current AC or DC settings back to that scene.
        const size_t first = control->Source() ? 0 : 2;
        eppAfter[first] = eppAfter[first + 1] = eppUnset;
        const auto matches = [control](const FactorySceneState& desired) {
            FactorySceneState live;
            return control->Read(live) && live == desired;
        };
        steps.push_back({[matches, before] { return matches(before); },
            [control, before, after] { return control->Write(before, after); },
            [matches, after] { return matches(after); },
            [control, matches, before, after](bool partial) {
                FactorySceneState live;
                if (!control->Read(live)) return false;
                if (live == before) return true;
                if (!partial && !(live == after)) return false;
                if (live.itm != before.itm || (live.epo != before.epo && live.epo != after.epo) ||
                    (live.fan != before.fan && live.fan != after.fan)) return false;
                for (size_t i = 0; i < live.epp.size(); ++i)
                    if (live.epp[i] != before.epp[i] && live.epp[i] != after.epp[i]) return false;
                return control->Write(live, before) && AwaitState([matches, before] { return matches(before); });
            }});
    }
    if (firmwareLock && !sceneChange) {
        auto firmware = std::make_shared<HonorFirmwareReader>();
        if (!IsCharacterizedHonor() || FAILED(firmware->Open())) return WriteResult::conflict;
        if (hasPackage) {
            const int source = IntValue(Value(expected, L"packagePowerSource"));
            PackageLimits before;
            if (!SupportsPackageLimitWrites() || PackagePowerSource() != source ||
                !firmware->ReadPackageLimits(before) || !before.WithinFactoryRange(source) ||
                PackageLimits::Watts(before.sustained) != Value(expected, L"firmwarePl1") ||
                PackageLimits::Watts(before.burst) != Value(expected, L"firmwarePl2")) return WriteResult::conflict;
            auto after = before;
            for (const auto& row : changes) if (Writer(row.key) == Backend::package) {
                const int watts = IntValue(row.after);
                if (watts < 0 || watts > 40) return WriteResult::conflict;
                (row.key == L"firmwarePl1" ? after.sustained : after.burst) = watts * 8;
            }
            if (!after.WithinFactoryRange(source)) return WriteResult::conflict;
            const auto matches = [firmware, source](const PackageLimits& requested) {
                PackageLimits live;
                return PackagePowerSource() == source && firmware->ReadPackageLimits(live) && live == requested;
            };
            steps.push_back({[matches, before] { return matches(before); },
                [firmware, after, source] { return firmware->WritePackageLimits(after, source); },
                [matches, after] { return matches(after); },
                [firmware, matches, before, after, source](bool partial) {
                    if (matches(before)) return true;
                    if (!partial && !matches(after)) return false;
                    if (!firmware->WritePackageLimits(before, source)) return false;
                    return AwaitState([matches, before] { return matches(before); });
                }});
        }
        for (const auto& row : changes) if (Writer(row.key) == Backend::turbo) {
            if (!OnOff(row.after)) return WriteResult::conflict;
            const auto before = row.before == L"on" ? turboPerformance : turboBalanced;
            const auto after = row.after == L"on" ? turboPerformance : turboBalanced;
            const auto plans = AvailablePowerPlans();
            if (!plans.count(PlanId(before.plan)) || !plans.count(PlanId(after.plan))) return WriteResult::conflict;
            const auto matches = [firmware](const TurboPolicy& requested) {
                TurboPolicy live;
                return firmware->ReadTurbo(live) && live == requested;
            };
            steps.push_back({[matches, before] { return matches(before); },
                [firmware, after] { return firmware->WriteTurbo(after); },
                [matches, after] { return matches(after); },
                [firmware, matches, before, after](bool partial) {
                    TurboPolicy live;
                    if (!firmware->ReadTurbo(live)) return false;
                    if (live == before) return true;
                    if (!partial && !(live == after)) return false;
                    if ((live.itm != before.itm && live.itm != after.itm) ||
                        (live.epo != before.epo && live.epo != after.epo) ||
                        (live.plan != before.plan && live.plan != after.plan)) return false;
                    firmware->WriteTurbo(before);
                    return AwaitState([matches, before] { return matches(before); });
                }});
        }
        for (const auto& row : changes) if (Writer(row.key) == Backend::firmware) {
            if (!HonorFirmwareReader::WriteRequest(row.key, row.after) ||
                (row.key == L"smartFan" && FanBoostActive())) return WriteResult::conflict;
            if (row.key == L"screenTouchGate") {
                Values devices;
                ReadBuiltInDevices(devices);
                if (Value(devices, L"screenTouchId") != EditScope(row.key, expected)) return WriteResult::conflict;
            }
            steps.push_back(SingleStep(row, [firmware, key = row.key] {
                if (key == L"screenTouchGate") return firmware->ReadTouchscreenGate();
                if (key == L"smartFan") return firmware->ReadSmartFan();
                if (key == L"fnPriority" || key == L"keyboardTimeout") return firmware->ReadKeyboardOption(key);
                Values values;
                firmware->ReadControls(values);
                return Value(values, key);
            }, [firmware, key = row.key](std::wstring_view value) { return firmware->WriteControl(key, value); }));
        }
    }
    if (includes(Backend::graphics)) {
        auto graphics = std::make_shared<IgclFrequencyReader>();
        bool control{};
        auto core = graphics->Core(control);
        IgclFrequencyRange before, after;
        if (!control || !graphics->ReadRange(core, before) ||
            IgclFrequencyReader::Frequency(before.min) != Value(expected, L"gpuMin") ||
            IgclFrequencyReader::Frequency(before.max) != Value(expected, L"gpuMax"))
            return WriteResult::conflict;
        after = before;
        for (const auto& row : changes) if (Writer(row.key) == Backend::graphics) {
            if (!graphics->ResolveClock(core, row.after, row.key == L"gpuMin" ? after.min : after.max))
                return WriteResult::conflict;
        }
        if (after.min > after.max) return WriteResult::conflict;
        const auto matches = [graphics, core](IgclFrequencyRange target) {
            IgclFrequencyRange live;
            return graphics->ReadRange(core, live) &&
                   IgclFrequencyReader::Frequency(live.min) == IgclFrequencyReader::Frequency(target.min) &&
                   IgclFrequencyReader::Frequency(live.max) == IgclFrequencyReader::Frequency(target.max);
        };
        steps.push_back({[matches, before] { return matches(before); },
                         [graphics, core, after] { return graphics->SetRange(core, after); },
                         [matches, after] { return matches(after); },
                         [matches, graphics, core, before, after](bool partial) {
                             if (matches(before)) return true;
                             if (!partial && !matches(after)) return false;
                             graphics->SetRange(core, before);
                             return AwaitState([matches, before] { return matches(before); });
                         }});
    }
    bool curvePrepared{};
    std::wstring savedPanel, savedGamut;
    for (const auto& row : changes) {
        if (Writer(row.key) == Backend::plan) {
            if (!Listed(Value(expected, L"planChoices"), row.after)) return WriteResult::conflict;
            steps.push_back(SingleStep(row, [] {
                GUID active{};
                return ActivePlan(active) ? PlanId(active) : L"";
            }, [](std::wstring_view value) {
                const std::wstring id(value);
                GUID target{};
                return AvailablePowerPlans().count(id) && SUCCEEDED(CLSIDFromString(id.c_str(), &target)) &&
                       PowerSetActiveScheme(nullptr, &target) == ERROR_SUCCESS;
            }));
        } else if (row.key == L"fanBoost") {
            if (!IsCharacterizedHonor() || !OnOff(row.after)) return WriteResult::conflict;
            steps.push_back(SingleStep(row, [] { return FanBoostActive() ? L"on" : L"off"; },
                [](std::wstring_view value) { return SetFanBoost(value == L"on"); }));
        } else if (row.key == L"hdrApl") {
            if (!OnOff(row.after)) return WriteResult::conflict;
            steps.push_back(SingleStep(row, [] { return HdrAplActive() ? L"on" : L"off"; },
                [](std::wstring_view value) { return SetHdrApl(value == L"on"); }));
        } else if (row.key == L"panelReadingAuto" || row.key == L"panelDimming") {
            if (!OnOff(row.after)) return WriteResult::conflict;
            const bool reading = row.key == L"panelReadingAuto";
            steps.push_back(SingleStep(row, [reading] {
                return (reading ? PanelReadingScheduleActive() : DynamicDimmingActive()) ? L"on" : L"off";
            }, [reading](std::wstring_view value) {
                return reading ? SetPanelReadingSchedule(value == L"on") : SetDynamicDimming(value == L"on");
            }));
        } else if (panelLut::IsCurveSetting(row.key)) {
            // The display settings share a single output LUT.
            if (curvePrepared) continue;
            curvePrepared = true;
            const auto id = Value(expected, L"displayId");
            if (!panelLut::SupportsNativePresets(id)) return WriteResult::conflict;
            const auto matchesPanel = [id](InternalDisplay& panel) {
                return panel.Open() && panel.id == id && panel.Hdr() == L"off";
            };
            InternalDisplay current;
            if (!matchesPanel(current)) return WriteResult::conflict;
            panelLut::Reader driver;
            const auto original = std::make_shared<const std::vector<double>>(driver.ReadRgbCurve(current.path.targetInfo.id));
            panelLut::CurveMode active;
            if (!driver.HasSetter()) return WriteResult::conflict;
            const bool preset = panelLut::IdentifyCurve(*original, active);
            std::array<double, 3> rgb{};
            const bool recognizedTint = panelLut::IdentifyTint(*original, rgb);
            if (!preset && !recognizedTint) return WriteResult::conflict;
            const auto snapshotTint = Value(expected, L"panelTintExact");
            if (!snapshotTint.empty() && (!recognizedTint || panelLut::EncodeTint(rgb) != snapshotTint))
                return WriteResult::conflict;
            std::array<double, 3> restoredTint{};
            const bool restoringTint = panelLut::DecodeTint(Value(expected, L"panelRestoreCurve"), restoredTint);
            bool tintEdited{}, presetEdited{};
            auto next = active;
            const int savedPosition = panelLut::SavedEyePosition();
            if (!active.eye) next.eyePosition = savedPosition;
            for (const auto& choice : changes) {
                if (choice.key == L"panelEye") {
                    presetEdited = true;
                    if (!preset || choice.before != (active.eye ? L"on" : L"off") || !OnOff(choice.after))
                        return WriteResult::conflict;
                    next.eye = choice.after == L"on";
                }
                if (choice.key == L"panelEyeStrength") {
                    presetEdited = true;
                    const int position = IntValue(choice.after);
                    if (!active.eye || IntValue(choice.before) != active.eyePosition ||
                        position < 0 || position > panelLut::eyeLast) return WriteResult::conflict;
                    next.eyePosition = position >= 249 && position <= 257 ? 253 : position;
                }
                if (choice.key == L"panelTemperature") {
                    presetEdited = true;
                    const auto liveMode = preset ? panelLut::TemperatureName(active.temperature) : L"custom";
                    if (choice.before != liveMode) return WriteResult::conflict;
                    if (choice.after == L"normal") next.temperature = panelLut::Temperature::normal;
                    else if (choice.after == L"warm") next.temperature = panelLut::Temperature::warm;
                    else if (choice.after == L"cool") next.temperature = panelLut::Temperature::cool;
                    else if (!restoringTint || choice.after != L"custom") return WriteResult::conflict;
                }
                const int channel = panelLut::TintIndex(choice.key);
                if (channel >= 0) {
                    tintEdited = true;
                    const int gain = IntValue(choice.after);
                    if (!recognizedTint || choice.before != panelLut::TintValue(rgb[channel]) ||
                        gain < panelLut::tintMinimum || gain > panelLut::tintMaximum) return WriteResult::conflict;
                    if (restoringTint && panelLut::TintValue(restoredTint[channel]) != choice.after)
                        return WriteResult::conflict;
                    rgb[channel] = gain / 1000.0;
                }
            }
            if (tintEdited && presetEdited) return WriteResult::conflict;
            const auto desired = std::make_shared<const std::vector<double>>(
                restoringTint ? panelLut::RgbCurve(restoredTint) :
                tintEdited ? panelLut::RgbCurve(rgb) : panelLut::PresetCurve(next));
            const auto matches = [matchesPanel](const auto& curve) {
                InternalDisplay panel;
                return matchesPanel(panel) &&
                    panelLut::SameCurve(panelLut::Reader().ReadRgbCurve(panel.path.targetInfo.id), *curve);
            };
            const auto send = [matchesPanel](const auto& curve) {
                InternalDisplay panel;
                return matchesPanel(panel) && panelLut::Reader().WriteRgbCurve(panel.path.targetInfo.id, *curve) == 0;
            };
            steps.push_back({[matches, original] { return matches(original); },
                [send, desired] { return send(desired); }, [matches, desired] { return matches(desired); },
                [matches, send, original, desired](bool partial) {
                    if (matches(original)) return true;
                    if (!partial && !matches(desired)) return false;
                    send(original);
                    return AwaitState([matches, original] { return matches(original); });
                }});
            if (active.eye && !next.eye && savedPosition != active.eyePosition) {
                const auto remember = [&](int position) { return panelLut::SavedEyePosition() == position; };
                const int position = active.eyePosition;
                steps.push_back({[remember, savedPosition] { return remember(savedPosition); },
                    [position] { return panelLut::SaveEyePosition(position); },
                    [remember, position] { return remember(position); },
                    [remember, savedPosition](bool) {
                        return remember(savedPosition) || panelLut::SaveEyePosition(savedPosition);
                    }});
            }
        } else if (row.key == L"gamut" || row.key == L"panelReading") {
            const bool reading = row.key == L"panelReading";
            const auto id = Value(expected, L"displayId");
            if (PanelReadingScheduleActive()) return WriteResult::conflict;
            if (panelLut::SupportsNativePresets(id)) {
                if (!savedPanel.empty()) return WriteResult::conflict;
                savedPanel = id;
                savedGamut = reading && row.after == L"off" ? L"sRGB" : row.after;
            }
            const int nextPeriod = reading ? panelLut::ReadingPeriod(row.after) : -1;
            if (row.before == row.after || (reading ? (row.after != L"off" && nextPeriod < 0) ||
                !panelLut::SupportsNativePresets(id) : !IsCharacterizedHonor() ||
                !Listed(Value(expected, L"gamutChoices"), row.after))) return WriteResult::conflict;
            const auto matchesPanel = [id](InternalDisplay& panel) {
                return panel.Open() && panel.id == id && panel.IsSdr();
            };
            InternalDisplay current;
            if (!matchesPanel(current)) return WriteResult::conflict;
            const UINT32 target = current.path.targetInfo.id;
            panelLut::Reader driver;
            const bool characterizedPanel = panelLut::SupportsNativePresets(id);
            bool originalDefault{};
            auto original = std::make_shared<const std::vector<panelLut::Sample>>(
                driver.Read(target, characterizedPanel ? &originalDefault : nullptr));
            if (!driver.HasSetter()) return WriteResult::conflict;
            std::vector<panelLut::Sample> next;
            const bool desiredDefault = !reading && row.after == panelLut::nativeGamut;
            if (reading) {
                auto base = panelLut::ReadingBase();
                if (row.before == L"off") {
                    if (!panelLut::Matches(*original, base)) return WriteResult::conflict;
                } else if (panelLut::IdentifyReading(*original) != panelLut::ReadingPeriod(row.before)) {
                    return WriteResult::conflict;
                }
                next = nextPeriod < 0 ? std::move(base) : panelLut::ReadingCube(nextPeriod);
            } else {
                const bool bundled = panelLut::HasBundledCalibration(id);
                const auto preset = originalDefault ? panelLut::NativeProfile(bundled) : panelLut::Identify(*original, bundled);
                if (preset.label != row.before || (desiredDefault && !characterizedPanel)) return WriteResult::conflict;
                if (!desiredDefault) next = preset.SamplesFor(row.after);
            }
            if (!desiredDefault && next.empty()) return WriteResult::conflict;
            auto desired = std::make_shared<const std::vector<panelLut::Sample>>(std::move(next));
            const auto matches = [matchesPanel](const auto& samples, bool expectDefault) {
                InternalDisplay panel;
                if (!matchesPanel(panel)) return false;
                bool liveDefault{};
                const auto live = panelLut::Reader().Read(panel.path.targetInfo.id, expectDefault ? &liveDefault : nullptr);
                return expectDefault ? liveDefault : panelLut::Matches(live, *samples);
            };
            const auto send = [matchesPanel](const auto& samples, bool useDefault) {
                InternalDisplay panel;
                if (!matchesPanel(panel)) return false;
                panelLut::Reader writer;
                const auto target = panel.path.targetInfo.id;
                return (useDefault ? writer.RestoreDefault(target) : writer.Write(target, *samples)) == 0;
            };
            const auto before = [matches, original, originalDefault] { return matches(original, originalDefault); };
            const auto after = [matches, desired, desiredDefault] { return matches(desired, desiredDefault); };
            steps.push_back({before, [send, desired, desiredDefault] { return send(desired, desiredDefault); }, after,
                [before, after, send, original, originalDefault](bool partial) {
                    if (before()) return true;
                    if (!partial && !after()) return false;
                    send(original, originalDefault);
                    return AwaitState(before);
                }});
        } else if (Writer(row.key) == Backend::screen) {
            const auto id = Value(expected, L"displayId");
            const auto scope = Value(expected, L"iccScope");
            const auto key = row.key;
            const bool mode = key == L"refresh";
            const bool hdr = key == L"hdr";
            const bool gamma = key == L"appearance";
            if (mode ? !Listed(Value(expected, L"refreshChoices"), row.after) :
                hdr ? !OnOff(row.after) : gamma ? !DisplayGamma::Valid(row.after) :
                !Listed(Value(expected, L"iccChoices"), row.after)) return WriteResult::conflict;
            steps.push_back(SingleStep(row, [id, scope, mode, hdr, gamma] {
                InternalDisplay panel;
                if (!panel.Open() || panel.id != id) return std::wstring{};
                if (mode) return panel.Refresh();
                if (hdr) return panel.Hdr();
                if (gamma) return DisplayGamma().Read(panel);
                const ColorProfiles profiles(panel);
                return profiles.Scope() == scope ? profiles.Read() : L"";
            }, [id, scope, mode, hdr, gamma](std::wstring_view value) {
                InternalDisplay panel;
                if (!panel.Open() || panel.id != id) return false;
                if (mode) return panel.SetRefresh(IntValue(value));
                if (hdr) return panel.SetHdr(value == L"on");
                if (gamma) return DisplayGamma().Write(panel, value);
                const ColorProfiles profiles(panel);
                return profiles.Scope() == scope && profiles.Write(std::wstring(value));
            }));
        } else if (Writer(row.key) == Backend::realtekEffects) {
            const auto id = EditScope(row.key, expected);
            const auto flow = row.key == L"micScene" ? eCapture : eRender;
            steps.push_back(SingleStep(row, [id, flow] {
                const RealtekEffects audio(flow);
                return audio.Identity() == id ? audio.Read() : std::wstring{};
            }, [id, flow](std::wstring_view value) {
                const RealtekEffects audio(flow);
                return audio.Identity() == id && audio.Write(value);
            }));
        } else if (Writer(row.key) == Backend::reading) {
            if (!OnOff(row.after)) return WriteResult::conflict;
            steps.push_back(SingleStep(row, [] { return DesktopReadingMode().Read(); },
                [](std::wstring_view value) { return SetDesktopReadingMode(value == L"on"); }));
        } else if (Writer(row.key) == Backend::privacy) {
            if (!OnOff(row.after)) return WriteResult::conflict;
            steps.push_back(SingleStep(row, [key = row.key] { return ReadCameraConsent(key); },
                [key = row.key](std::wstring_view value) { return WriteCameraConsent(key, value == L"on"); }));
        } else if (Writer(row.key) == Backend::device) {
            if (!OnOff(row.after)) return WriteResult::conflict;
            const auto id = EditScope(row.key, expected);
            const auto read = [key = row.key, id] {
                Values live;
                ReadBuiltInDevices(live);
                return EditScope(key, live) == id ? Value(live, key) : L"";
            };
            steps.push_back(SingleStep(row, read, [id, read, key = row.key, &cameraVeto](std::wstring_view value) {
                if (!OnOff(read())) return false;
                const auto result = WriteBuiltInDevice(id, value == L"on");
                if (key == L"cameraDevice" && value == L"off" && result == CR_REMOVE_VETOED) cameraVeto = true;
                return result == CR_SUCCESS;
            }));
        } else if (Writer(row.key) == Backend::apo) {
            auto presets = std::make_shared<ApoPresets>();
            if (IsHeadphoneControl(row.key)) {
                const auto endpoint = EditScope(row.key, expected);
                const auto read = [presets, endpoint] { return ReadHeadphoneEffects(endpoint, *presets); };
                const auto write = [presets, endpoint](HeadphoneEffectsState state) {
                    return WriteHeadphoneEffects(endpoint, *presets, state);
                };
                const auto before = read();
                if (!presets->CanSet(false) || !before.Valid() || before.ValueFor(row.key) != row.before ||
                    std::to_wstring(before.histen) != Value(expected, L"headphoneHistenRaw") ||
                    DtsOperatingModeKey(before.dts) != Value(expected, L"headphoneOperatingMode"))
                    return WriteResult::conflict;
                const auto after = HeadphoneEditTarget(row, before, expected);
                if (!after.Valid() || after.ValueFor(row.key) != row.after) return WriteResult::conflict;
                steps.push_back({[read, before] { return read() == before; }, [write, after] { return write(after); },
                    [read, after] { return read() == after; },
                    [read, write, before, after](bool partial) {
                        const auto live = read();
                        if (live == before) return true;
                        if (!live.Valid() || (!partial && !(live == after)) ||
                            (live.histen != before.histen && live.histen != after.histen) ||
                            (live.dts != before.dts && live.dts != after.dts)) return false;
                        write(before);
                        return AwaitState([read, before] { return read() == before; });
                    }});
                continue;
            }
            if (!presets->CanSet(true) || !ApoPresets::Mode(true, row.after)) return WriteResult::conflict;
            steps.push_back(SingleStep(row, [presets] { return presets->Read(true); },
                                       [presets](std::wstring_view choice) { return presets->Set(true, choice); }));
        } else if (Writer(row.key) == Backend::brightness) {
            const int target = IntValue(row.after);
            auto monitor = std::make_shared<Brightness>();
            if (target < 0 || target > 100 || !monitor->Connect()) return WriteResult::conflict;
            steps.push_back(SingleStep(row, [monitor] {
                const int actual = monitor->Read();
                return actual < 0 ? std::wstring{} : std::to_wstring(actual);
            }, [monitor](std::wstring_view value) { return monitor->Write(IntValue(value)); }));
        } else if (Writer(row.key) == Backend::mute || Writer(row.key) == Backend::dts) {
            if (row.key == L"dtsMode" ? row.after != L"music" && row.after != L"movie" : !OnOff(row.after))
                return WriteResult::conflict;
            ComPtr<IMMDeviceEnumerator> enumerator;
            ComPtr<IMMDevice> output;
            ComPtr<IAudioEndpointVolume> volume;
            const auto endpoint = Value(expected, L"audioOutputId");
            if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&enumerator))) ||
                FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &output)) ||
                PlaybackIdentity(output.Get()) != endpoint) return WriteResult::conflict;
            const auto sameEndpoint = [enumerator, endpoint] {
                ComPtr<IMMDevice> live;
                return SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &live)) &&
                       PlaybackIdentity(live.Get()) == endpoint;
            };
            if (Writer(row.key) == Backend::dts) {
                steps.push_back(SingleStep(row, [sameEndpoint, output, key = row.key] {
                    Values values;
                    if (sameEndpoint()) ReadDts(values, output.Get());
                    return Value(values, key);
                }, [sameEndpoint, output, key = row.key](std::wstring_view target) {
                    Values values;
                    if (sameEndpoint()) ReadDts(values, output.Get(), key, target);
                    return Value(values, L"dtsWriteAck") == L"1";
                }));
                continue;
            }
            if (FAILED(output->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                        reinterpret_cast<void**>(volume.GetAddressOf())))) return WriteResult::conflict;
            steps.push_back(SingleStep(row, [sameEndpoint, volume] {
                BOOL mute{};
                return sameEndpoint() && SUCCEEDED(volume->GetMute(&mute)) ? (mute ? L"on" : L"off") : L"";
            }, [sameEndpoint, volume](std::wstring_view value) {
                return sameEndpoint() && SUCCEEDED(volume->SetMute(value == L"on", nullptr));
            }));
        }
    }
    if (includes(Backend::touchpadPreference)) {
        const auto path = TouchpadPreferenceDevice();
        if (path.empty() || path != Value(expected, L"touchpadPreferenceDevice")) return WriteResult::conflict;
        for (const auto& row : changes) {
            const auto* entry = FindTouchpadPreference(row.key);
            if (!entry) continue;
            if (TouchpadPreferenceValue(*entry, row.after) < 0) return WriteResult::conflict;
            const auto before = [entry, row] { return ReadTouchpadPreference(*entry) == row.before; };
            const auto after = [entry, row] { return ReadTouchpadPreference(*entry) == row.after; };
            auto sent = std::make_shared<bool>(false);
            steps.push_back({before, [path, entry, row, sent] {
                return WriteTouchpadPreference(path, *entry, row.after, *sent);
            }, after, [path, entry, row, sent, before, after](bool partial) {
                if (!*sent) return before();
                // An unset preference provides no previous value to send to the device.
                if (row.before.empty()) return false;
                if (!before() && !after()) return false;
                if (!partial && !after()) return false;
                bool restored{};
                return WriteTouchpadPreference(path, *entry, row.before, restored) && before();
            }});
        }
    }
    if (eppBefore != eppAfter) {
        const auto before = [eppPlan, eppBefore] { return ReadEppPreferences(eppPlan) == eppBefore; };
        const auto after = [eppPlan, eppAfter] { return ReadEppPreferences(eppPlan) == eppAfter; };
        steps.push_back({before, [eppPlan, eppAfter] { return SaveEppPreferences(eppPlan, eppAfter); },
            after, [eppPlan, eppBefore, before, after](bool) {
                return before() || (after() && SaveEppPreferences(eppPlan, eppBefore) && before());
            }});
    }
    for (const auto& step : steps) if (!step.unchanged()) return WriteResult::conflict;

    size_t applied{};
    const auto rollback = [&](bool failedStep) {
        bool restored = true;
        if (failedStep) restored = steps[applied].restore(true);
        while (applied) restored = steps[--applied].restore(false) && restored;
        return restored ? WriteResult::failedRestored : WriteResult::rollbackUnconfirmed;
    };
    for (const auto& step : steps) {
        if (!step.unchanged()) return applied ? rollback(false) : WriteResult::conflict;
        if (!step.apply() || !AwaitState(step.verified)) {
            const auto result = rollback(true);
            return result == WriteResult::failedRestored && cameraVeto ? WriteResult::cameraInUse : result;
        }
        ++applied;
    }
    for (const auto& step : steps) if (!step.verified()) return rollback(false);
    if (!savedPanel.empty() && !SavePanelPreference(savedPanel, savedGamut)) return rollback(false);
    if (modeChange) {
        if (const auto message = PanelConfigurationChangedMessage()) PostMessageW(HWND_BROADCAST, message, 0, 0);
    }
    return WriteResult::verified;
}
}

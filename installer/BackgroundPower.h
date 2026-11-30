#pragma once

#include <cstring>
#include "NativeEppPreferences.h"

namespace background {

class EppRecovery {
public:
    static constexpr UINT_PTR timer = 2;
    ~EppRecovery() { Stop(); }

    void Start(HWND window) {
        window_ = window;
        sourceNotice_ = RegisterPowerSettingNotification(window_, &devices::sourceNotice, DEVICE_NOTIFY_WINDOW_HANDLE);
        planNotice_ = RegisterPowerSettingNotification(window_, &devices::planNotice, DEVICE_NOTIFY_WINDOW_HANDLE);
        Observe(true);
    }

    void Stop() {
        if (!window_) return;
        Cancel();
        if (sourceNotice_) UnregisterPowerSettingNotification(sourceNotice_);
        if (planNotice_) UnregisterPowerSettingNotification(planNotice_);
        window_ = nullptr;
    }

    void PowerEvent(WPARAM event, LPARAM param) {
        if (event == PBT_APMSUSPEND) {
            Cancel();
        } else if (event == PBT_APMRESUMEAUTOMATIC) {
            Observe(true);
        } else if (event == PBT_POWERSETTINGCHANGE && param) {
            const auto& notice = *reinterpret_cast<const POWERBROADCAST_SETTING*>(param);
            if (notice.PowerSetting == devices::sourceNotice && notice.DataLength == sizeof(DWORD)) {
                DWORD source{};
                std::memcpy(&source, notice.Data, sizeof(source));
                if (source > 1 || (source == 0 ? 1 : 0) != source_) Observe(false);
            }
            if (notice.PowerSetting == devices::planNotice && notice.DataLength == sizeof(GUID)) {
                GUID plan{};
                std::memcpy(&plan, notice.Data, sizeof(plan));
                if (plan != plan_) Observe(false);
            }
            if (notice.PowerSetting == devices::sessionDisplayNotice && notice.DataLength == sizeof(DWORD)) {
                DWORD display{};
                std::memcpy(&display, notice.Data, sizeof(display));
                if (display == 0) displayWasOff_ = true;
                if (display == 1) Observe(std::exchange(displayWasOff_, false) && !due_);
            }
        }
    }

    void Dispatch() {
        if (!due_ || GetTickCount64() < due_) return;
        Cancel();
        DWORD session{};
        if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) || session != WTSGetActiveConsoleSessionId()) return;
        if (Observe(false)) return;
        const auto result = devices::RecoverEpp(plan_, source_);
        if (result == devices::EppRecoveryResult::restored) {
            if (const auto message = devices::EppRestoredMessage()) PostMessageW(HWND_BROADCAST, message, 0, 0);
        }
        // A single transition gets two delayed checks for a late policy rewrite.
        // Re-activating the same GUID is ignored, including notifications caused by this write.
        constexpr UINT delays[]{2600, 4200};
        if (round_ < std::size(delays)) Arm(delays[round_++]);
    }

private:
    bool Observe(bool force) {
        const int source = devices::CurrentPowerSource();
        GUID plan{};
        if (source < 0 || !devices::ActivePlan(plan)) {
            Cancel();
            source_ = -1;
            return true;
        }
        if (!force && source == source_ && plan == plan_) return false;
        source_ = source;
        plan_ = plan;
        round_ = 0;
        Cancel();
        if (devices::ReadEppPreferences(plan_) != devices::noEppPreferences) Arm(1200);
        return true;
    }

    void Arm(UINT delay) {
        if (SetCoalescableTimer(window_, timer, delay, nullptr, 100)) due_ = GetTickCount64() + delay;
    }

    void Cancel() {
        if (due_) KillTimer(window_, timer);
        due_ = 0;
    }

    HWND window_{};
    HPOWERNOTIFY sourceNotice_{}, planNotice_{};
    GUID plan_{};
    int source_{-1};
    size_t round_{};
    ULONGLONG due_{};
    bool displayWasOff_{};
};

}

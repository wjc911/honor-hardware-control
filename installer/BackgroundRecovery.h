#pragma once

#include <atomic>
#include <wtsapi32.h>

#pragma comment(lib, "wtsapi32.lib")

#include "NativeDisplayRecovery.h"
#include "NativeFirmwareState.h"
#include "NativePeripheralState.h"

namespace background {

inline constexpr UINT recoveryComplete = WM_APP + 7;

class BackgroundRecovery {
public:
    static constexpr UINT_PTR timer = 1;
    static constexpr UINT_PTR colorCheckTimer = 3;
    static constexpr UINT colors = 1;
    static constexpr UINT touchpad = 2;

    ~BackgroundRecovery() { Stop(); }
    BackgroundRecovery() = default;
    BackgroundRecovery(const BackgroundRecovery&) = delete;

    void Start(HWND window, bool input) {
        window_ = window;
        input_ = input;
        work_ = CreateThreadpoolWork(Run, this, nullptr);
        power_ = RegisterPowerSettingNotification(window_, &devices::sessionDisplayNotice, DEVICE_NOTIFY_WINDOW_HANDLE);
        sessionNotification_ = WTSRegisterSessionNotification(window_, NOTIFY_FOR_THIS_SESSION) != FALSE;
        Queue(colors | (input_ ? touchpad : 0));
    }

    void Stop() {
        if (!window_) return;
        awake_ = false;
        CancelTimers();
        if (sessionNotification_) WTSUnRegisterSessionNotification(window_);
        if (power_) UnregisterPowerSettingNotification(power_);
        if (work_) {
            WaitForThreadpoolWorkCallbacks(work_, TRUE);
            CloseThreadpoolWork(work_);
        }
        window_ = nullptr;
    }

    void Queue(UINT flags) {
        if (!work_) return;
        pending_ |= flags & (input_ ? colors | touchpad : colors);
        attempts_ = 0;
        Arm(350);
    }

    void DisplayChanged() {
        Queue(colors);
        ScheduleColorChecks();
    }

    void Wake() {
        if (!work_) return;
        awake_ = true;
        Queue(colors | touchpad);
        ScheduleColorChecks();
    }

    void RecheckColors() {
        KillTimer(window_, colorCheckTimer);
        if (!awake_ || colorCheck_ >= std::size(devices::colorSettleChecks)) return;
        Queue(colors);
        if (++colorCheck_ < std::size(devices::colorSettleChecks))
            SetCoalescableTimer(window_, colorCheckTimer, devices::colorSettleChecks[colorCheck_], nullptr, 100);
    }

    bool PowerEvent(WPARAM event, LPARAM param) {
        if (event == PBT_APMSUSPEND) {
            awake_ = false;
            CancelTimers();
        } else if (event == PBT_APMRESUMESUSPEND || (event == PBT_APMRESUMEAUTOMATIC && displayState_ != PowerMonitorOff)) {
            Wake();
        } else if (event == PBT_POWERSETTINGCHANGE && param) {
            const auto& notice = *reinterpret_cast<const POWERBROADCAST_SETTING*>(param);
            if (notice.PowerSetting != devices::sessionDisplayNotice || notice.DataLength != sizeof(DWORD))
                return false;
            DWORD state{};
            std::memcpy(&state, notice.Data, sizeof(state));
            const DWORD previous = std::exchange(displayState_, state);
            if (state == PowerMonitorOff) {
                awake_ = false;
                CancelTimers();
            } else if (state == PowerMonitorOn && (previous != PowerMonitorOn || !awake_)) {
                Wake();
            }
            return true;
        }
        return false;
    }

    void Dispatch() {
        KillTimer(window_, timer);
        if (working_ || !awake_ || !pending_) return;
        working_ = true;
        job_ = std::exchange(pending_, 0u);
        SubmitThreadpoolWork(work_);
    }

    bool Complete(UINT retry, bool changed) {
        working_ = false;
        if (changed) devices::NotifyPanelOutputChanged();
        const bool repeat = !pending_ && retry && attempts_++ < 2;
        if (repeat) {
            pending_ = retry;
            Arm(attempts_ == 1 ? 750 : 1600);
        } else {
            Arm(350);
        }
        return awake_ && (job_ & touchpad) && (!(retry & touchpad) || (!repeat && !(pending_ & touchpad)));
    }

private:
    void CancelTimers() {
        KillTimer(window_, timer);
        KillTimer(window_, colorCheckTimer);
        colorCheck_ = std::size(devices::colorSettleChecks);
    }

    void ScheduleColorChecks() {
        if (!work_ || !awake_) return;
        colorCheck_ = 0;
        SetCoalescableTimer(window_, colorCheckTimer, devices::colorSettleChecks[0], nullptr, 100);
    }

    void Arm(UINT delay) {
        if (pending_ && awake_ && !working_) SetCoalescableTimer(window_, timer, delay, nullptr, 50);
    }

    static bool ReplayTouchpad() {
        using namespace devices;
        if (std::none_of(std::begin(touchpadPreferences), std::end(touchpadPreferences),
                         [](const auto& setting) { return !ReadTouchpadPreference(setting).empty(); })) return true;
        Values values;
        HonorFirmwareReader reader;
        if (FAILED(reader.Open())) return false;
        reader.ReadControls(values);
        const auto master = values.find(L"touchpad");
        if (master == values.end()) return false;
        if (master->second == L"off") return true;
        auto path = TouchpadPreferenceDevice();
        if (path.empty()) return false;
        values.emplace(L"touchpadPreferenceDevice", std::move(path));
        return ReapplyTouchpadPreferences(values);
    }

    static void CALLBACK Run(PTP_CALLBACK_INSTANCE, void* context, PTP_WORK) {
        auto& self = *static_cast<BackgroundRecovery*>(context);
        using namespace devices;
        const UINT job = self.job_;
        UINT retry = job;
        bool changed{};
        DWORD session{};
        if (self.awake_ && ProcessIdToSessionId(GetCurrentProcessId(), &session) &&
            session == WTSGetActiveConsoleSessionId()) {
            const WriteLock transaction(settingsApplyMutex);
            if (transaction.Locked()) {
                const HRESULT com = (job & touchpad) ? CoInitializeEx(nullptr, COINIT_MULTITHREADED) : E_NOTIMPL;
                if ((job & colors) && self.awake_) {
                    InternalDisplay panel;
                    if (panel.Open()) {
                        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2 color{};
                        auto status = ColorRecovery::retry;
                        if (panel.QueryAdvancedColor(color))
                            status = color.activeColorMode == DISPLAYCONFIG_ADVANCED_COLOR_MODE_SDR ?
                                RecoverPanelGamut(panel, self.adopt_) : ColorRecovery::unchanged;
                        bool gammaChanged{};
                        if (DisplayGamma().Recover(panel, gammaChanged) && status != ColorRecovery::retry)
                            retry &= ~colors;
                        changed = gammaChanged || status == ColorRecovery::changed;
                    }
                }
                if (SUCCEEDED(com)) {
                    if (self.awake_ && ReplayTouchpad()) retry &= ~touchpad;
                    CoUninitialize();
                }
            }
        }
        PostMessageW(self.window_, recoveryComplete, retry, changed);
    }

    std::atomic_bool awake_{true};
    std::atomic<UINT> job_{};
    HWND window_{};
    HPOWERNOTIFY power_{};
    PTP_WORK work_{};
    bool input_{}, sessionNotification_{}, working_{}, adopt_{true};
    DWORD displayState_{PowerMonitorOn};
    UINT pending_{}, attempts_{};
    size_t colorCheck_{std::size(devices::colorSettleChecks)};
};

}

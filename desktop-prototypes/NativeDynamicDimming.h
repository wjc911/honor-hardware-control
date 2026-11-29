#pragma once

#include "NativeDisplayControls.h"

namespace devices {

inline constexpr double dimmingCurve[]{
    1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 1.0042, 1.0083, 1.0124, 1.0166, 1.0207, 1.0233,
    1.0258, 1.0283, 1.0308, 1.0333, 1.0400, 1.0467, 1.0533, 1.0600, 1.0667, 1.0689, 1.0711, 1.0733,
    1.0756, 1.0778, 1.0800, 1.0822, 1.0844, 1.0867, 1.0889, 1.0911, 1.0933, 1.0956, 1.0978, 1.1000,
    1.0978, 1.0956, 1.0933, 1.0911, 1.0889, 1.0867, 1.0844, 1.0822, 1.0800, 1.0778, 1.0756, 1.0733,
    1.0711, 1.0689, 1.0667, 1.0652, 1.0637, 1.0622, 1.0608, 1.0593, 1.0578, 1.0563, 1.0548, 1.0533,
    1.0518, 1.0504, 1.0489, 1.0474, 1.0459, 1.0444, 1.0444, 1.0444, 1.0444, 1.0444, 1.0444, 1.0444,
    1.0444, 1.0444, 1.0444, 1.0444, 1.0456, 1.0467, 1.0478, 1.0489, 1.0500, 1.0511, 1.0522, 1.0533,
    1.0544, 1.0556, 1.0567, 1.0578, 1.0589, 1.0600, 1.0611, 1.0622, 1.0633, 1.0644, 1.0656, 1.0667,
    1.0689, 1.0711, 1.0733, 1.0756, 1.0778, 1.0800, 1.0822, 1.0844, 1.0867, 1.0889, 1.0911, 1.0933,
    1.0956, 1.0978, 1.1000, 1.1000, 1.1000, 1.1000, 1.1000, 1.1000, 1.1000, 1.1000, 1.1000, 1.1000,
    1.1000,
};

class DynamicDimming {
public:
    bool Open() {
        InternalDisplay display;
        if (!display.Open() || !display.IsSdr() || !panelLut::SupportsNativePresets(display.id)) return false;
        panel_ = display.id;
        return true;
    }

    static constexpr DWORD rhythmInterval = 60000;

    bool Refresh(ULONGLONG now) {
        if (!SamePanel()) return false;
        if (!connected_) connected_ = monitor_.Connect();
        if (!connected_) return false;
        const int actual = monitor_.Read();
        if (actual < 0) {
            Disconnect();
            return false;
        }
        if (actual != last_) {
            baseline_ = last_ = actual;
            Reset(now);
        }
        return true;
    }

    bool HasBrightness(int value) const { return last_ == value; }

    DWORD Tick(ULONGLONG now, bool brightnessEvents = false) {
        if (!brightnessEvents && !Refresh(now)) return rhythmInterval;
        if (baseline_ < lower || baseline_ > upper)
            return brightnessEvents ? INFINITE : rhythmInterval;
        if (now < next_) return static_cast<DWORD>(next_ - now);
        if (now - next_ >= 120000) {
            Restore();
            Reset(now + 60000);
            return 120000;
        }
        if (target_ == last_) {
            const auto cycleEnd = static_cast<unsigned>(std::size(dimmingCurve) - 1);
            phase_ = (phase_ + 1) % (2 * cycleEnd);
            const auto index = phase_ <= cycleEnd ? phase_ : 2 * cycleEnd - phase_;
            target_ = Target(baseline_, last_, dimmingCurve[index]);
            const auto steps = std::abs(target_ - last_);
            if (!steps) {
                next_ = now + rhythmInterval;
                return rhythmInterval;
            }
            const DWORD duration = target_ > last_ ? 10 : 20;
            stepWait_ = std::clamp(duration / static_cast<DWORD>(steps), 1UL, 5UL) * 1000;
            next_ = now + stepWait_;
            return stepWait_;
        }
        // Recheck the live panel and brightness before a write so a delayed
        // notification cannot cause an adjustment over a recent manual change.
        if (brightnessEvents) {
            if (!Refresh(now)) return rhythmInterval;
            if (now < next_) return static_cast<DWORD>(next_ - now);
        }
        const int step = last_ + (target_ > last_ ? 1 : -1);
        if (!SetBrightness(step)) {
            Restore();
            Reset(now);
            return rhythmInterval;
        }
        last_ = step;
        const DWORD wait = step == target_ ? rhythmInterval : stepWait_;
        next_ = now + wait;
        return wait;
    }

    void Pause(ULONGLONG now) {
        Restore();
        Disconnect();
        Reset(now);
    }

    void Restore() {
        if (baseline_ < 0 || baseline_ == last_ || !SamePanel()) return;
        if (!connected_) connected_ = monitor_.Connect();
        if (connected_ && monitor_.Read() == last_ && SetBrightness(baseline_)) last_ = baseline_;
    }

private:
    static constexpr int lower = 53, upper = 93;

    void Disconnect() {
        monitor_ = Brightness{};
        connected_ = false;
    }

    static int Target(int baseline, int current, double sample) {
        if (current < lower || current > upper || current < baseline) return current;
        const auto scale = 1 + (current - lower) * (sample - 1) / (upper - lower);
        const auto result = static_cast<int>(std::clamp(baseline * scale, double(lower), double(upper)));
        return std::abs(result - current) <= 5 ? result : current;
    }

    bool SetBrightness(int value) {
        if (!monitor_.Write(value)) return false;
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (monitor_.Read() == value) return true;
            Sleep(50);
        }
        return false;
    }

    void Reset(ULONGLONG now) {
        target_ = last_;
        phase_ = 0;
        next_ = now + rhythmInterval;
    }

    bool SamePanel() const {
        InternalDisplay display;
        return display.Open() && display.id == panel_ && display.IsSdr();
    }

    Brightness monitor_;
    std::wstring panel_;
    bool connected_{};
    int baseline_{-1}, target_{-1}, last_{-1};
    unsigned phase_{};
    DWORD stepWait_{};
    ULONGLONG next_{};
};

class DimmingWindow {
public:
    ~DimmingWindow() {
        brightness_.Stop();
        for (const auto registration : power_) {
            if (registration) UnregisterPowerSettingNotification(registration);
        }
        if (window_) DestroyWindow(window_);
    }

    bool Open() {
        if (!dimming_.Open()) return false;
        const auto module = GetModuleHandleW(nullptr);
        const WNDCLASSW cls{0, Procedure, 0, 0, module, nullptr, nullptr, nullptr, nullptr, L"HonorControlDimmingEvents"};
        if (!RegisterClassW(&cls)) return false;
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, cls.lpszClassName, L"", WS_POPUP,
                                  0, 0, 0, 0, nullptr, nullptr, module, this);
        if (!window_) return false;
        const GUID notices[]{sessionDisplayNotice, sourceNotice, GUID_BATTERY_PERCENTAGE_REMAINING};
        for (size_t i = 0; i < power_.size(); ++i)
            power_[i] = RegisterPowerSettingNotification(window_, &notices[i], DEVICE_NOTIFY_WINDOW_HANDLE);
        powerNotifications_ = power_[1] && power_[2];
        return Arm(250);
    }

    void Restore() { dimming_.Restore(); }

private:
    static constexpr UINT brightnessMessage = WM_APP + 1;
    static constexpr UINT_PTR timer = 1;

    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM value, LPARAM data) {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(data);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self = reinterpret_cast<DimmingWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self) return DefWindowProcW(window, message, value, data);
        switch (message) {
        case brightnessMessage:
            if (data == self->brightnessCookie_) self->BrightnessChanged(value);
            return 0;
        case WM_DISPLAYCHANGE:
        case WM_DEVICECHANGE:
            self->RefreshSoon();
            return 0;
        case WM_POWERBROADCAST:
            self->PowerChanged(value, data);
            return TRUE;
        case WM_TIMER:
            if (value == timer) self->Tick();
            return 0;
        case WM_ENDSESSION:
            if (value) PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, message, value, data);
    }

    static bool PowerAllowsDimming() {
        SYSTEM_POWER_STATUS power{};
        return !GetSystemPowerStatus(&power) || power.ACLineStatus != 0 || power.BatteryLifePercent >= 60;
    }

    bool Arm(DWORD delay) {
        return delay == INFINITE ||
            SetCoalescableTimer(window_, timer, delay, nullptr, delay >= 1000 ? 50 : TIMERV_DEFAULT_COALESCING);
    }

    void RefreshSoon() {
        refresh_ = true;
        if (screenOn_ && !suspended_) Arm(150);
    }

    void StopBrightness() {
        if (!watchStarted_) return;
        ++brightnessCookie_;
        watchStarted_ = watching_ = false;
        brightness_.Stop();
    }

    void BrightnessChanged(WPARAM value) {
        if (value == brightnessWatchReady) watching_ = true;
        else if (value == brightnessWatchEnded) watching_ = false;
        else if (value > 100 || dimming_.HasBrightness(static_cast<int>(value))) return;
        RefreshSoon();
    }

    void PowerChanged(WPARAM value, LPARAM data) {
        if (value == PBT_APMSUSPEND) {
            suspended_ = true;
            KillTimer(window_, timer);
        } else if (value == PBT_APMRESUMEAUTOMATIC) {
            suspended_ = false;
            RefreshSoon();
        } else if (value == PBT_POWERSETTINGCHANGE && data) {
            const auto& setting = *reinterpret_cast<const POWERBROADCAST_SETTING*>(data);
            if (setting.PowerSetting == sessionDisplayNotice && setting.DataLength == sizeof(DWORD)) {
                DWORD state{};
                std::memcpy(&state, setting.Data, sizeof(state));
                if (screenOn_ == (state != 0)) return;
                screenOn_ = state != 0;
                if (screenOn_) RefreshSoon();
                else {
                    KillTimer(window_, timer);
                    StopBrightness();
                }
            } else if (setting.PowerSetting == sourceNotice || setting.PowerSetting == GUID_BATTERY_PERCENTAGE_REMAINING) {
                if (allowed_ != PowerAllowsDimming()) RefreshSoon();
            }
        }
    }

    void Tick() {
        KillTimer(window_, timer);
        if (!screenOn_ || suspended_) return;
        const auto now = GetTickCount64();
        const bool wasAllowed = allowed_;
        allowed_ = PowerAllowsDimming();
        if (!allowed_) {
            if (wasAllowed) dimming_.Pause(now);
            StopBrightness();
            if (!powerNotifications_) Arm(DynamicDimming::rhythmInterval);
            return;
        }
        if (!watchStarted_) watchStarted_ = brightness_.Start(window_, brightnessMessage, ++brightnessCookie_);
        if (refresh_ && !dimming_.Refresh(now)) {
            Arm(DynamicDimming::rhythmInterval);
            return;
        }
        refresh_ = false;
        Arm(dimming_.Tick(now, watching_));
    }

    DynamicDimming dimming_;
    BrightnessNotifications brightness_;
    std::array<HPOWERNOTIFY, 3> power_{};
    HWND window_{};
    LPARAM brightnessCookie_{};
    bool screenOn_{true}, allowed_{true}, refresh_{true}, suspended_{};
    bool powerNotifications_{}, watchStarted_{}, watching_{};
};

inline int HoldDynamicDimming() {
    const ReadingHandle owner(CreateMutexW(nullptr, FALSE, L"Local\\HonorControl-DimmingOwner"), CloseHandle);
    if (!owner || GetLastError() == ERROR_ALREADY_EXISTS) return 1;
    const ReadingHandle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, dimmingReady), CloseHandle);
    const ReadingHandle stop(CreateEventW(nullptr, TRUE, FALSE, dimmingStop), CloseHandle);
    const ReadingHandle finished(CreateEventW(nullptr, TRUE, FALSE, dimmingFinished), CloseHandle);
    if (!ready || !stop || !finished || FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 2;
    int result = 3;
    {
        DimmingWindow dimming;
        if (dimming.Open() && SetEvent(ready.get())) {
            const HANDLE signal = stop.get();
            bool running = true;
            while (running && MsgWaitForMultipleObjects(1, &signal, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
                MSG message;
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                    if (message.message == WM_QUIT) { running = false; break; }
                    DispatchMessageW(&message);
                }
            }
            dimming.Restore();
            ResetEvent(ready.get());
            SetEvent(finished.get());
            result = 0;
        }
    }
    CoUninitialize();
    return result;
}

}

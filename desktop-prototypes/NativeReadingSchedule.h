#pragma once

#include <wtsapi32.h>

#include "NativeDisplayRecovery.h"

#pragma comment(lib, "wtsapi32.lib")

namespace devices {

inline DWORD PanelReadingBoundaryDelay(const SYSTEMTIME& local) {
    constexpr DWORD hour = 3600 * 1000;
    const DWORD elapsed = (local.wHour % 6) * hour + local.wMinute * 60000 + local.wSecond * 1000 + local.wMilliseconds;
    return 6 * hour - elapsed;
}

inline bool UpdateScheduledReading(const SYSTEMTIME& local, std::wstring& ownedPanel, bool allowReset) {
    const WriteLock transaction(settingsApplyMutex);
    if (!transaction.Locked()) return false;
    InternalDisplay display;
    if (!display.Open()) return false;
    if (!panelLut::SupportsNativePresets(display.id) || !display.IsSdr()) return true;
    panelLut::Reader driver;
    if (!driver.HasSetter()) return false;
    const auto target = display.path.targetInfo.id;
    bool isDefault{};
    const auto cube = driver.Read(target, &isDefault);
    if (cube.empty() && !isDefault) return false;
    const int period = panelLut::IdentifyReading(cube);
    const bool calibrated = period >= 0 || panelLut::Matches(cube, panelLut::ReadingBase());
    if (calibrated) ownedPanel = display.id;
    else if (!isDefault) ownedPanel.clear();
    if (!calibrated && !(allowReset && isDefault && ownedPanel == display.id)) return true;
    const int desired = local.wHour / 6;
    if (period == desired) return true;
    const auto next = panelLut::ReadingCube(desired);
    if (driver.Write(target, next) != 0 || !panelLut::Matches(driver.Read(target), next)) return false;
    NotifyPanelOutputChanged();
    return true;
}

struct ReadingScheduleState {
    DWORD displayState{PowerMonitorOn};
    bool suspended{}, recover{};
    unsigned retries{};
    size_t check{std::size(colorSettleChecks)};
    std::wstring ownedPanel;

    void Queue(HWND window, UINT delay, bool reset = false) {
        retries = 0;
        if (reset) {
            recover = true;
            check = 0;
        }
        if (displayState != PowerMonitorOff && !suspended) SetTimer(window, 1, delay, nullptr);
    }

    void Wake(HWND window) {
        displayState = PowerMonitorOn;
        suspended = false;
        Queue(window, 500, true);
    }
};

inline LRESULT CALLBACK ReadingScheduleWindow(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* state = reinterpret_cast<ReadingScheduleState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!state) return DefWindowProcW(window, message, wParam, lParam);
    if (const auto changed = PanelConfigurationChangedMessage(); changed && message == changed) {
        state->Queue(window, 350, true);
        return 0;
    }
    switch (message) {
    case WM_TIMECHANGE:
        state->Queue(window, 250);
        return 0;
    case WM_DISPLAYCHANGE:
        state->Queue(window, 350, true);
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (wParam == WTS_SESSION_UNLOCK || wParam == WTS_CONSOLE_CONNECT) state->Wake(window);
        return 0;
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMSUSPEND) {
            state->suspended = true;
            KillTimer(window, 1);
        } else if (wParam == PBT_APMRESUMESUSPEND ||
                   (wParam == PBT_APMRESUMEAUTOMATIC && state->displayState != PowerMonitorOff)) {
            state->Wake(window);
        } else if (wParam == PBT_POWERSETTINGCHANGE && lParam) {
            const auto& notice = *reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
            if (notice.PowerSetting == sessionDisplayNotice && notice.DataLength == sizeof(DWORD)) {
                DWORD status{};
                std::memcpy(&status, notice.Data, sizeof(status));
                const auto previous = std::exchange(state->displayState, status);
                if (status == PowerMonitorOff) KillTimer(window, 1);
                else if (status == PowerMonitorOn && (previous != PowerMonitorOn || state->suspended)) state->Wake(window);
            }
        }
        return TRUE;
    case WM_TIMER:
        if (wParam == 1) {
            KillTimer(window, 1);
            if (state->displayState == PowerMonitorOff || state->suspended) return 0;
            SYSTEMTIME local{};
            GetLocalTime(&local);
            const bool applied = UpdateScheduledReading(local, state->ownedPanel, state->recover);
            if (!applied && state->retries++ < 2) {
                SetCoalescableTimer(window, 1, 1000, nullptr, 100);
            } else if (state->check < std::size(colorSettleChecks)) {
                SetCoalescableTimer(window, 1, colorSettleChecks[state->check++], nullptr, 100);
            } else {
                state->recover = false;
                SetCoalescableTimer(window, 1, PanelReadingBoundaryDelay(local), nullptr, 250);
            }
            return 0;
        }
        break;
    case WM_ENDSESSION:
        if (wParam) PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

inline int HoldPanelReadingSchedule() {
    const ReadingHandle owner(CreateMutexW(nullptr, FALSE, L"Local\\HonorControl-PanelScheduleOwner"), CloseHandle);
    if (!owner || GetLastError() == ERROR_ALREADY_EXISTS) return 1;
    const ReadingHandle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, panelScheduleReady), CloseHandle);
    const ReadingHandle stop(CreateEventW(nullptr, TRUE, FALSE, panelScheduleStop), CloseHandle);
    const ReadingHandle finished(CreateEventW(nullptr, TRUE, FALSE, panelScheduleFinished), CloseHandle);
    if (!ready || !stop || !finished) return 2;
    const auto module = GetModuleHandleW(nullptr);
    WNDCLASSW type{};
    type.hInstance = module;
    type.lpfnWndProc = ReadingScheduleWindow;
    type.lpszClassName = L"HonorPanelReadingSchedule";
    if (!RegisterClassW(&type)) return 3;
    ReadingScheduleState state;
    const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, type.lpszClassName, L"", WS_POPUP,
                                       0, 0, 0, 0, nullptr, nullptr, module, &state);
    if (!window) return 4;
    const auto screen = RegisterPowerSettingNotification(window, &sessionDisplayNotice, DEVICE_NOTIFY_WINDOW_HANDLE);
    const bool session = WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION) != FALSE;
    if (!SetTimer(window, 1, 250, nullptr) || !SetEvent(ready.get())) {
        if (session) WTSUnRegisterSessionNotification(window);
        if (screen) UnregisterPowerSettingNotification(screen);
        DestroyWindow(window);
        return 4;
    }
    const HANDLE signal = stop.get();
    while (MsgWaitForMultipleObjects(1, &signal, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) { SetEvent(signal); break; }
            DispatchMessageW(&message);
        }
    }
    if (session) WTSUnRegisterSessionNotification(window);
    if (screen) UnregisterPowerSettingNotification(screen);
    DestroyWindow(window);
    ResetEvent(ready.get());
    SetEvent(finished.get());
    return 0;
}

}

#pragma once

#include "NativeSettingsWrite.h"

namespace devices {

inline UINT PanelReadingChangedMessage() {
    static const UINT message = RegisterWindowMessageW(L"HonorControl-PanelReadingChanged");
    return message;
}

inline DWORD PanelReadingBoundaryDelay(const SYSTEMTIME& local) {
    constexpr DWORD hour = 3600 * 1000;
    const DWORD elapsed = (local.wHour % 6) * hour + local.wMinute * 60000 + local.wSecond * 1000 + local.wMilliseconds;
    return 6 * hour - elapsed;
}

inline bool UpdateScheduledReading(const SYSTEMTIME& local) {
    InternalDisplay display;
    if (!IsCharacterizedHonor() || !display.Open() || !panelLut::SupportsNativePresets(display.id) || !display.IsSdr()) return true;
    int period;
    {
        panelLut::Reader driver;
        if (!driver.HasSetter()) return true;
        const auto cube = driver.Read(display.path.targetInfo.id);
        period = panelLut::IdentifyReading(cube);
        if (period < 0 && !panelLut::Matches(cube, panelLut::ReadingBase())) return true;
    }
    const std::wstring before(period < 0 ? L"off" : panelLut::readingPeriods[period]);
    const std::wstring after(panelLut::readingPeriods.at(local.wHour / 6));
    const Values current{{L"displayId", display.id}, {L"panelReadingCanSet", L"1"}};
    if (before == after) return true;
    if (ApplySettings({{L"panelReading", before, after}}, current) != WriteResult::verified) return false;
    const UINT message = PanelReadingChangedMessage();
    if (message) PostMessageW(HWND_BROADCAST, message, 0, 0);
    return true;
}

struct ReadingScheduleState {
    bool screenOn{true}, suspended{}, retried{};

    void Queue(HWND window, UINT delay) {
        retried = false;
        if (screenOn && !suspended) SetTimer(window, 1, delay, nullptr);
    }
};

inline LRESULT CALLBACK ReadingScheduleWindow(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* state = reinterpret_cast<ReadingScheduleState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!state) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
    case WM_TIMECHANGE:
    case WM_DISPLAYCHANGE:
        state->Queue(window, 250);
        return 0;
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMSUSPEND) {
            state->suspended = true;
            KillTimer(window, 1);
        } else if (wParam == PBT_APMRESUMEAUTOMATIC) {
            state->suspended = false;
            state->Queue(window, 500);
        } else if (wParam == PBT_POWERSETTINGCHANGE && lParam) {
            const auto& notice = *reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
            if (notice.PowerSetting == sessionDisplayNotice && notice.DataLength == sizeof(DWORD)) {
                DWORD status{};
                std::memcpy(&status, notice.Data, sizeof(status));
                if (state->screenOn != (status != 0)) {
                    state->screenOn = status != 0;
                    if (state->screenOn) state->Queue(window, 500);
                    else KillTimer(window, 1);
                }
            }
        }
        return TRUE;
    case WM_TIMER:
        if (wParam == 1) {
            KillTimer(window, 1);
            if (!state->screenOn || state->suspended) return 0;
            SYSTEMTIME local{};
            GetLocalTime(&local);
            const bool applied = UpdateScheduledReading(local);
            // Retry once if another settings transaction was active at the boundary.
            state->retried = !applied && !state->retried;
            SetCoalescableTimer(window, 1, state->retried ? 1000 : PanelReadingBoundaryDelay(local), nullptr,
                                state->retried ? TIMERV_DEFAULT_COALESCING : 250);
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
    if (!SetTimer(window, 1, 250, nullptr) || !SetEvent(ready.get())) {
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
    if (screen) UnregisterPowerSettingNotification(screen);
    DestroyWindow(window);
    ResetEvent(ready.get());
    SetEvent(finished.get());
    return 0;
}

}

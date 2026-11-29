#pragma once

#include <dwmapi.h>
#include <roapi.h>
#include <shellapi.h>
#include <windows.devices.sensors.h>
#include <wrl/wrappers/corewrappers.h>

#include "NativeDisplayControls.h"
#include "NativeFirmwareState.h"

#pragma comment(lib, "runtimeobject.lib")

namespace devices {
inline constexpr wchar_t aplReady[] = L"Local\\HonorControl-AplReady";
inline constexpr wchar_t aplStop[] = L"Local\\HonorControl-AplStop";
inline constexpr wchar_t aplFinished[] = L"Local\\HonorControl-AplFinished";
inline constexpr wchar_t aplLow[] = L"Local\\HonorControl-AplRequested1000";
inline constexpr wchar_t aplHigh[] = L"Local\\HonorControl-AplRequested1600";

inline bool HdrAplActive() {
    const ReadingHandle ready(OpenEventW(SYNCHRONIZE, FALSE, aplReady), CloseHandle);
    return ready && WaitForSingleObject(ready.get(), 0) == WAIT_OBJECT_0;
}

inline bool SetHdrApl(bool enabled) {
    if (enabled == HdrAplActive()) return true;
    if (enabled) return StartDisplayWorker(L"--hdr-apl-worker", aplReady, aplStop);
    const ReadingHandle stop(OpenEventW(EVENT_MODIFY_STATE, FALSE, aplStop), CloseHandle);
    const ReadingHandle finished(OpenEventW(SYNCHRONIZE, FALSE, aplFinished), CloseHandle);
    return stop && finished && SetEvent(stop.get()) && WaitForSingleObject(finished.get(), 2500) == WAIT_OBJECT_0;
}

inline constexpr const wchar_t* videoScenePrograms[]{
    L"amp.exe",
    L"any dvd.exe",
    L"aplayer.exe",
    L"atube2021.exe",
    L"bh telecom mojatv web.uwp.exe",
    L"cbox.exe",
    L"disneyplus.exe",
    L"douyin.exe",
    L"douyin_tray.exe",
    L"douyulive.exe",
    L"douyuupdate.exe",
    L"dysdkcontroller.exe",
    L"dysdkupdater.exe",
    L"fizztube.uwp.exe",
    L"funshion.exe",
    L"geeplayer.exe",
    L"hirecmaster.exe",
    L"hnsmartaudioui.exe",
    L"huyaapplet.exe",
    L"huyaclient.exe",
    L"huyalive.exe",
    L"huyaplayermodule.exe",
    L"hysignal.exe",
    L"mgtv.exe",
    L"microsoft.media.player.exe",
    L"miguapp.exe",
    L"potplayermini64.exe",
    L"primevideo.exe",
    L"qqlive.exe",
    L"qqlivebrowser.exe",
    L"qqliveplayer.exe",
    L"qqliveplayerhd.exe",
    L"qqplayer.exe",
    L"qyclient.exe",
    L"qygeeplayer.exe",
    L"qyplayer.exe",
    L"qyplayercore.exe",
    L"rpcmediadecoderex.exe",
    L"shplayer.exe",
    L"smp.exe",
    L"stormplayer.exe",
    L"stormplayer1.exe",
    L"stormplayer10.exe",
    L"stormplayer11.exe",
    L"stormplayer12.exe",
    L"stormplayer2.exe",
    L"stormplayer3.exe",
    L"stormplayer4.exe",
    L"stormplayer5.exe",
    L"stormplayer6.exe",
    L"stormplayer7.exe",
    L"stormplayer8.exe",
    L"stormplayer9.exe",
    L"tiles for netflix movies and series.uwp.exe",
    L"tmpthumbhd.exe",
    L"twitchclient.lite.uwp.exe",
    L"video.ui.exe",
    L"vlc.exe",
    L"wmplayer.exe",
    L"xmp.exe",
    L"youku.exe",
    L"youkudesktop.exe",
    L"youkunplayer.exe",
    L"youtubeplayer.uwp.exe",
    L"哔哩哔哩.exe",
};

inline bool IsVideoSceneProcess(HWND window) {
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    const ReadingHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid), CloseHandle);
    wchar_t path[1024]{};
    DWORD length = static_cast<DWORD>(std::size(path));
    if (!process || !QueryFullProcessImageNameW(process.get(), 0, path, &length)) return false;
    const auto separator = wcsrchr(path, L'\\');
    const auto* name = separator ? separator + 1 : path;
    return std::any_of(std::begin(videoScenePrograms), std::end(videoScenePrograms),
        [name](const wchar_t* entry) { return CompareStringOrdinal(name, -1, entry, -1, TRUE) == CSTR_EQUAL; });
}

enum class AplLevel { disabled, low, high };

class AplPolicy {
public:
    AplLevel Next(bool eligible, int brightness, float lux) {
        if (!eligible) {
            active_ = false;
            count_ = 0;
            return level_ = AplLevel::disabled;
        }
        const auto target = brightness == 100 && lux > 20000 ? AplLevel::high : AplLevel::low;
        if (!active_) {
            active_ = true;
            candidate_ = level_ = target;
            count_ = 0;
        } else if (target == level_) {
            count_ = 0;
        } else if (count_ == 0 || candidate_ != target) {
            candidate_ = target;
            count_ = 1;
        } else {
            level_ = target;
            count_ = 0;
        }
        return level_;
    }

private:
    bool active_{};
    unsigned count_{};
    AplLevel level_{AplLevel::disabled}, candidate_{AplLevel::disabled};
};

class HdrAplWorker {
public:
    bool Open() {
        if (!SupportsPackageLimitWrites() || !low_ || !high_) return false;
        if (!display_.Open() || !panelLut::SupportsNativePresets(display_.id)) return false;
        panel_ = display_.id;
        displayValid_ = true;

        instance_ = this;
        const WNDCLASSW cls{0, Procedure, 0, 0, GetModuleHandleW(nullptr), nullptr, nullptr, nullptr, nullptr, windowClass};
        if (!RegisterClassW(&cls)) return false;
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, windowClass, L"", WS_POPUP,
                                  0, 0, 0, 0, nullptr, nullptr, cls.hInstance, nullptr);
        if (!window_) return false;
        APPBARDATA appbar{sizeof(appbar)};
        appbar.hWnd = window_;
        appbar.uCallbackMessage = shellNotice;
        if (!SHAppBarMessage(ABM_NEW, &appbar)) return false;
        appbarRegistered_ = true;
        power_ = RegisterPowerSettingNotification(window_, &sessionDisplayNotice, DEVICE_NOTIFY_WINDOW_HANDLE);
        hook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, Foreground, 0, 0,
                               WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!power_ || !hook_) return false;
        Queue();
        return true;
    }

    ~HdrAplWorker() {
        brightnessEvents_.Stop();
        if (hook_) UnhookWinEvent(hook_);
        if (power_) UnregisterPowerSettingNotification(power_);
        if (appbarRegistered_) {
            APPBARDATA appbar{sizeof(appbar)};
            appbar.hWnd = window_;
            SHAppBarMessage(ABM_REMOVE, &appbar);
        }
        if (window_) DestroyWindow(window_);
        instance_ = nullptr;
    }

    bool Disable() { return Apply(AplLevel::disabled); }

private:
    static constexpr wchar_t windowClass[] = L"HonorControlAplEvents";
    static constexpr UINT shellNotice = WM_APP + 1;
    static constexpr UINT brightnessMessage = WM_APP + 2;
    static constexpr UINT_PTR evaluateTimer = 1;
    inline static HdrAplWorker* instance_{};

    static void CALLBACK Foreground(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
        if (instance_) {
            instance_->videoWindow_ = nullptr;
            instance_->Queue();
        }
    }

    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM value, LPARAM data) {
        auto* self = instance_;
        if (!self) return DefWindowProcW(window, message, value, data);
        switch (message) {
        case shellNotice:
            if (value == ABN_FULLSCREENAPP) self->Queue();
            return 0;
        case WM_DISPLAYCHANGE:
        case WM_DEVICECHANGE:
            self->InvalidateDisplay();
            self->Queue();
            return 0;
        case brightnessMessage:
            if (data == self->brightnessCookie_) self->BrightnessChanged(value);
            return 0;
        case WM_ENDSESSION:
            if (value) PostQuitMessage(0);
            return 0;
        case WM_POWERBROADCAST:
            if (value == PBT_APMSUSPEND) {
                self->screenOn_ = false;
                self->Tick();
            } else if (value == PBT_APMRESUMEAUTOMATIC) {
                self->screenOn_ = true;
                self->InvalidateDisplay();
                self->Queue();
            } else if (value == PBT_POWERSETTINGCHANGE && data) {
                const auto& notice = *reinterpret_cast<const POWERBROADCAST_SETTING*>(data);
                if (notice.PowerSetting == sessionDisplayNotice && notice.DataLength == sizeof(DWORD)) {
                    DWORD state{};
                    std::memcpy(&state, notice.Data, sizeof(state));
                    const bool screenOn = state != 0;
                    if (self->screenOn_ != screenOn) {
                        self->screenOn_ = screenOn;
                        self->InvalidateDisplay();
                        self->Queue();
                    }
                }
            }
            return TRUE;
        case WM_TIMER:
            if (value == evaluateTimer) self->Tick();
            return 0;
        }
        return DefWindowProcW(window, message, value, data);
    }

    void Queue() { SetTimer(window_, evaluateTimer, 80, nullptr); }

    void InvalidateDisplay() {
        displayValid_ = false;
        nextBrightnessRead_ = 0;
    }

    bool Eligible() {
        if (!screenOn_) return false;
        const auto foreground = GetForegroundWindow();
        if (!foreground || IsIconic(foreground)) return false;
        const auto monitor = MonitorFromWindow(foreground, MONITOR_DEFAULTTONULL);
        MONITORINFOEXW bounds{};
        bounds.cbSize = sizeof(bounds);
        RECT frame{};
        if (!monitor || !GetMonitorInfoW(monitor, reinterpret_cast<MONITORINFO*>(&bounds)) || !GetWindowRect(foreground, &frame)) return false;
        DwmGetWindowAttribute(foreground, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame));
        if (!EqualRect(&bounds.rcMonitor, &frame)) return false;
        DWORD pid{};
        GetWindowThreadProcessId(foreground, &pid);
        bool video = foreground == videoWindow_ && pid == videoPid_;
        if (!video) video = IsVideoSceneProcess(foreground);
        if (!video) {
            EnumChildWindows(foreground, [](HWND child, LPARAM flag) -> BOOL {
                wchar_t type[40]{};
                if (GetClassNameW(child, type, static_cast<int>(std::size(type))) &&
                    wcscmp(type, L"Windows.UI.Core.CoreWindow") == 0 && IsVideoSceneProcess(child)) {
                    *reinterpret_cast<bool*>(flag) = true;
                    return FALSE;
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&video));
        }
        if (!video) return false;
        videoWindow_ = foreground;
        videoPid_ = pid;

        if (!displayValid_) {
            displayValid_ = display_.Open() && display_.id == panel_;
            if (!displayValid_) return false;
        }
        if (wcscmp(display_.source.viewGdiDeviceName, bounds.szDevice) != 0) return false;
        const auto hdr = display_.Hdr();
        // Query HDR on the cached path to catch toggles without a resolution change.
        if (hdr.empty()) InvalidateDisplay();
        return hdr == L"on";
    }

    float Lux() {
        using namespace ABI::Windows::Devices::Sensors;
        if (!sensorChecked_) {
            sensorChecked_ = true;
            Microsoft::WRL::Wrappers::HStringReference type(RuntimeClass_Windows_Devices_Sensors_LightSensor);
            ComPtr<ILightSensorStatics> factory;
            if (SUCCEEDED(RoGetActivationFactory(type.Get(), IID_PPV_ARGS(&factory)))) factory->GetDefault(&sensor_);
        }
        ComPtr<ILightSensorReading> reading;
        float lux{};
        if (sensor_ && SUCCEEDED(sensor_->GetCurrentReading(&reading)) && reading)
            reading->get_IlluminanceInLux(&lux);
        return lux;
    }

    void BrightnessChanged(WPARAM value) {
        if (value == brightnessWatchReady || value == brightnessWatchEnded) {
            watchingBrightness_ = value == brightnessWatchReady;
            nextBrightnessRead_ = 0;
        } else if (watchingBrightness_ && value <= 100) {
            cachedBrightness_ = static_cast<int>(value);
        }
    }

    int CurrentBrightness() {
        if (!watchStarted_)
            watchStarted_ = brightnessEvents_.Start(window_, brightnessMessage, ++brightnessCookie_);
        const auto now = GetTickCount64();
        if (now >= nextBrightnessRead_ || cachedBrightness_ < 0) {
            if (!brightnessConnected_) brightnessConnected_ = brightness_.Connect();
            cachedBrightness_ = brightnessConnected_ ? brightness_.Read() : -1;
            if (cachedBrightness_ < 0) brightnessConnected_ = false;
            // Recheck periodically while active in case a driver misses a notification.
            nextBrightnessRead_ = now + (watchingBrightness_ && cachedBrightness_ >= 0 ? 30000 : 3000);
        }
        return cachedBrightness_;
    }

    void Tick() {
        KillTimer(window_, evaluateTimer);
        const bool eligible = Eligible();
        const auto now = GetTickCount64();
        if (eligible && now < nextSample_) {
            SetCoalescableTimer(window_, evaluateTimer, static_cast<UINT>(nextSample_ - now), nullptr,
                               TIMERV_DEFAULT_COALESCING);
            return;
        }
        nextSample_ = eligible ? now + 3000 : 0;
        if (!eligible && watchStarted_) {
            ++brightnessCookie_;
            brightnessEvents_.Stop();
            watchStarted_ = watchingBrightness_ = false;
            brightnessConnected_ = false;
            brightness_ = Brightness{};
            nextBrightnessRead_ = 0;
        }
        const int brightness = eligible ? CurrentBrightness() : -1;
        const auto target = policy_.Next(eligible && brightness >= 0, brightness, brightness == 100 ? Lux() : 0);
        if (!Apply(target) || eligible)
            SetCoalescableTimer(window_, evaluateTimer, 3000, nullptr, TIMERV_DEFAULT_COALESCING);
    }

    bool Apply(AplLevel target) {
        if (target == requested_) return true;
        if (!firmwareConnected_) firmwareConnected_ = SUCCEEDED(firmware_.Open());
        if (!firmwareConnected_ ||
            !firmware_.WriteHdrApl(target == AplLevel::disabled ? 0 : target == AplLevel::low ? 1 : 2)) {
            firmwareConnected_ = false;
            return false;
        }
        if (target == AplLevel::disabled) {
            firmwareConnected_ = false;
            firmware_ = HonorFirmwareReader{};
            sensor_.Reset();
            sensorChecked_ = false;
        }
        requested_ = target;
        ResetEvent(low_.get());
        ResetEvent(high_.get());
        if (target == AplLevel::low) SetEvent(low_.get());
        if (target == AplLevel::high) SetEvent(high_.get());
        return true;
    }

    HonorFirmwareReader firmware_;
    Brightness brightness_;
    BrightnessNotifications brightnessEvents_;
    InternalDisplay display_;
    ComPtr<ABI::Windows::Devices::Sensors::ILightSensor> sensor_;
    ULONGLONG nextBrightnessRead_{}, nextSample_{};
    int cachedBrightness_{-1};
    LPARAM brightnessCookie_{};
    ReadingHandle low_{CreateEventW(nullptr, TRUE, FALSE, aplLow), CloseHandle};
    ReadingHandle high_{CreateEventW(nullptr, TRUE, FALSE, aplHigh), CloseHandle};
    AplLevel requested_{AplLevel::disabled};
    AplPolicy policy_;
    std::wstring panel_;
    HWND window_{}, videoWindow_{};
    DWORD videoPid_{};
    HWINEVENTHOOK hook_{};
    HPOWERNOTIFY power_{};
    bool appbarRegistered_{}, screenOn_{true}, displayValid_{}, sensorChecked_{};
    bool firmwareConnected_{}, brightnessConnected_{}, watchStarted_{}, watchingBrightness_{};
};

inline int HoldHdrApl() {
    const ReadingHandle owner(CreateMutexW(nullptr, FALSE, L"Local\\HonorControl-AplOwner"), CloseHandle);
    if (!owner || GetLastError() == ERROR_ALREADY_EXISTS) return 1;
    const ReadingHandle stop(CreateEventW(nullptr, TRUE, FALSE, aplStop), CloseHandle);
    const ReadingHandle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, aplReady), CloseHandle);
    const ReadingHandle finished(CreateEventW(nullptr, TRUE, FALSE, aplFinished), CloseHandle);
    if (!stop || !ready || !finished || FAILED(RoInitialize(RO_INIT_MULTITHREADED))) return 2;
    int result = 3;
    {
        HdrAplWorker worker;
        if (worker.Open() && SetEvent(ready.get())) {
            const HANDLE handles[]{stop.get()};
            bool running = true;
            while (running && MsgWaitForMultipleObjects(1, handles, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
                MSG msg{};
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    if (msg.message == WM_QUIT) { running = false; break; }
                    DispatchMessageW(&msg);
                }
            }
            ResetEvent(ready.get());
            for (int attempt = 0; attempt < 3; ++attempt) {
                if (worker.Disable()) {
                    SetEvent(finished.get());
                    result = 0;
                    break;
                }
                Sleep(100);
            }
        }
    }
    RoUninitialize();
    return result;
}
}

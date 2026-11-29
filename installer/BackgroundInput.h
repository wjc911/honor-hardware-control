#pragma once

#include <dbt.h>
#include <wrl/implements.h>

#include "BackgroundTask.h"
#include "NativeHotkeyAudio.h"
#include "NativePeripheralState.h"
#include "NativeRegistryWatch.h"
#include "NativeToast.h"

namespace background {
inline constexpr UINT micHotkeyMessage = WM_APP + 3;
inline constexpr UINT micEndpointMessage = WM_APP + 4;
inline constexpr UINT micStateMessage = WM_APP + 5;
inline constexpr UINT volumePreferenceMessage = WM_APP + 6;

class MicrophoneNotifications final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMMNotificationClient,
    IAudioEndpointVolumeCallback> {
public:
    explicit MicrophoneNotifications(HWND window) : window_(window) {}

    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override {
        PostMessageW(window_, micStateMessage, 0, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eCapture && role == eConsole) PostMessageW(window_, micEndpointMessage, 0, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    HWND window_;
};

class MicrophoneHotkey {
public:
    ~MicrophoneHotkey() {
        if (volume_) volume_->UnregisterControlChangeNotify(notifications_.Get());
        if (devices_ && notifications_) devices_->UnregisterEndpointNotificationCallback(notifications_.Get());
    }

    void Start(HWND window) {
        devices_ = hotkeys::AudioDevices();
        if (!devices_) return;
        notifications_ = Microsoft::WRL::Make<MicrophoneNotifications>(window);
        if (!notifications_) return;
        devices_->RegisterEndpointNotificationCallback(notifications_.Get());
        Rebind();
    }

    void Rebind() {
        if (!devices_ || !notifications_) return;
        if (volume_) volume_->UnregisterControlChangeNotify(notifications_.Get());
        volume_ = hotkeys::DefaultVolume(*devices_.Get(), eCapture);
        if (volume_) volume_->RegisterControlChangeNotify(notifications_.Get());
        lastLed_ = -1;
        SyncLed();
    }

    void SyncLed() {
        BOOL muted{};
        if (volume_ && SUCCEEDED(volume_->GetMute(&muted))) RequestLed(muted != FALSE);
    }

    void Toggle() {
        // Keep the destination stable for the entire read/write/read transaction.
        const auto endpoint = hotkeys::DefaultVolume(eCapture);
        BOOL before{}, after{};
        const bool changed = endpoint && SUCCEEDED(endpoint->GetMute(&before)) &&
            SUCCEEDED(endpoint->SetMute(!before, nullptr)) &&
            SUCCEEDED(endpoint->GetMute(&after)) && (after != FALSE) != (before != FALSE);
        native::uiLanguage = native::ResolveUiLanguage();
        if (changed) {
            RequestLed(after != FALSE);
            toast_.Show({native::Icon::microphone,
                native::tr(after ? L"麦克风已静音" : L"麦克风已取消静音"), native::tr(L"当前默认输入设备")});
        } else {
            toast_.Show({native::Icon::warning, native::tr(L"麦克风切换未确认"),
                native::tr(L"读取当前输入设备时出错"), native::bad});
        }
    }

private:
    void RequestLed(bool muted) {
        const int desired = muted ? 1 : 0;
        if (lastLed_ == desired) return;
        if (ledPath_.empty()) {
            const auto executable = ModulePath();
            const auto separator = executable.find_last_of(L'\\');
            if (separator == std::wstring::npos) return;
            ledPath_ = executable.substr(0, separator + 1) + L"HonorWin32.exe";
        }
        Task scheduler;
        TaskState state{};
        ComPtr<IRegisteredTask> task;
        if (SUCCEEDED(scheduler.Open(TaskKind::micLed)) &&
            SUCCEEDED(scheduler.Inspect(ledPath_, state, task)) && task && SUCCEEDED(Task::Run(*task.Get())))
            lastLed_ = desired;
    }

    ComPtr<IMMDeviceEnumerator> devices_;
    ComPtr<IAudioEndpointVolume> volume_;
    ComPtr<MicrophoneNotifications> notifications_;
    std::wstring ledPath_;
    int lastLed_ = -1;
    native::Toast toast_;
};

class VolumeEdge {
public:
    VolumeEdge() = default;
    VolumeEdge(const VolumeEdge&) = delete;
    ~VolumeEdge() { Close(); }

    void Start(HWND window) {
        HKEY key{};
        if (RegCreateKeyExW(HKEY_CURRENT_USER, devices::touchpadPreferencesKey, 0, nullptr, 0,
            KEY_NOTIFY, nullptr, &key, nullptr) == ERROR_SUCCESS) {
            RegCloseKey(key);
            preferences_.Start(HKEY_CURRENT_USER, devices::touchpadPreferencesKey, false, window, volumePreferenceMessage, 0);
        }
        Refresh();
    }

    void Refresh(bool reconnect = false) {
        const auto& preference = *devices::FindTouchpadPreference(L"touchpadVolumeEdge");
        const auto wanted = devices::ReadTouchpadPreference(preference);
        if (reconnect || wanted == L"off") Close();
        if (wanted == L"off" || device_ != INVALID_HANDLE_VALUE) return;
        const std::wstring path = devices::TouchpadPreferenceDevice();
        if (path.empty()) return;

        owner_ = CreateMutexW(nullptr, FALSE, L"Local\\HonorTouchpadEdgeListener");
        if (!owner_) return;
        const DWORD acquired = WaitForSingleObject(owner_, 0);
        if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED) {
            CloseHandle(owner_);
            owner_ = nullptr;
            return;
        }
        device_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        read_.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (device_ == INVALID_HANDLE_VALUE || !read_.hEvent || !Queue()) {
            Close();
            return;
        }
        bool sent{};
        if (wanted.empty()) devices::WriteTouchpadPreference(path, preference, L"on", sent);
        else sent = devices::SendTouchpadPreference(path, preference, 1);
        if (!sent) Close();
    }

    HANDLE Event() const { return read_.hEvent; }

    void FinishRead(HWND origin, bool activeDesktop) {
        DWORD received{};
        const bool completed = GetOverlappedResult(device_, &read_, &received, FALSE) != FALSE;
        pending_ = false;
        if (!completed) {
            Close();
            return;
        }
        const BYTE direction = report_[2];
        const bool volume = received == sizeof(report_) && report_[0] == 0x0E && report_[1] == 0x04 &&
            (direction == 1 || direction == 2);
        if (!Queue()) Close();
        if (volume && activeDesktop) hotkeys::AdjustVolume(origin, direction == 1);
    }

private:
    bool Queue() {
        ResetEvent(read_.hEvent);
        pending_ = ReadFile(device_, report_, sizeof(report_), nullptr, &read_) || GetLastError() == ERROR_IO_PENDING;
        return pending_;
    }

    void Close() {
        if (device_ != INVALID_HANDLE_VALUE) {
            if (pending_) {
                CancelIoEx(device_, &read_);
                DWORD received{};
                GetOverlappedResult(device_, &read_, &received, TRUE);
            }
            CloseHandle(device_);
            device_ = INVALID_HANDLE_VALUE;
        }
        if (read_.hEvent) CloseHandle(read_.hEvent);
        read_ = {};
        pending_ = false;
        if (owner_) {
            ReleaseMutex(owner_);
            CloseHandle(owner_);
            owner_ = nullptr;
        }
    }

    devices::RegistryWatch preferences_;
    HANDLE owner_{};
    HANDLE device_ = INVALID_HANDLE_VALUE;
    OVERLAPPED read_{};
    BYTE report_[9]{};
    bool pending_{};
};
}

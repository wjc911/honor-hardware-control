#pragma once

#include <atomic>
#include <windows.h>

namespace devices {
// One registry notification at a time. Windows runs the callback only after a change.
class RegistryWatch {
public:
    RegistryWatch() = default;
    RegistryWatch(const RegistryWatch&) = delete;
    ~RegistryWatch() { Stop(); }

    void Start(HKEY root, const wchar_t* path, bool subtree, HWND target, UINT message, WPARAM tag) {
        if (RegOpenKeyExW(root, path, 0, KEY_NOTIFY, &key_) != ERROR_SUCCESS) return;
        changed_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        wait_ = changed_ ? CreateThreadpoolWait(Changed, this, nullptr) : nullptr;
        target_ = target;
        message_ = message;
        tag_ = tag;
        subtree_ = subtree;
        if (!wait_ || !Arm()) Stop();
    }

    void Stop() {
        stopping_.store(true);
        if (wait_) {
            SetThreadpoolWait(wait_, nullptr, nullptr);
            WaitForThreadpoolWaitCallbacks(wait_, TRUE);
            SetThreadpoolWait(wait_, nullptr, nullptr);
            WaitForThreadpoolWaitCallbacks(wait_, TRUE);
            CloseThreadpoolWait(wait_);
            wait_ = nullptr;
        }
        if (key_) { RegCloseKey(key_); key_ = nullptr; }
        if (changed_) { CloseHandle(changed_); changed_ = nullptr; }
    }

private:
    bool Arm() {
        if (stopping_ || RegNotifyChangeKeyValue(key_, subtree_, REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_THREAD_AGNOSTIC,
                                                changed_, TRUE) != ERROR_SUCCESS) return false;
        SetThreadpoolWait(wait_, changed_, nullptr);
        return true;
    }

    static void CALLBACK Changed(PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT) {
        auto& self = *static_cast<RegistryWatch*>(context);
        if (self.stopping_) return;
        self.Arm();
        PostMessageW(self.target_, self.message_, self.tag_, 0);
    }

    std::atomic_bool stopping_{};
    HKEY key_{};
    HANDLE changed_{};
    PTP_WAIT wait_{};
    HWND target_{};
    UINT message_{};
    WPARAM tag_{};
    bool subtree_{};
};
}

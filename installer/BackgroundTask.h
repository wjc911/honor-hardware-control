#pragma once

#include <windows.h>
#include <taskschd.h>
#include <sddl.h>
#include <wrl/client.h>

#include <memory>
#include <string>
#include <string_view>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "taskschd.lib")

namespace background {
using Microsoft::WRL::ComPtr;
inline constexpr wchar_t ownerName[] = L"Owner";
inline constexpr wchar_t stopName[] = L"Stop";
inline constexpr wchar_t readyName[] = L"Ready";

struct Handle {
    HANDLE value{};
    explicit Handle(HANDLE handle) : value(handle) {}
    ~Handle() { if (value) CloseHandle(value); }
    Handle(const Handle&) = delete;
};
struct Bstr {
    BSTR value;
    explicit Bstr(const wchar_t* text) : value(SysAllocString(text)) {}
    ~Bstr() { SysFreeString(value); }
    Bstr(const Bstr&) = delete;
};

inline std::wstring UserSid() {
    HANDLE raw{};
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &raw) &&
        (GetLastError() != ERROR_NO_TOKEN || !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw))) return {};
    const Handle token(raw);
    DWORD bytes{};
    GetTokenInformation(token.value, TokenUser, nullptr, 0, &bytes);
    if (!bytes) return {};
    auto buffer = std::make_unique<BYTE[]>(bytes);
    if (!GetTokenInformation(token.value, TokenUser, buffer.get(), bytes, &bytes)) return {};
    LPWSTR sid{};
    if (!ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(buffer.get())->User.Sid, &sid)) return {};
    std::wstring result(sid);
    LocalFree(sid);
    return result;
}

class Objects {
public:
    Objects() : sid_(UserSid()) {
        if (sid_.empty()) return;
        const std::wstring sddl = L"D:P(A;;GA;;;SY)(A;;GA;;;" + sid_ + L")";
        ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &security_.lpSecurityDescriptor, nullptr);
    }
    ~Objects() { if (security_.lpSecurityDescriptor) LocalFree(security_.lpSecurityDescriptor); }
    Objects(const Objects&) = delete;

    bool Valid() const { return security_.lpSecurityDescriptor != nullptr; }
    SECURITY_ATTRIBUTES* Security() { return &security_; }

    std::wstring Name(std::wstring_view kind) const {
        return L"Global\\HonorHardwareControl.Background." + sid_ + L"." + std::wstring(kind);
    }
private:
    std::wstring sid_;
    SECURITY_ATTRIBUTES security_{sizeof(security_), nullptr, FALSE};
};

inline std::wstring ModulePath() {
    wchar_t path[32768]{};
    const auto length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    return length && length < ARRAYSIZE(path) ? std::wstring(path, length) : std::wstring{};
}

inline bool Ready() {
    const Objects objects;
    if (!objects.Valid()) return false;
    const Handle event(OpenEventW(SYNCHRONIZE, FALSE, objects.Name(readyName).c_str()));
    return event.value && WaitForSingleObject(event.value, 0) == WAIT_OBJECT_0;
}

inline bool StopHost() {
    const Objects objects;
    if (!objects.Valid()) return false;
    const Handle owner(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, objects.Name(ownerName).c_str()));
    if (!owner.value) return GetLastError() == ERROR_FILE_NOT_FOUND;
    // Startup may have acquired the mutex before creating the stop event.
    for (int attempt = 0; attempt != 20; ++attempt) {
        const Handle stop(OpenEventW(EVENT_MODIFY_STATE, FALSE, objects.Name(stopName).c_str()));
        if (stop.value) {
            if (!SetEvent(stop.value)) return false;
            const DWORD wait = WaitForSingleObject(owner.value, 7000);
            if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) return false;
            return ReleaseMutex(owner.value) != FALSE;
        }
        const DWORD wait = WaitForSingleObject(owner.value, 50);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) return ReleaseMutex(owner.value) != FALSE;
        if (wait != WAIT_TIMEOUT) return false;
    }
    return false;
}

enum class TaskState : wchar_t { absent = L'-', disabled = L'D', enabled = L'E', running = L'R' };

class Task {
public:
    HRESULT Open() {
        user_ = UserSid();
        if (user_.empty()) return E_ACCESSDENIED;
        name_ = L"HonorHardwareControl-" + user_;

        HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(service_.GetAddressOf()));
        if (FAILED(hr)) return hr;
        const VARIANT empty{};
        hr = service_->Connect(empty, empty, empty, empty);
        if (FAILED(hr)) return hr;
        return service_->GetFolder(Bstr(L"\\").value, folder_.GetAddressOf());
    }

    HRESULT Inspect(const std::wstring& executable, TaskState& state, ComPtr<IRegisteredTask>& task) const {
        const HRESULT lookup = folder_->GetTask(Bstr(name_.c_str()).value, task.ReleaseAndGetAddressOf());
        if (lookup == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) {
            state = TaskState::absent;
            return S_OK;
        }
        if (FAILED(lookup)) return lookup;
        ComPtr<ITaskDefinition> definition;
        ComPtr<IActionCollection> actions;
        ComPtr<IAction> action;
        ComPtr<IExecAction> launch;
        long count{};
        HRESULT hr = task->get_Definition(definition.GetAddressOf());
        if (SUCCEEDED(hr)) hr = definition->get_Actions(actions.GetAddressOf());
        if (SUCCEEDED(hr)) hr = actions->get_Count(&count);
        if (FAILED(hr) || count != 1) return FAILED(hr) ? hr : E_ACCESSDENIED;
        hr = actions->get_Item(1, action.GetAddressOf());
        if (SUCCEEDED(hr)) hr = action.As(&launch);
        if (FAILED(hr)) return hr;
        BSTR path{}, arguments{};
        hr = launch->get_Path(&path);
        if (SUCCEEDED(hr)) hr = launch->get_Arguments(&arguments);
        const bool owned = SUCCEEDED(hr) && path && arguments &&
            CompareStringOrdinal(path, -1, executable.c_str(), -1, TRUE) == CSTR_EQUAL &&
            std::wstring_view(arguments) == L"--run";
        SysFreeString(path);
        SysFreeString(arguments);
        if (!owned) return E_ACCESSDENIED;

        VARIANT_BOOL enabled{};
        TASK_STATE current{};
        hr = task->get_Enabled(&enabled);
        if (SUCCEEDED(hr)) hr = task->get_State(&current);
        if (SUCCEEDED(hr)) state = !enabled ? TaskState::disabled :
            current == TASK_STATE_RUNNING ? TaskState::running : TaskState::enabled;
        return hr;
    }

    HRESULT Register(const std::wstring& executable, bool enabled, ComPtr<IRegisteredTask>& task) const {
        ComPtr<ITaskDefinition> definition;
        ComPtr<ITaskSettings> settings;
        ComPtr<IPrincipal> principal;
        ComPtr<ITriggerCollection> triggers;
        ComPtr<ITrigger> trigger;
        ComPtr<ILogonTrigger> logon;
        ComPtr<IActionCollection> actions;
        ComPtr<IAction> action;
        ComPtr<IExecAction> launch;
        const Bstr user(user_.c_str());
        HRESULT hr = service_->NewTask(0, definition.GetAddressOf());
        if (SUCCEEDED(hr)) hr = definition->get_Principal(principal.GetAddressOf());
        if (SUCCEEDED(hr)) hr = principal->put_UserId(user.value);
        if (SUCCEEDED(hr)) hr = principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
        if (SUCCEEDED(hr)) hr = principal->put_RunLevel(TASK_RUNLEVEL_LUA);
        if (SUCCEEDED(hr)) hr = definition->get_Settings(settings.GetAddressOf());
        if (SUCCEEDED(hr)) hr = settings->put_Enabled(enabled ? VARIANT_TRUE : VARIANT_FALSE);
        if (SUCCEEDED(hr)) hr = settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
        if (SUCCEEDED(hr)) hr = settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
        if (SUCCEEDED(hr)) hr = settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
        if (SUCCEEDED(hr)) hr = settings->put_WakeToRun(VARIANT_FALSE);
        if (SUCCEEDED(hr)) hr = settings->put_ExecutionTimeLimit(Bstr(L"PT0S").value);
        if (SUCCEEDED(hr)) hr = settings->put_RestartInterval(Bstr(L"PT1M").value);
        if (SUCCEEDED(hr)) hr = settings->put_RestartCount(2);
        if (SUCCEEDED(hr)) hr = definition->get_Triggers(triggers.GetAddressOf());
        if (SUCCEEDED(hr)) hr = triggers->Create(TASK_TRIGGER_LOGON, trigger.GetAddressOf());
        if (SUCCEEDED(hr)) hr = trigger.As(&logon);
        if (SUCCEEDED(hr)) hr = logon->put_UserId(user.value);
        if (SUCCEEDED(hr)) hr = definition->get_Actions(actions.GetAddressOf());
        if (SUCCEEDED(hr)) hr = actions->Create(TASK_ACTION_EXEC, action.GetAddressOf());
        if (SUCCEEDED(hr)) hr = action.As(&launch);
        if (SUCCEEDED(hr)) hr = launch->put_Path(Bstr(executable.c_str()).value);
        if (SUCCEEDED(hr)) hr = launch->put_Arguments(Bstr(L"--run").value);
        if (FAILED(hr)) return hr;

        const VARIANT empty{};
        VARIANT account{};
        account.vt = VT_BSTR;
        account.bstrVal = user.value;
        return folder_->RegisterTaskDefinition(Bstr(name_.c_str()).value, definition.Get(), TASK_CREATE_OR_UPDATE,
            account, empty, TASK_LOGON_INTERACTIVE_TOKEN, empty, task.ReleaseAndGetAddressOf());
    }

    HRESULT Remove() const {
        const HRESULT hr = folder_->DeleteTask(Bstr(name_.c_str()).value, 0);
        return hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ? S_OK : hr;
    }

    static HRESULT Run(IRegisteredTask& task) {
        ComPtr<IRunningTask> started;
        const VARIANT empty{};
        return task.Run(empty, started.GetAddressOf());
    }

private:
    std::wstring user_, name_;
    ComPtr<ITaskService> service_;
    ComPtr<ITaskFolder> folder_;
};
}

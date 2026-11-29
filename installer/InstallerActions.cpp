#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <msiquery.h>
#include <aclapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include "BackgroundTask.h"

#pragma comment(lib, "msi.lib")
#pragma comment(lib, "shell32.lib")

namespace {
using namespace background;

struct ComApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

std::wstring InstalledTaskOwner() {
    wchar_t sid[SECURITY_MAX_SID_SIZE * 3]{};
    DWORD size = sizeof(sid);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"Software\\HonorHardwareControl\\Installer", L"TaskOwner",
        RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, sid, &size) != ERROR_SUCCESS) return {};
    return sid;
}

std::wstring Property(MSIHANDLE install, const wchar_t* name) {
    wchar_t empty{};
    DWORD size{};
    const UINT status = MsiGetPropertyW(install, name, &empty, &size);
    if (status != ERROR_MORE_DATA) return {};
    std::wstring result(size + 1, L'\0');
    size += 1;
    if (MsiGetPropertyW(install, name, result.data(), &size) != ERROR_SUCCESS) return {};
    result.resize(size);
    return result;
}

UINT Fail(MSIHANDLE install, const wchar_t* text, HRESULT code) {
    const MSIHANDLE record = MsiCreateRecord(2);
    MsiRecordSetStringW(record, 0, L"HONOR Hardware Control: [1] ([2])");
    MsiRecordSetStringW(record, 1, text);
    wchar_t error[16]{};
    swprintf_s(error, L"0x%08lX", static_cast<unsigned long>(code));
    MsiRecordSetStringW(record, 2, error);
    MsiProcessMessage(install, INSTALLMESSAGE_ERROR, record);
    MsiCloseHandle(record);
    return ERROR_INSTALL_FAILURE;
}

bool ExecutableInUse(const std::wstring& path) {
    const auto end = path.find_last_of(L'\\');
    const wchar_t* name = path.c_str() + (end == std::wstring::npos ? 0 : end + 1);
    const HANDLE raw = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (raw == INVALID_HANDLE_VALUE) return true;
    const Handle snapshot(raw);
    PROCESSENTRY32W entry{sizeof(entry)};
    if (!Process32FirstW(snapshot.value, &entry)) return true;
    do {
        if (CompareStringOrdinal(entry.szExeFile, -1, name, -1, TRUE) != CSTR_EQUAL) continue;
        const Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID));
        wchar_t executable[32768]{};
        DWORD length = ARRAYSIZE(executable);
        if (process.value && QueryFullProcessImageNameW(process.value, 0, executable, &length) &&
            CompareStringOrdinal(path.c_str(), -1, executable, -1, TRUE) == CSTR_EQUAL) return true;
    } while (Process32NextW(snapshot.value, &entry));
    return false;
}

bool ProtectedPath(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    PSID owner{};
    PACL dacl{};
    PSECURITY_DESCRIPTOR security{};
    if (GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
            &owner, nullptr, &dacl, nullptr, &security) != ERROR_SUCCESS) return false;
    PSID trustedInstaller{};
    if (!ConvertStringSidToSidW(L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464", &trustedInstaller)) {
        LocalFree(security);
        return false;
    }
    const auto trusted = [trustedInstaller](PSID sid) {
        return sid && (IsWellKnownSid(sid, WinLocalSystemSid) || IsWellKnownSid(sid, WinBuiltinAdministratorsSid) ||
            EqualSid(sid, trustedInstaller));
    };
    bool safe = dacl && trusted(owner);
    constexpr DWORD modification = FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES |
        FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL;
    for (DWORD index = 0; safe && index < dacl->AceCount; ++index) {
        void* entry{};
        safe = GetAce(dacl, index, &entry) != FALSE;
        if (!safe) break;
        const auto* header = static_cast<const ACE_HEADER*>(entry);
        if (header->AceFlags & INHERIT_ONLY_ACE) continue;
        if (header->AceType == ACCESS_ALLOWED_ACE_TYPE) {
            const auto* allow = static_cast<const ACCESS_ALLOWED_ACE*>(entry);
            safe = !(allow->Mask & modification) || trusted(const_cast<DWORD*>(&allow->SidStart));
        } else {
            safe = header->AceType == ACCESS_DENIED_ACE_TYPE;
        }
    }
    LocalFree(trustedInstaller);
    LocalFree(security);
    return safe;
}

bool ExpectedDirectory(const std::wstring& path) {
    PWSTR programFiles{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFilesX64, KF_FLAG_DEFAULT_PATH, nullptr, &programFiles))) return false;
    const auto expected = std::wstring(programFiles) + L"\\HonorHardwareControl";
    CoTaskMemFree(programFiles);
    return CompareStringOrdinal(path.c_str(), -1, expected.c_str(), -1, TRUE) == CSTR_EQUAL;
}

HRESULT StopBackgroundHost(IRegisteredTask* task, const std::wstring& executable, const std::wstring& sid) {
    if (task) {
        const HRESULT hr = task->put_Enabled(VARIANT_FALSE);
        if (FAILED(hr)) return hr;
    }
    if (!StopHost(sid)) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    const auto deadline = GetTickCount64() + 5000;
    while (ExecutableInUse(executable)) {
        if (GetTickCount64() >= deadline) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        Sleep(50);
    }
    return S_OK;
}

HRESULT StartBackgroundHost(IRegisteredTask& task, const std::wstring& sid) {
    if (Ready(sid)) return S_OK;
    const HRESULT hr = Task::Run(task);
    if (hr == SCHED_E_USER_NOT_LOGGED_ON) return S_OK; // The logon trigger will handle the next session.
    if (FAILED(hr)) return hr;
    const auto deadline = GetTickCount64() + 10000;
    while (!Ready(sid)) {
        if (GetTickCount64() >= deadline) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        Sleep(50);
    }
    return S_OK;
}

HRESULT RestoreTask(Task& definition, const std::wstring& executable, TaskState previous, ComPtr<IRegisteredTask>& task) {
    if (previous == TaskState::absent) return task ? definition.Remove() : S_OK;
    const bool enabled = previous != TaskState::disabled;
    return task ? task->put_Enabled(enabled ? VARIANT_TRUE : VARIANT_FALSE) : definition.Register(executable, enabled, task);
}

enum class Stage { stop, apply, restore, stopNew, start, migrate };

UINT ChangeBackground(MSIHANDLE install, Stage stage) {
    const auto data = Property(install, L"CustomActionData");
    const size_t separator = data.find(L'|', 4);
    if (separator == std::wstring::npos) return Fail(install, L"Missing maintenance parameters", E_INVALIDARG);
    const auto previous = static_cast<TaskState>(data[0]);
    const auto previousSettings = static_cast<TaskState>(data[1]);
    const auto previousLed = static_cast<TaskState>(data[2]);
    const bool remove = data[3] == L'X';
    const bool enable = previous == TaskState::absent ? data[3] == L'A' : previous != TaskState::disabled;
    const std::wstring sid = data.substr(4, separator - 4);
    const std::wstring directory = data.substr(separator + 1);
    if (!ExpectedDirectory(directory)) return Fail(install, L"Unexpected installation directory", E_ACCESSDENIED);
    const auto executable = directory + L"\\HonorBackground.exe";
    const auto settingsExecutable = directory + L"\\HonorWin32.exe";
    const ComApartment com;
    Task scheduler;
    HRESULT hr = com.result;
    if (SUCCEEDED(hr)) {
        hr = CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_DYNAMIC_CLOAKING, nullptr);
        if (hr == RPC_E_TOO_LATE) hr = S_OK;
    }
    if (stage == Stage::migrate) {
        wchar_t product[39]{};
        if (FAILED(hr) || MsiEnumClientsExW(legacySettingsComponent, sid.c_str(), MSIINSTALLCONTEXT_USERUNMANAGED,
            0, product, nullptr, nullptr, nullptr) != ERROR_SUCCESS) return ERROR_SUCCESS;

        // An earlier elevated install might have created the old logon task with restricted permissions.
        if (FAILED(scheduler.Open(TaskKind::legacyTray, sid)) || FAILED(scheduler.Remove()) || !StopHost(sid, true))
            return ERROR_SUCCESS;
        const Objects objects(sid);
        if (objects.Valid()) {
            const Handle event(OpenEventW(EVENT_MODIFY_STATE, FALSE, objects.Name(migrateName).c_str()));
            if (event.value) SetEvent(event.value);
        }
        return ERROR_SUCCESS;
    }
    Task settings, led;
    if (SUCCEEDED(hr)) hr = scheduler.Open(TaskKind::tray, sid);
    if (SUCCEEDED(hr)) hr = settings.Open(TaskKind::settings, sid);
    if (SUCCEEDED(hr)) hr = led.Open(TaskKind::micLed, sid);
    ComPtr<IRegisteredTask> task, settingsTask, ledTask;
    TaskState current{}, currentSettings{}, currentLed{};
    if (SUCCEEDED(hr)) hr = scheduler.Inspect(executable, current, task);
    if (SUCCEEDED(hr)) hr = settings.Inspect(settingsExecutable, currentSettings, settingsTask);
    if (SUCCEEDED(hr)) hr = led.Inspect(settingsExecutable, currentLed, ledTask);
    if (FAILED(hr)) return Fail(install, L"Could not query the application tasks", hr);

    switch (stage) {
    case Stage::stop:
        if (settingsTask) hr = settingsTask->put_Enabled(VARIANT_FALSE);
        if (SUCCEEDED(hr) && ledTask) hr = ledTask->put_Enabled(VARIANT_FALSE);
        if (FAILED(hr)) break;
        if (ExecutableInUse(settingsExecutable))
            return Fail(install, L"Close Hardware Control and stop active display or fan controls before maintenance", E_ACCESSDENIED);
        hr = StopBackgroundHost(task.Get(), executable, sid);
        if (SUCCEEDED(hr) && remove && task) hr = scheduler.Remove();
        if (SUCCEEDED(hr) && remove && settingsTask) hr = settings.Remove();
        if (SUCCEEDED(hr) && remove && ledTask) hr = led.Remove();
        break;
    case Stage::apply:
        if (!ProtectedPath(directory))
            return Fail(install, L"The settings directory is not protected", E_ACCESSDENIED);
        if (!ProtectedPath(settingsExecutable))
            return Fail(install, L"The settings executable is not protected", E_ACCESSDENIED);
        hr = settings.Register(settingsExecutable, true, settingsTask);
        if (SUCCEEDED(hr)) hr = led.Register(settingsExecutable, true, ledTask);
        if (FAILED(hr)) return Fail(install, L"Could not register the administrator hardware tasks", hr);
        if (task) hr = task->put_Enabled(enable ? VARIANT_TRUE : VARIANT_FALSE);
        else if (enable || previous == TaskState::disabled) hr = scheduler.Register(executable, enable, task);
        break;
    case Stage::restore:
        hr = RestoreTask(settings, settingsExecutable, previousSettings, settingsTask);
        if (SUCCEEDED(hr)) hr = RestoreTask(led, settingsExecutable, previousLed, ledTask);
        if (SUCCEEDED(hr)) hr = RestoreTask(scheduler, executable, previous, task);
        if (SUCCEEDED(hr) && previous == TaskState::running && !Ready(sid)) hr = Task::Run(*task.Get());
        break;
    case Stage::stopNew:
        if (settingsTask) hr = settingsTask->put_Enabled(VARIANT_FALSE);
        if (SUCCEEDED(hr) && ledTask) hr = ledTask->put_Enabled(VARIANT_FALSE);
        if (SUCCEEDED(hr)) hr = StopBackgroundHost(task.Get(), executable, sid);
        break;
    case Stage::start:
        if (enable) hr = task ? StartBackgroundHost(*task.Get(), sid) : E_UNEXPECTED;
        if (FAILED(hr)) return Fail(install, L"Could not start the background after installation", hr);
        break;
    case Stage::migrate:
        break;
    }
    return SUCCEEDED(hr) ? ERROR_SUCCESS : Fail(install, L"Background maintenance failed", hr);
}
}

extern "C" __declspec(dllexport) UINT __stdcall InspectBackground(MSIHANDLE install) {
    auto directory = Property(install, L"AppFolder");
    if (!directory.empty() && directory.back() == L'\\') directory.pop_back();
    if (!ExpectedDirectory(directory) ||
        (GetFileAttributesW(directory.c_str()) != INVALID_FILE_ATTRIBUTES && !ProtectedPath(directory)))
        return Fail(install, L"Installation requires the protected Program Files directory", E_ACCESSDENIED);
    const auto settingsExecutable = directory + L"\\HonorWin32.exe";
    if (ExecutableInUse(settingsExecutable))
        return Fail(install, L"Close Hardware Control and stop active display or fan controls before maintenance", E_ACCESSDENIED);
    const auto previousOwner = InstalledTaskOwner();
    const auto sid = previousOwner.empty() ? Property(install, L"UserSID") : previousOwner;
    if (MsiSetPropertyW(install, L"InstallerTaskOwner", sid.c_str()) != ERROR_SUCCESS)
        return Fail(install, L"Could not identify the installing user", E_FAIL);
    const ComApartment com;
    Task scheduler, settings, led;
    HRESULT hr = com.result;
    if (SUCCEEDED(hr)) hr = scheduler.Open(TaskKind::tray, sid);
    if (SUCCEEDED(hr)) hr = settings.Open(TaskKind::settings, sid);
    if (SUCCEEDED(hr)) hr = led.Open(TaskKind::micLed, sid);
    TaskState state{}, settingsState{}, ledState{};
    ComPtr<IRegisteredTask> registered, registeredSettings, registeredLed;
    if (SUCCEEDED(hr)) hr = scheduler.Inspect(directory + L"\\HonorBackground.exe", state, registered);
    if (SUCCEEDED(hr)) hr = settings.Inspect(settingsExecutable, settingsState, registeredSettings);
    if (SUCCEEDED(hr)) hr = led.Inspect(settingsExecutable, ledState, registeredLed);
    if (FAILED(hr)) return Fail(install, L"Could not inspect the application tasks", hr);
    const bool remove = Property(install, L"REMOVE") == L"ALL";
    const std::wstring data = std::wstring{static_cast<wchar_t>(state), static_cast<wchar_t>(settingsState), static_cast<wchar_t>(ledState),
        remove ? L'X' : previousOwner.empty() ? L'A' : L'I'} + sid + L'|' + directory;
    const wchar_t* names[]{L"StopBackground", L"ApplyBackground", L"RestoreBackground", L"StopNewBackground", L"StartBackground", L"SignalLegacyCleanup"};
    for (const auto* name : names) {
        if (MsiSetPropertyW(install, name, data.c_str()) != ERROR_SUCCESS)
            return Fail(install, L"Could not prepare background maintenance", E_FAIL);
    }
    return ERROR_SUCCESS;
}

extern "C" __declspec(dllexport) UINT __stdcall StopBackground(MSIHANDLE install) {
    return ChangeBackground(install, Stage::stop);
}
extern "C" __declspec(dllexport) UINT __stdcall ApplyBackground(MSIHANDLE install) {
    return ChangeBackground(install, Stage::apply);
}
extern "C" __declspec(dllexport) UINT __stdcall RestoreBackground(MSIHANDLE install) {
    return ChangeBackground(install, Stage::restore);
}
extern "C" __declspec(dllexport) UINT __stdcall StopNewBackground(MSIHANDLE install) {
    return ChangeBackground(install, Stage::stopNew);
}

extern "C" __declspec(dllexport) UINT __stdcall StartBackground(MSIHANDLE install) {
    return ChangeBackground(install, Stage::start);
}
extern "C" __declspec(dllexport) UINT __stdcall SignalLegacyCleanup(MSIHANDLE install) {
    return ChangeBackground(install, Stage::migrate);
}
#ifdef HONOR_INSTALLER_TEST
extern "C" __declspec(dllexport) UINT __stdcall RejectTestUpgrade(MSIHANDLE install) {
    return Fail(install, L"Intentional installation failure for rollback testing", E_FAIL);
}
#endif

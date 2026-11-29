#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <msiquery.h>
#include <tlhelp32.h>
#include "BackgroundTask.h"

#pragma comment(lib, "msi.lib")

namespace {
using namespace background;

struct ComApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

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

enum class Stage { stop, apply, restore, resume };

UINT ChangeBackground(MSIHANDLE install, Stage stage) {
    const auto data = Property(install, L"CustomActionData");
    if (data.size() < 3) return Fail(install, L"Missing maintenance parameters", E_INVALIDARG);
    const auto previous = static_cast<TaskState>(data[0]);
    const bool remove = data[1] == L'X';
    const std::wstring directory = data.substr(2);
    const auto executable = directory + L"HonorBackground.exe";
    const ComApartment com;
    Task scheduler;
    HRESULT hr = com.result;
    if (SUCCEEDED(hr)) {
        hr = CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_DYNAMIC_CLOAKING, nullptr);
        if (hr == RPC_E_TOO_LATE) hr = S_OK;
    }
    if (SUCCEEDED(hr)) hr = scheduler.Open();
    ComPtr<IRegisteredTask> task;
    TaskState current{};
    if (SUCCEEDED(hr)) hr = scheduler.Inspect(executable, current, task);
    if (FAILED(hr)) return Fail(install, L"Could not query the background task", hr);

    switch (stage) {
    case Stage::stop:
        if (ExecutableInUse(directory + L"HonorWin32.exe"))
            return Fail(install, L"Close Hardware Control and stop active display or fan controls before maintenance", E_ACCESSDENIED);
        if (task) hr = task->put_Enabled(VARIANT_FALSE);
        if (SUCCEEDED(hr) && !StopHost()) hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        if (SUCCEEDED(hr)) {
            const auto deadline = GetTickCount64() + 5000;
            while (ExecutableInUse(executable)) {
                if (GetTickCount64() >= deadline)
                    return Fail(install, L"The old background executable did not exit", HRESULT_FROM_WIN32(ERROR_TIMEOUT));
                Sleep(50);
            }
        }
        if (SUCCEEDED(hr) && remove && task) hr = scheduler.Remove();
        break;
    case Stage::apply:
        if (!remove && previous != TaskState::absent) {
            if (!task) hr = scheduler.Register(executable, previous != TaskState::disabled, task);
            else hr = task->put_Enabled(previous != TaskState::disabled ? VARIANT_TRUE : VARIANT_FALSE);
        }
        break;
    case Stage::restore:
        if (previous == TaskState::absent) {
            if (task) hr = scheduler.Remove();
        } else {
            if (!task) hr = scheduler.Register(executable, previous != TaskState::disabled, task);
            else hr = task->put_Enabled(previous != TaskState::disabled ? VARIANT_TRUE : VARIANT_FALSE);
            if (SUCCEEDED(hr) && previous == TaskState::running && !Ready()) hr = Task::Run(*task.Get());
        }
        break;
    case Stage::resume:
        if (previous == TaskState::running && !Ready() && task) hr = Task::Run(*task.Get());
        break;
    }
    return SUCCEEDED(hr) ? ERROR_SUCCESS : Fail(install, L"Background maintenance failed", hr);
}
}

extern "C" __declspec(dllexport) UINT __stdcall InspectBackground(MSIHANDLE install) {
    auto directory = Property(install, L"APPFOLDER");
    if (directory.empty()) return Fail(install, L"Missing installation directory", E_INVALIDARG);
    if (directory.back() != L'\\') directory.push_back(L'\\');
    if (ExecutableInUse(directory + L"HonorWin32.exe"))
        return Fail(install, L"Close Hardware Control and stop active display or fan controls before maintenance", E_ACCESSDENIED);
    const ComApartment com;
    Task scheduler;
    HRESULT hr = com.result;
    if (SUCCEEDED(hr)) hr = scheduler.Open();
    TaskState state{};
    ComPtr<IRegisteredTask> registered;
    if (SUCCEEDED(hr)) hr = scheduler.Inspect(directory + L"HonorBackground.exe", state, registered);
    if (FAILED(hr)) return Fail(install, L"Could not inspect the current background task", hr);
    const bool remove = Property(install, L"REMOVE") == L"ALL";
    const std::wstring data = std::wstring{static_cast<wchar_t>(state), remove ? L'X' : L'I'} + directory;
    const wchar_t* names[]{L"StopBackground", L"ApplyBackground", L"RestoreBackground", L"ResumeBackground"};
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
extern "C" __declspec(dllexport) UINT __stdcall ResumeBackground(MSIHANDLE install) {
    return ChangeBackground(install, Stage::resume);
}
#ifdef HONOR_INSTALLER_TEST
extern "C" __declspec(dllexport) UINT __stdcall RejectTestUpgrade(MSIHANDLE install) {
    return Fail(install, L"Intentional upgrade failure for rollback testing", E_FAIL);
}
#endif

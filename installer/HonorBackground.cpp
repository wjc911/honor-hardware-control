#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <msi.h>
#include <strsafe.h>
#include <tlhelp32.h>

#include "AppResource.h"
#include "BackgroundInput.h"
#include "BackgroundRecovery.h"
#include "BackgroundPower.h"

#pragma comment(lib, "shell32.lib")

namespace {
using namespace background;
constexpr UINT openSettings = WM_APP + 1;
constexpr UINT trayMessage = WM_APP + 2;
constexpr UINT trayId = 1;
UINT taskbarCreated{};
MicrophoneHotkey* microphone{};
VolumeEdge* edge{};
BackgroundRecovery* recovery{};
EppRecovery* eppRecovery{};

std::wstring SettingsPath() {
    const auto path = ModulePath();
    const auto end = path.find_last_of(L'\\');
    return end == std::wstring::npos ? std::wstring{} : path.substr(0, end + 1) + L"HonorWin32.exe";
}

bool LocalDesktop() {
    DWORD session{};
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) || session != WTSGetActiveConsoleSessionId()) return false;
    const HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop) return false;
    wchar_t name[64]{};
    const bool active = GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), nullptr) &&
        CompareStringOrdinal(name, -1, L"Default", -1, TRUE) == CSTR_EQUAL;
    CloseDesktop(desktop);
    return active;
}

bool HonorHandlesHotkeys() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return true;
    const Handle close(snapshot);
    PROCESSENTRY32W process{sizeof(process)};
    for (BOOL more = Process32FirstW(snapshot, &process); more; more = Process32NextW(snapshot, &process)) {
        for (const auto* name : {L"PCManager.exe", L"MBAMessageCenter.exe", L"MBAProcessWatcher.exe"}) {
            if (CompareStringOrdinal(process.szExeFile, -1, name, -1, TRUE) == CSTR_EQUAL) return true;
        }
    }
    return false;
}

HRESULT OpenSettingsWindow(HWND owner, bool quiet = false) {
    const auto executable = SettingsPath();
    const HRESULT hr = executable.empty() ? E_UNEXPECTED : background::OpenSettings(executable);
    if (FAILED(hr) && !quiet)
        MessageBoxW(owner, L"Windows could not open the hardware settings for this account.",
                    L"HONOR Hardware Control", MB_OK | MB_ICONERROR);
    return hr;
}

void UpdateTray(HWND window, DWORD message) {
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = window;
    icon.uID = trayId;
    if (message == NIM_ADD) {
        const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(window, GWLP_HINSTANCE));
        icon.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_HARDWARE_CONTROL),
            IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        icon.uCallbackMessage = trayMessage;
        StringCchCopyW(icon.szTip, ARRAYSIZE(icon.szTip), L"HONOR Hardware Control");
    }
    if (Shell_NotifyIconW(message, &icon) && message == NIM_ADD) {
        icon.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &icon);
    }
}

LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM value, LPARAM data) {
    if (taskbarCreated && message == taskbarCreated) {
        UpdateTray(window, NIM_ADD);
        return 0;
    }
    if (message == trayMessage) {
        const UINT action = LOWORD(data);
        if (action == NIN_SELECT || action == NIN_KEYSELECT) OpenSettingsWindow(window);
        return 0;
    }
    if (message == openSettings) {
        if (LocalDesktop() && !HonorHandlesHotkeys()) OpenSettingsWindow(window);
        return 0;
    }
    if (message == micHotkeyMessage) {
        if (microphone && LocalDesktop() && !HonorHandlesHotkeys()) microphone->Toggle();
        return 0;
    }
    if (message == micEndpointMessage && microphone) { microphone->Rebind(); return 0; }
    if (message == micStateMessage && microphone) { microphone->SyncLed(); return 0; }
    if (message == volumePreferenceMessage && edge) { edge->Refresh(); return 0; }
    if (eppRecovery) {
        if (message == WM_TIMER && value == EppRecovery::timer) {
            eppRecovery->Dispatch();
            return 0;
        }
        if (message == WM_POWERBROADCAST) eppRecovery->PowerEvent(value, data);
    }
    if (recovery) {
        if (message == WM_TIMER && value == BackgroundRecovery::timer) {
            recovery->Dispatch();
            return 0;
        }
        if (message == WM_TIMER && value == BackgroundRecovery::colorCheckTimer) {
            recovery->RecheckColors();
            return 0;
        }
        if (message == WM_WTSSESSION_CHANGE && (value == WTS_SESSION_UNLOCK || value == WTS_CONSOLE_CONNECT))
            recovery->Wake();
        if (message == recoveryComplete) {
            if (recovery->Complete(static_cast<UINT>(value), data != 0) && edge) edge->Refresh(true);
            return 0;
        }
        const auto configuration = devices::PanelConfigurationChangedMessage();
        if (message == WM_DISPLAYCHANGE || (configuration && message == configuration))
            recovery->DisplayChanged();
        if (message == WM_DEVICECHANGE && value == DBT_DEVNODES_CHANGED) recovery->Queue(BackgroundRecovery::touchpad);
        if (message == WM_POWERBROADCAST) {
            if (value == PBT_APMRESUMEAUTOMATIC && microphone) microphone->Rebind();
            if (recovery->PowerEvent(value, data)) return TRUE;
        }
    }
    if (message == WM_CLOSE || (message == WM_ENDSESSION && value)) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, value, data);
}

void Listen(HWND window, HANDLE stop) {
    const Handle stopHandle(stop);
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
    if (SUCCEEDED(CoEnableCallCancellation(nullptr))) {
        ComPtr<IWbemServices> service;
        ComPtr<IEnumWbemClassObject> events;
        const Bstr wql(L"WQL"), query(L"SELECT InstanceName, Force FROM OemWMIEvent WHERE Active=TRUE AND (Force=647 OR Force=650)");
        if (SUCCEEDED(devices::ConnectWmi(service)) &&
            SUCCEEDED(CoSetProxyBlanket(service.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                                       RPC_C_AUTHN_LEVEL_PKT_PRIVACY, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE)) &&
            SUCCEEDED(service->ExecNotificationQuery(wql.value, query.value,
                WBEM_FLAG_RETURN_IMMEDIATELY | WBEM_FLAG_FORWARD_ONLY, nullptr, events.GetAddressOf()))) {
            while (WaitForSingleObject(stop, 0) == WAIT_TIMEOUT) {
                ComPtr<IWbemClassObject> event;
                ULONG received{};
                if (FAILED(events->Next(WBEM_INFINITE, 1, event.GetAddressOf(), &received)) || received != 1) break;
                VARIANT source{}, force{};
                if (SUCCEEDED(event->Get(L"InstanceName", 0, &source, nullptr, nullptr)) &&
                    source.vt == VT_BSTR && source.bstrVal &&
                    CompareStringOrdinal(source.bstrVal, -1, L"ACPI\\PNP0C14\\HWMI_0", -1, TRUE) == CSTR_EQUAL &&
                    SUCCEEDED(event->Get(L"Force", 0, &force, nullptr, nullptr))) {
                    const auto code = force.vt == VT_I4 ? static_cast<DWORD>(force.lVal) :
                        force.vt == VT_UI4 ? force.ulVal : 0;
                    if (code == 650) PostMessageW(window, openSettings, 0, 0);
                    if (code == 647) PostMessageW(window, micHotkeyMessage, 0, 0);
                }
                VariantClear(&force);
                VariantClear(&source);
            }
        }
        events.Reset();
        service.Reset();
        CoDisableCallCancellation(nullptr);
    }
    CoUninitialize();
}

void RemoveLegacyInstallation() {
    // This component GUID is specific to the old per-user package.
    const auto installerLibrary = LoadLibraryExW(L"msi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!installerLibrary) return;
    const auto enumerate = reinterpret_cast<decltype(&MsiEnumClientsExW)>(GetProcAddress(installerLibrary, "MsiEnumClientsExW"));
    wchar_t product[39]{};
    const bool found = enumerate && enumerate(legacySettingsComponent, nullptr,
        MSIINSTALLCONTEXT_USERUNMANAGED, 0, product, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    FreeLibrary(installerLibrary);
    if (!found) return;
    wchar_t directory[MAX_PATH]{};
    const auto length = GetSystemDirectoryW(directory, ARRAYSIZE(directory));
    if (!length || length >= ARRAYSIZE(directory)) return;
    const auto installer = std::wstring(directory) + L"\\msiexec.exe";
    for (int attempt = 0; attempt < 20; ++attempt) {
        auto command = L"\"" + installer + L"\" /x " + product + L" /qn /norestart";
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(installer.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
            nullptr, nullptr, &startup, &process)) return;
        const Handle child(process.hProcess), thread(process.hThread);
        DWORD exitCode{};
        if (WaitForSingleObject(child.value, INFINITE) != WAIT_OBJECT_0 ||
            !GetExitCodeProcess(child.value, &exitCode) || exitCode != ERROR_INSTALL_ALREADY_RUNNING) return;
        Sleep(750); // The new package's MSI session may hold the installer lock just after commit.
    }
}

int Hold(HINSTANCE instance) {
    Objects objects;
    if (!objects.Valid()) return 2;
    const Handle owner(CreateMutexW(objects.Security(), FALSE, objects.Name(ownerName).c_str()));
    if (!owner.value) return 2;
    const auto ownership = WaitForSingleObject(owner.value, 0);
    if (ownership == WAIT_TIMEOUT) return 0;
    if (ownership != WAIT_OBJECT_0 && ownership != WAIT_ABANDONED) return 2;
    const Handle stop(CreateEventW(objects.Security(), TRUE, FALSE, objects.Name(stopName).c_str()));
    const Handle ready(CreateEventW(objects.Security(), TRUE, FALSE, objects.Name(readyName).c_str()));
    const Handle migrate(CreateEventW(objects.Security(), FALSE, FALSE, objects.Name(migrateName).c_str()));
    if (!stop.value || !ready.value || !migrate.value || !ResetEvent(stop.value) || !ResetEvent(ready.value)) return 3;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW type{};
    type.hInstance = instance;
    type.lpfnWndProc = Procedure;
    type.lpszClassName = L"HonorHardwareControlTray";
    if (!RegisterClassW(&type)) return 4;
    const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, type.lpszClassName, nullptr,
                                       WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!window) return 4;
    RegisterApplicationRestart(L"--run", RESTART_NO_CRASH | RESTART_NO_HANG | RESTART_NO_REBOOT);
    std::thread listener;
    const bool supported = devices::IsCharacterizedHonor();
    if (supported) {
        HANDLE copy{};
        const HANDLE self = GetCurrentProcess();
        if (!DuplicateHandle(self, stop.value, self, &copy, 0, FALSE, DUPLICATE_SAME_ACCESS)) return 5;
        try {
            listener = std::thread(Listen, window, copy);
        } catch (const std::system_error&) {
            CloseHandle(copy);
            return 5;
        }
    }
    MicrophoneHotkey micInput;
    VolumeEdge edgeInput;
    if (supported && !HonorHandlesHotkeys()) {
        microphone = &micInput;
        edge = &edgeInput;
        micInput.Start(window);
        edgeInput.Start(window);
    }
    BackgroundRecovery reapply;
    recovery = &reapply;
    reapply.Start(window, edge != nullptr);
    EppRecovery restoreEpp;
    eppRecovery = &restoreEpp;
    restoreEpp.Start(window);
    UpdateTray(window, NIM_ADD);
    const bool announced = SetEvent(ready.value) != FALSE;
    bool running = announced;
    DWORD wait = WAIT_OBJECT_0;
    bool migrationStarted = false;
    while (running) {
        const HANDLE events[]{stop.value, migrate.value, edgeInput.Event()};
        const DWORD count = events[2] ? ARRAYSIZE(events) : ARRAYSIZE(events) - 1;
        wait = MsgWaitForMultipleObjects(count, events, FALSE, INFINITE, QS_ALLINPUT);
        if (wait == WAIT_OBJECT_0 + 1) {
            if (!migrationStarted) {
                try {
                    std::thread(RemoveLegacyInstallation).detach();
                    migrationStarted = true;
                } catch (const std::system_error&) {
                    // The previously installed package remains available if cleanup cannot start.
                }
            }
            continue;
        }
        if (count == ARRAYSIZE(events) && wait == WAIT_OBJECT_0 + 2) {
            edgeInput.FinishRead(window, LocalDesktop());
            continue;
        }
        if (wait != WAIT_OBJECT_0 + count) break;
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) { running = false; break; }
            DispatchMessageW(&message);
        }
    }
    ResetEvent(ready.value);
    SetEvent(stop.value);
    if (listener.joinable()) {
        const HANDLE thread = listener.native_handle();
        for (int attempt = 0; attempt < 10; ++attempt) {
            CoCancelCall(GetThreadId(thread), 0);
            if (WaitForSingleObject(thread, 20) == WAIT_OBJECT_0) { listener.join(); break; }
        }
        if (listener.joinable()) listener.detach();
    }
    eppRecovery = nullptr;
    restoreEpp.Stop();
    recovery = nullptr;
    reapply.Stop();
    microphone = nullptr;
    edge = nullptr;
    UpdateTray(window, NIM_DELETE);
    DestroyWindow(window);
    ReleaseMutex(owner.value);
    return announced && wait != WAIT_FAILED ? 0 : 6;
}

HRESULT Configure(bool enabled) {
    const std::wstring executable = ModulePath();
    if (executable.empty()) return E_FAIL;
    Task scheduler;
    HRESULT hr = scheduler.Open();
    if (FAILED(hr)) return hr;
    TaskState state{};
    ComPtr<IRegisteredTask> task;
    hr = scheduler.Inspect(executable, state, task);
    if (FAILED(hr)) return hr;
    if (enabled) {
        hr = scheduler.Register(executable, true, task);
        if (SUCCEEDED(hr) && !Ready()) hr = Task::Run(*task.Get());
        return hr;
    }
    if (task) hr = task->put_Enabled(VARIANT_FALSE);
    if (SUCCEEDED(hr)) hr = StopHost() ? scheduler.Remove() : E_FAIL;
    if (FAILED(hr) && task && state != TaskState::disabled) task->put_Enabled(VARIANT_TRUE);
    return hr;
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int count{};
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return 2;
    const std::wstring mode = count >= 2 ? args[1] : L"";
    const bool quiet = count == 3 && std::wstring_view(args[2]) == L"--quiet";
    LocalFree(args);
    if (count != 2 && !(quiet && (mode == L"--enable" || mode == L"--disable" || mode == L"--open"))) return 2;
    if (mode == L"--status") return background::Ready() ? 0 : 1;
    if (mode == L"--stop") return background::StopHost() ? 0 : 1;
    const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com)) return 2;
    int result = 2;
    if (mode == L"--run") result = Hold(instance);
    else if (mode == L"--open") result = static_cast<int>(OpenSettingsWindow(nullptr, quiet));
    else if (mode == L"--enable" || mode == L"--disable") {
        const bool enabled = mode == L"--enable";
        const HRESULT hr = Configure(enabled);
        if (!quiet) {
            const auto* message = FAILED(hr) ? L"Windows could not complete the background task change." :
                enabled ? L"Background hotkeys are enabled at sign-in." : L"Background hotkeys have been disabled.";
            MessageBoxW(nullptr, message, L"HONOR Hardware Control", MB_OK | (FAILED(hr) ? MB_ICONERROR : MB_ICONINFORMATION));
        }
        result = SUCCEEDED(hr) ? 0 : static_cast<int>(hr);
    }
    CoUninitialize();
    return result;
}

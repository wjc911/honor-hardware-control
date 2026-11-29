#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <wbemidl.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <wrl/client.h>
extern "C" {
#include <hidsdi.h>
}

#include <cstdio>
#include <filesystem>
#include <share.h>
#include <string>

#include "NativeToast.h"

using Microsoft::WRL::ComPtr;

namespace {
constexpr UINT eventMessage = WM_APP + 1;
FILE* logFile = nullptr;
bool applyActions = false;
bool closing = false;
bool changedMic = false;
BOOL originalMute = FALSE;
BOOL lastMute = FALSE;
ComPtr<IAudioEndpointVolume> microphone;
native::Toast toast;

void Log(const char* stage, long value, long detail = 0) {
    SYSTEMTIME time{};
    GetLocalTime(&time);
    fprintf(logFile, "%02u:%02u:%02u.%03u %s %ld %ld\n", time.wHour, time.wMinute,
            time.wSecond, time.wMilliseconds, stage, value, detail);
    fflush(logFile);
}

HRESULT GetDefaultEndpoint(EDataFlow flow, ComPtr<IMMDevice>& device) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT result = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&enumerator));
    if (FAILED(result)) return result;
    return enumerator->GetDefaultAudioEndpoint(flow, eConsole, &device);
}

HRESULT ActivateVolume(IMMDevice* device, ComPtr<IAudioEndpointVolume>& volume) {
    return device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr,
                            reinterpret_cast<void**>(volume.ReleaseAndGetAddressOf()));
}

HRESULT GetMicrophone() {
    ComPtr<IMMDevice> device;
    const HRESULT result = GetDefaultEndpoint(eCapture, device);
    if (FAILED(result)) return result;
    return ActivateVolume(device.Get(), microphone);
}

int CheckRenderVolume(const std::wstring& level, const std::wstring& expectedDevice, bool mute) {
    ComPtr<IMMDevice> device;
    HRESULT result = GetDefaultEndpoint(eRender, device);
    if (FAILED(result)) return 1;
    LPWSTR id = nullptr;
    result = device->GetId(&id);
    if (FAILED(result) || !id) return 2;
    std::wstring actualDevice(id);
    CoTaskMemFree(id);
    if (!expectedDevice.empty() && actualDevice != expectedDevice) return 3;
    ComPtr<IAudioEndpointVolume> volume;
    result = ActivateVolume(device.Get(), volume);
    if (FAILED(result)) return 4;
    if (!level.empty()) {
        wchar_t* end = nullptr;
        const float scalar = wcstof(level.c_str(), &end);
        if (end == level.c_str() || *end || !(scalar >= 0.0f && scalar <= 1.0f)) return 5;
        result = volume->SetMasterVolumeLevelScalar(scalar, nullptr);
        if (FAILED(result)) return 6;
        result = volume->SetMute(mute, nullptr);
        if (FAILED(result)) return 7;
    }
    float scalar = 0.0f;
    result = volume->GetMasterVolumeLevelScalar(&scalar);
    BOOL muted = FALSE;
    if (SUCCEEDED(result)) result = volume->GetMute(&muted);
    if (FAILED(result)) return 8;
    fprintf(logFile, "%ls\n%.9g\n%d\n", actualDevice.c_str(), scalar, muted != FALSE);
    return 0;
}

native::Notice ToggleMicrophone() {
    HRESULT result = microphone ? S_OK : GetMicrophone();
    BOOL before = FALSE;
    BOOL after = FALSE;
    if (SUCCEEDED(result)) result = microphone->GetMute(&before);
    if (SUCCEEDED(result)) {
        if (!changedMic) originalMute = before;
        result = microphone->SetMute(!before, nullptr);
        if (SUCCEEDED(result)) {
            changedMic = true;
            lastMute = !before;
            result = microphone->GetMute(&after);
        }
    }
    if (FAILED(result) || after == before) {
        Log("microphone-error", result, after);
        return {native::Icon::warning, native::tr(L"麦克风切换未确认"), native::tr(L"读取当前输入设备时出错"), native::bad};
    }
    Log("microphone-readback", before, after);
    return {native::Icon::microphone, after ? native::tr(L"麦克风已静音") : native::tr(L"麦克风已取消静音"), native::tr(L"当前默认输入设备")};
}

void RestoreMicrophone() {
    if (!changedMic) return;
    BOOL current = FALSE;
    HRESULT result = microphone->GetMute(&current);
    if (SUCCEEDED(result) && current == lastMute && current != originalMute) {
        result = microphone->SetMute(originalMute, nullptr);
        if (SUCCEEDED(result)) result = microphone->GetMute(&current);
    }
    Log("microphone-final", result, current);
}

void OpenSettings() {
    if (HWND existing = FindWindowW(L"HonorUiWin32", nullptr)) {
        ShowWindow(existing, SW_RESTORE);
        SetForegroundWindow(existing);
        return;
    }
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return;
    const auto ui = std::filesystem::path(path).parent_path().parent_path() / L"Win32" / L"HonorWin32.exe";
    const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", ui.c_str(), nullptr,
                                                               nullptr, SW_SHOWNORMAL));
    Log("settings-launch", static_cast<long>(result));
}

LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case eventMessage: {
        if (closing) return 0;
        const auto language = native::ResolveUiLanguage();
        if (native::uiLanguage != language) {
            toast.Dismiss();
            native::uiLanguage = language;
        }
        Log("event", static_cast<long>(wParam));
        switch (wParam) {
        case 643: toast.Show({native::Icon::keyboard, native::tr(L"触控板"), native::tr(L"收到启用热键 · 状态待确认")}); break;
        case 675: toast.Show({native::Icon::keyboard, native::tr(L"触控板"), native::tr(L"收到停用热键 · 状态待确认")}); break;
        case 647:
            toast.Show(applyActions ? ToggleMicrophone() :
                       native::Notice{native::Icon::microphone, native::tr(L"麦克风"), native::tr(L"收到静音热键")});
            break;
        case 648: toast.Show({native::Icon::camera, native::tr(L"摄像头隐私"), native::tr(L"收到隐私热键 · 状态待确认")}); break;
        case 650:
            if (applyActions) OpenSettings();
            else toast.Show({native::Icon::sliders, native::tr(L"打开硬件控制"), native::tr(L"收到设置热键")});
            break;
        case 689: case 690: case 691: case 692:
            toast.Show({native::Icon::keyboard, native::tr(L"键盘背光"), native::tr(L"收到背光热键 · 档位待确认")});
            break;
        }
        return 0;
    }
    case WM_CLOSE:
        closing = true;
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

struct Subscription {
    HWND window;
    HANDLE stop;
};

struct HidReader {
    HANDLE device = INVALID_HANDLE_VALUE;
    OVERLAPPED read{};
    BYTE report[9]{};
    unsigned reports = 0;

    ~HidReader() {
        if (device != INVALID_HANDLE_VALUE) {
            if (read.hEvent) {
                CancelIoEx(device, &read);
                DWORD received = 0;
                GetOverlappedResult(device, &read, &received, TRUE);
            }
            CloseHandle(device);
        }
        if (read.hEvent) CloseHandle(read.hEvent);
    }

    bool ReadNext() {
        ResetEvent(read.hEvent);
        if (ReadFile(device, report, sizeof(report), nullptr, &read)) return true;
        const DWORD error = GetLastError();
        if (error == ERROR_IO_PENDING) return true;
        Log("hid-read-error", error);
        return false;
    }

    bool Start(const wchar_t* path) {
        device = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (device == INVALID_HANDLE_VALUE) {
            Log("hid-open-error", GetLastError());
            return false;
        }
        HIDD_ATTRIBUTES attributes{sizeof(HIDD_ATTRIBUTES)};
        HIDP_CAPS caps{};
        PHIDP_PREPARSED_DATA parsed = nullptr;
        if (!HidD_GetAttributes(device, &attributes) || !HidD_GetPreparsedData(device, &parsed)) return false;
        const NTSTATUS status = HidP_GetCaps(parsed, &caps);
        HidD_FreePreparsedData(parsed);
        if (status != HIDP_STATUS_SUCCESS || attributes.VendorID != 0x35cc || attributes.ProductID != 0x0104 ||
            caps.UsagePage != 0xff00 || caps.Usage != 1 || caps.InputReportByteLength != sizeof(report)) return false;
        read.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!read.hEvent || !ReadNext()) return false;
        Log("hid-ready", caps.InputReportByteLength);
        return true;
    }

    bool OnRead() {
        DWORD received = 0;
        if (!GetOverlappedResult(device, &read, &received, FALSE)) {
            Log("hid-read-error", GetLastError());
            return false;
        }
        if (received == sizeof(report)) ++reports;
        return ReadNext();
    }
};

HRESULT ReceiveEvents(const Subscription& subscription) {
    ComPtr<IWbemLocator> locator;
    HRESULT result = CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&locator));
    if (FAILED(result)) return result;
    ComPtr<IWbemServices> services;
    BSTR name = SysAllocString(L"ROOT\\WMI");
    result = name ? locator->ConnectServer(name, nullptr, nullptr, nullptr, WBEM_FLAG_CONNECT_USE_MAX_WAIT,
                                           nullptr, nullptr, &services) : E_OUTOFMEMORY;
    SysFreeString(name);
    if (FAILED(result)) return result;
    result = CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                               RPC_C_AUTHN_LEVEL_PKT_PRIVACY, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    if (FAILED(result)) return result;
    BSTR language = SysAllocString(L"WQL");
    BSTR query = SysAllocString(L"SELECT * FROM OemWMIEvent WHERE Active=TRUE AND "
                                 L"(Force=643 OR Force=647 OR Force=648 OR Force=650 OR Force=675 "
                                 L"OR Force=689 OR Force=690 OR Force=691 OR Force=692)");
    ComPtr<IEnumWbemClassObject> events;
    result = language && query ? services->ExecNotificationQuery(language, query,
                  WBEM_FLAG_RETURN_IMMEDIATELY | WBEM_FLAG_FORWARD_ONLY, nullptr, &events) : E_OUTOFMEMORY;
    SysFreeString(language);
    SysFreeString(query);
    if (FAILED(result)) return result;
    Log("ready", GetCurrentProcessId());
    while (WaitForSingleObject(subscription.stop, 0) != WAIT_OBJECT_0) {
        ComPtr<IWbemClassObject> object;
        ULONG count = 0;
        result = events->Next(WBEM_INFINITE, 1, &object, &count);
        if (FAILED(result) || count != 1) break;
        VARIANT source{};
        VARIANT code{};
        if (SUCCEEDED(object->Get(L"InstanceName", 0, &source, nullptr, nullptr)) &&
            source.vt == VT_BSTR && source.bstrVal &&
            CompareStringOrdinal(source.bstrVal, -1, L"ACPI\\PNP0C14\\HWMI_0", -1, TRUE) == CSTR_EQUAL &&
            SUCCEEDED(object->Get(L"Force", 0, &code, nullptr, nullptr)) &&
            (code.vt == VT_I4 || code.vt == VT_UI4)) {
            const WPARAM value = code.vt == VT_I4 ? static_cast<WPARAM>(code.lVal) : code.ulVal;
            PostMessageW(subscription.window, eventMessage, value, 0);
        }
        VariantClear(&source);
        VariantClear(&code);
    }
    return result;
}

DWORD WINAPI Watch(void* parameter) {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(result)) return static_cast<DWORD>(result);
    result = CoEnableCallCancellation(nullptr);
    if (SUCCEEDED(result)) {
        result = ReceiveEvents(*static_cast<const Subscription*>(parameter));
        CoDisableCallCancellation(nullptr);
    }
    Log("subscription-exit", result);
    CoUninitialize();
    return static_cast<DWORD>(result);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    native::SelectUiLanguage();
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 2) { LocalFree(argv); return 2; }
    logFile = _wfsopen(argv[1], L"w", _SH_DENYWR);
    applyActions = argc == 3 && std::wstring(argv[2]) == L"--actions";
    const std::wstring mode = argc >= 3 ? argv[2] : L"";
    const std::wstring hidPath = argc == 4 && mode == L"--hid" ? argv[3] : L"";
    const bool restoreVolume = argc == 6 && mode == L"--restore-volume";
    const std::wstring volume = restoreVolume ? argv[3] : L"";
    const std::wstring endpoint = restoreVolume ? argv[4] : L"";
    const bool mute = restoreVolume && std::wstring(argv[5]) == L"1";
    LocalFree(argv);
    if (!logFile) return 3;
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 4;
    if (mode == L"--get-volume" || !volume.empty()) {
        const int result = CheckRenderVolume(volume, endpoint, mute);
        CoUninitialize();
        fclose(logFile);
        return result;
    }
    if (FAILED(CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_PKT_PRIVACY,
                                   RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr))) return 5;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = WindowProcedure;
    wc.lpszClassName = L"HonorReplacementProbe";
    if (!RegisterClassW(&wc)) return 6;
    HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, wc.lpszClassName,
                                 WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!window) return 7;
    Subscription subscription{window, CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    if (!subscription.stop) return 8;
    HidReader hid;
    if (!hidPath.empty() && !hid.Start(hidPath.c_str())) return 11;
    DWORD workerId = 0;
    HANDLE worker = CreateThread(nullptr, 0, Watch, &subscription, 0, &workerId);
    if (!worker) return 9;
    DWORD eventCount = hid.read.hEvent ? 1 : 0;
    bool done = false;
    while (!done) {
        DWORD signal = MsgWaitForMultipleObjectsEx(eventCount, &hid.read.hEvent, INFINITE,
                                                  QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (eventCount && signal == WAIT_OBJECT_0 && !hid.OnRead()) break;
        if (signal == WAIT_FAILED) break;
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) { done = true; break; }
            DispatchMessageW(&message);
        }
    }
    RestoreMicrophone();
    microphone.Reset();
    SetEvent(subscription.stop);
    CoCancelCall(workerId, 0);
    if (WaitForSingleObject(worker, 2500) != WAIT_OBJECT_0) {
        Log("subscription-shutdown-timeout", 1);
        ExitProcess(10);
    }
    CloseHandle(worker);
    CloseHandle(subscription.stop);
    if (eventCount) Log("hid-reports", hid.reports);
    CoUninitialize();
    Log("finished", 0);
    fclose(logFile);
    return 0;
}

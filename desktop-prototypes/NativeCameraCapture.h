#pragma once

#include <algorithm>
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include "NativeDeviceState.h"

#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "delayimp.lib")

namespace devices {
enum class CameraCaptureResult : DWORD {
    picture = 0,
    dark = 20,
    absent,
    denied,
    failed,
    timeout,
    busy,
};

inline CameraCaptureResult CameraCaptureError(HRESULT hr) {
    return hr == E_ACCESSDENIED ? CameraCaptureResult::denied : CameraCaptureResult::failed;
}

inline CameraCaptureResult CaptureCameraFrames() {
    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 1);
    if (FAILED(hr)) return CameraCaptureError(hr);
    hr = attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (FAILED(hr)) return CameraCaptureError(hr);
    IMFActivate** devices{};
    UINT32 count{};
    hr = MFEnumDeviceSources(attributes.Get(), &devices, &count);
    if (FAILED(hr)) return CameraCaptureError(hr);
    ComPtr<IMFActivate> camera;
    unsigned matches = 0;
    for (UINT32 i = 0; i < count; ++i) {
        wchar_t* link{};
        UINT32 size{};
        if (SUCCEEDED(devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,
                                                      &link, &size))) {
            std::wstring path(link, size);
            CharLowerBuffW(path.data(), size);
            if (path.find(L"usb#vid_3277&pid_00a8&mi_00#") != path.npos) {
                camera = devices[i];
                ++matches;
            }
        }
        CoTaskMemFree(link);
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    if (matches != 1) return matches ? CameraCaptureResult::failed : CameraCaptureResult::absent;

    ComPtr<IMFMediaSource> source;
    hr = camera->ActivateObject(IID_PPV_ARGS(&source));
    if (FAILED(hr)) return CameraCaptureError(hr);
    const auto capture = [&]() {
        ComPtr<IMFAttributes> readerOptions;
        HRESULT result = MFCreateAttributes(&readerOptions, 1);
        if (FAILED(result)) return CameraCaptureError(result);
        result = readerOptions->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        if (FAILED(result)) return CameraCaptureError(result);
        ComPtr<IMFSourceReader> reader;
        result = MFCreateSourceReaderFromMediaSource(source.Get(), readerOptions.Get(), &reader);
        if (FAILED(result)) return CameraCaptureError(result);
        ComPtr<IMFMediaType> media;
        result = MFCreateMediaType(&media);
        if (SUCCEEDED(result)) result = media->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (SUCCEEDED(result)) result = media->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        if (SUCCEEDED(result)) result = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, media.Get());
        if (FAILED(result)) return CameraCaptureError(result);

        unsigned dark = 0;
        for (unsigned attempt = 0; attempt < 20; ++attempt) {
            ComPtr<IMFSample> sample;
            DWORD flags{};
            result = reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, nullptr, &sample);
            if (FAILED(result)) return CameraCaptureError(result);
            if (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) break;
            if (!sample) continue;
            ComPtr<IMFMediaBuffer> buffer;
            if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) continue;
            BYTE* pixels{};
            DWORD length{};
            if (FAILED(buffer->Lock(&pixels, nullptr, &length))) continue;
            unsigned visible = 0, sampled = 0;
            const DWORD stride = std::max<DWORD>(4, (length / 4096) & ~DWORD(3));
            for (DWORD offset = 0; offset + 3 < length; offset += stride) {
                if (std::max({pixels[offset], pixels[offset + 1], pixels[offset + 2]}) > 24) ++visible;
                ++sampled;
            }
            buffer->Unlock();
            if (sampled && visible * 50 > sampled) return CameraCaptureResult::picture;
            if (sampled && ++dark >= 8) return CameraCaptureResult::dark;
        }
        return CameraCaptureResult::failed;
    }();
    source->Shutdown();
    return capture;
}

inline int CameraCaptureWorker() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return static_cast<int>(CameraCaptureResult::failed);
    CameraCaptureResult result = CameraCaptureResult::failed;
    if (SUCCEEDED(MFStartup(MF_VERSION))) {
        result = CaptureCameraFrames();
        MFShutdown();
    }
    CoUninitialize();
    return static_cast<int>(result);
}

inline CameraCaptureResult CheckCameraFrames(HANDLE stop) {
    wchar_t program[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, program, static_cast<DWORD>(std::size(program)));
    if (!length || length >= std::size(program)) return CameraCaptureResult::failed;
    std::wstring command = L"\"" + std::wstring(program) + L"\" --camera-capture-worker";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(program, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &startup, &process)) return CameraCaptureResult::failed;
    CloseHandle(process.hThread);
    const HANDLE events[]{process.hProcess, stop};
    const auto wait = WaitForMultipleObjects(stop ? 2 : 1, events, FALSE, 6500);
    DWORD result = static_cast<DWORD>(CameraCaptureResult::failed);
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &result);
    else {
        result = static_cast<DWORD>(CameraCaptureResult::timeout);
        TerminateProcess(process.hProcess, result);
        WaitForSingleObject(process.hProcess, 1000);
    }
    CloseHandle(process.hProcess);
    return static_cast<CameraCaptureResult>(result);
}
}

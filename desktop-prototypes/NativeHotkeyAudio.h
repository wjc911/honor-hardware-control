#pragma once

#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <wrl/client.h>

namespace hotkeys {
using Microsoft::WRL::ComPtr;

inline ComPtr<IMMDeviceEnumerator> AudioDevices() {
    ComPtr<IMMDeviceEnumerator> devices;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices));
    return devices;
}

inline ComPtr<IAudioEndpointVolume> DefaultVolume(IMMDeviceEnumerator& devices, EDataFlow flow) {
    ComPtr<IMMDevice> endpoint;
    ComPtr<IAudioEndpointVolume> volume;
    if (SUCCEEDED(devices.GetDefaultAudioEndpoint(flow, eConsole, &endpoint)))
        endpoint->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr,
                           reinterpret_cast<void**>(volume.GetAddressOf()));
    return volume;
}

inline ComPtr<IAudioEndpointVolume> DefaultVolume(EDataFlow flow) {
    const auto devices = AudioDevices();
    return devices ? DefaultVolume(*devices.Get(), flow) : ComPtr<IAudioEndpointVolume>{};
}

inline void AdjustVolume(HWND origin, bool increase) {
    if (GetShellWindow()) {
        // A top-level window forwards an unhandled application command to the shell.
        const WORD command = increase ? APPCOMMAND_VOLUME_UP : APPCOMMAND_VOLUME_DOWN;
        DefWindowProcW(origin, WM_APPCOMMAND, reinterpret_cast<WPARAM>(origin),
                       MAKELPARAM(0, command | FAPPCOMMAND_KEY));
        return;
    }

    const auto endpoint = DefaultVolume(eRender);
    if (endpoint) {
        if (increase) endpoint->VolumeStepUp(nullptr);
        else endpoint->VolumeStepDown(nullptr);
    }
}
}

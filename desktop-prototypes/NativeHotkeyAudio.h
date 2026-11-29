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

inline void AdjustVolume(bool increase) {
    const WORD key = increase ? VK_VOLUME_UP : VK_VOLUME_DOWN;
    INPUT input[2]{};
    for (auto& event : input) {
        event.type = INPUT_KEYBOARD;
        event.ki.wVk = key;
        event.ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    }
    input[1].ki.dwFlags |= KEYEVENTF_KEYUP;
    const UINT dispatched = SendInput(ARRAYSIZE(input), input, sizeof(INPUT));
    if (dispatched != 0) {
        if (dispatched == 1) SendInput(1, &input[1], sizeof(INPUT));
        return;
    }

    // A higher-integrity foreground window can block media key injection.
    const auto endpoint = DefaultVolume(eRender);
    if (endpoint) {
        if (increase) endpoint->VolumeStepUp(nullptr);
        else endpoint->VolumeStepDown(nullptr);
    }
}
}

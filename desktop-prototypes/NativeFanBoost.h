#pragma once

#include "NativeDisplayControls.h"
#include "NativeFirmwareState.h"

namespace devices {
inline constexpr wchar_t fanBoostReady[] = L"Local\\HonorControl-FanBoostReady";
inline constexpr wchar_t fanBoostStop[] = L"Local\\HonorControl-FanBoostStop";
inline constexpr wchar_t fanBoostFinished[] = L"Local\\HonorControl-FanBoostFinished";
inline constexpr DWORD fanBoostDuration = 15000;

inline bool FanBoostActive() {
    const ReadingHandle ready(OpenEventW(SYNCHRONIZE, FALSE, fanBoostReady), CloseHandle);
    return ready && WaitForSingleObject(ready.get(), 0) == WAIT_OBJECT_0;
}

inline bool SetFanBoost(bool enabled) {
    if (FanBoostActive() == enabled) return true;
    if (enabled) return StartDisplayWorker(L"--fan-boost-worker", fanBoostReady, fanBoostStop);
    const ReadingHandle stop(OpenEventW(EVENT_MODIFY_STATE, FALSE, fanBoostStop), CloseHandle);
    const ReadingHandle finished(OpenEventW(SYNCHRONIZE, FALSE, fanBoostFinished), CloseHandle);
    return stop && finished && SetEvent(stop.get()) && WaitForSingleObject(finished.get(), 1500) == WAIT_OBJECT_0;
}

inline int RunFanBoost(HANDLE ready, HANDLE stop, HANDLE finished) {
    HonorFirmwareReader firmware;
    if (!IsCharacterizedHonor() || FAILED(firmware.Open())) return 2;
    std::array<BYTE, 2> temperature{};
    if (!firmware.Read(0x1604, temperature) || temperature[1] < 15 || temperature[1] > 65) return 3;

    std::array<unsigned, 2> speeds{};
    for (unsigned i = 0; i < speeds.size(); ++i) {
        HonorFirmwareReader::FanSpeed fan;
        if (!firmware.ReadFan(i, fan) || fan.automatic > 3200 || fan.actual > 3400) return 3;
        speeds[i] = std::max(25u, (std::max(fan.automatic, fan.actual) + 699) / 100);
        if (speeds[i] > 39) return 3;
    }

    const auto spinning = [&] {
        for (unsigned i = 0; i < speeds.size(); ++i) {
            HonorFirmwareReader::FanSpeed live;
            if (!firmware.ReadFan(i, live) || live.actual + 300 < 100 * speeds[i]) return false;
        }
        return true;
    };

    bool active = false;
    if (WaitForSingleObject(stop, 0) != WAIT_TIMEOUT) return 4;
    if (firmware.SetFanBoost(0, speeds[0]) && firmware.SetFanBoost(1, speeds[1])) {
        for (int attempt = 0; attempt < 4; ++attempt) {
            if (WaitForSingleObject(stop, 450) != WAIT_TIMEOUT) break;
            if (spinning()) {
                active = SetEvent(ready) != FALSE;
                const auto end = GetTickCount64() + fanBoostDuration;
                while (active && GetTickCount64() < end && WaitForSingleObject(stop, 1000) == WAIT_TIMEOUT) {
                    if (!firmware.Read(0x1604, temperature) || temperature[1] > 70) break;
                    HonorFirmwareReader::FanSpeed first, second;
                    if (!firmware.ReadFan(0, first) || !firmware.ReadFan(1, second) ||
                        first.automatic > 100 * speeds[0] || second.automatic > 100 * speeds[1]) break;
                }
                break;
            }
        }
    }
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (firmware.RestoreAutomaticFans()) {
            ResetEvent(ready);
            SetEvent(finished);
            return active ? 0 : 4;
        }
        Sleep(100);
    }
    return 5;
}

inline int HoldFanBoost() {
    const ReadingHandle owner(CreateMutexW(nullptr, FALSE, L"Local\\HonorControl-FanBoostOwner"), CloseHandle);
    if (!owner || GetLastError() == ERROR_ALREADY_EXISTS) return 1;
    const ReadingHandle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, fanBoostReady), CloseHandle);
    const ReadingHandle stop(CreateEventW(nullptr, TRUE, FALSE, fanBoostStop), CloseHandle);
    const ReadingHandle finished(CreateEventW(nullptr, TRUE, FALSE, fanBoostFinished), CloseHandle);
    if (!ready || !stop || !finished || FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
    const int result = RunFanBoost(ready.get(), stop.get(), finished.get());
    CoUninitialize();
    return result;
}
}

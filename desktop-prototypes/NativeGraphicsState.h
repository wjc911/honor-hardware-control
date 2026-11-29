#pragma once

#include <cmath>

#include "NativeFirmwareState.h"

namespace devices {
// IGCL 1.x ABI for the frequency getter. No overclock or power interfaces are used.
struct IgclInit {
    uint32_t size{sizeof(IgclInit)};
    uint8_t version{};
    uint32_t appVersion{0x00010001}, flags{1}, supportedVersion{};
    GUID application{};
};
struct IgclFrequencyProperties {
    uint32_t size{sizeof(IgclFrequencyProperties)};
    uint8_t version{};
    int32_t domain{-1};
    bool canControl{};
    double hardwareMin{}, hardwareMax{};
};
struct IgclFrequencyRange {
    uint32_t size{sizeof(IgclFrequencyRange)};
    uint8_t version{};
    double min{}, max{};
};
static_assert(sizeof(IgclInit) == 36 && sizeof(IgclFrequencyProperties) == 32 && sizeof(IgclFrequencyRange) == 24);

class IgclFrequencyReader {
public:
    IgclFrequencyReader() {
        const auto load = [&](const char* name) { return library_ ? GetProcAddress(library_, name) : nullptr; };
        library_ = LoadLibraryExW(L"ControlLib.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto init = reinterpret_cast<uint32_t(__cdecl*)(IgclInit*, void**)>(load("ctlInit"));
        close_ = reinterpret_cast<uint32_t(__cdecl*)(void*)>(load("ctlClose"));
        adapters_ = reinterpret_cast<Enumerate>(load("ctlEnumerateDevices"));
        domains_ = reinterpret_cast<Enumerate>(load("ctlEnumFrequencyDomains"));
        properties_ = reinterpret_cast<uint32_t(__cdecl*)(void*, IgclFrequencyProperties*)>(load("ctlFrequencyGetProperties"));
        range_ = reinterpret_cast<uint32_t(__cdecl*)(void*, IgclFrequencyRange*)>(load("ctlFrequencyGetRange"));
        setRange_ = reinterpret_cast<uint32_t(__cdecl*)(void*, const IgclFrequencyRange*)>(load("ctlFrequencySetRange"));
        clocks_ = reinterpret_cast<uint32_t(__cdecl*)(void*, uint32_t*, double*)>(load("ctlFrequencyGetAvailableClocks"));
        IgclInit args;
        if (init && close_ && adapters_ && domains_ && properties_ && range_ && init(&args, &session_) != 0)
            session_ = nullptr;
    }
    ~IgclFrequencyReader() {
        if (session_) close_(session_);
        if (library_) FreeLibrary(library_);
    }
    IgclFrequencyReader(const IgclFrequencyReader&) = delete;

    void* Core(bool& canControl) const {
        if (!session_) return nullptr;
        void* core{};
        for (const auto adapter : List(adapters_, session_)) {
            for (const auto domain : List(domains_, adapter)) {
                IgclFrequencyProperties properties;
                if (properties_(domain, &properties) == 0 && properties.domain == 0) {
                    if (core) return nullptr;
                    core = domain;
                    canControl = properties.canControl && setRange_ && clocks_;
                }
            }
        }
        return core;
    }

    bool ReadRange(void* core, IgclFrequencyRange& current) const {
        return core && range_(core, &current) == 0 && std::isfinite(current.min) && std::isfinite(current.max) &&
               current.min <= 10000 && current.max <= 10000;
    }

    void Read(Values& values) const {
        bool canControl{};
        const auto core = Core(canControl);
        IgclFrequencyRange current;
        if (!ReadRange(core, current)) return;
        values[L"gpuCanControl"] = canControl ? L"1" : L"0";
        values[L"gpuMin"] = Frequency(current.min);
        values[L"gpuMax"] = Frequency(current.max);
    }
    bool ResolveClock(void* core, std::wstring_view requested, double& value) const {
        uint32_t count{};
        if (!core || !clocks_ || clocks_(core, &count, nullptr) != 0 || !count || count > 2048) return false;
        std::vector<double> clocks(count);
        if (clocks_(core, &count, clocks.data()) != 0 || count > clocks.size()) return false;
        for (size_t i = 0; i < count; ++i) if (std::isfinite(clocks[i]) && clocks[i] >= 0 && Frequency(clocks[i]) == requested) {
            value = clocks[i];
            return true;
        }
        return false;
    }

    bool SetRange(void* core, const IgclFrequencyRange& target) const {
        return core && setRange_ && target.min >= 0 && target.max >= target.min && setRange_(core, &target) == 0;
    }

    static std::wstring Frequency(double value) {
        if (value < 0) return L"noFrequencyLimit";
        wchar_t text[32]{};
        swprintf_s(text, L"%.0f", value);
        return text;
    }

private:
    using Enumerate = uint32_t(__cdecl*)(void*, uint32_t*, void**);
    static std::vector<void*> List(Enumerate get, void* handle) {
        uint32_t count{};
        if (get(handle, &count, nullptr) != 0 || count == 0 || count > 64) return {};
        std::vector<void*> result(count);
        if (get(handle, &count, result.data()) != 0 || count > result.size()) return {};
        result.resize(count);
        return result;
    }

    HMODULE library_{};
    void* session_{};
    uint32_t(__cdecl* close_)(void*){};
    Enumerate adapters_{}, domains_{};
    uint32_t(__cdecl* properties_)(void*, IgclFrequencyProperties*){};
    uint32_t(__cdecl* range_)(void*, IgclFrequencyRange*){};
    uint32_t(__cdecl* setRange_)(void*, const IgclFrequencyRange*){};
    uint32_t(__cdecl* clocks_)(void*, uint32_t*, double*){};
};
}

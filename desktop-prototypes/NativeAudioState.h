#pragma once

#include <endpointvolume.h>
#include <propkey.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmdeviceapi.h>
#include <activation.h>
#include <winstring.h>
#include <utility>

#include "NativeDeviceState.h"

#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "runtimeobject.lib")

namespace devices {
class AudioLibrary {
public:
    explicit AudioLibrary(const wchar_t* file) {
        wchar_t path[MAX_PATH]{};
        const DWORD size = GetModuleFileNameW(nullptr, path, MAX_PATH);
        if (!size || size >= MAX_PATH) return;
        std::wstring directory(path, size);
        const auto end = directory.find_last_of(L"\\/");
        if (end == std::wstring::npos) return;
        directory.resize(end + 1);
        module_ = LoadLibraryExW((directory + L"audio\\" + file).c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    ~AudioLibrary() { if (module_) FreeLibrary(module_); }
    AudioLibrary(const AudioLibrary&) = delete;

    template<class Fn>
    Fn Export(const char* name) const {
        return module_ ? reinterpret_cast<Fn>(GetProcAddress(module_, name)) : nullptr;
    }

private:
    HMODULE module_{};
};

inline bool IsHeadsetEndpoint(IMMDevice* endpoint) {
    ComPtr<IPropertyStore> store;
    if (!endpoint || FAILED(endpoint->OpenPropertyStore(STGM_READ, &store))) return false;
    constexpr PROPERTYKEY formFactor{{0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 0};
    PROPVARIANT form{};
    const bool present = SUCCEEDED(store->GetValue(formFactor, &form)) &&
        form.vt == VT_UI4 && (form.ulVal == Headphones || form.ulVal == Headset);
    PropVariantClear(&form);
    return present;
}

inline bool IsBuiltInAnalogHeadset(IMMDevice* endpoint) {
    DWORD state{};
    ComPtr<IPropertyStore> store;
    if (!IsCharacterizedHonor() || !IsHeadsetEndpoint(endpoint) ||
        FAILED(endpoint->GetState(&state)) || state != DEVICE_STATE_ACTIVE ||
        FAILED(endpoint->OpenPropertyStore(STGM_READ, &store))) return false;
    constexpr PROPERTYKEY matchingDriver{{0xa8b865dd, 0x2e3d, 0x4094, {0xad, 0x97, 0xe5, 0x93, 0xa7, 0x0c, 0x75, 0xd6}}, 8};
    PROPVARIANT hardware{};
    const bool matches = SUCCEEDED(store->GetValue(matchingDriver, &hardware)) &&
        hardware.vt == VT_LPWSTR && hardware.pwszVal &&
        _wcsicmp(hardware.pwszVal, L"INTELAUDIO\\FUNC_01&VEN_10EC&DEV_0256&SUBSYS_1EE72082") == 0;
    PropVariantClear(&hardware);
    return matches;
}

inline std::wstring EndpointName(IMMDevice* endpoint) {
    ComPtr<IPropertyStore> store;
    if (!endpoint || FAILED(endpoint->OpenPropertyStore(STGM_READ, &store))) return {};
    PROPVARIANT property{};
    std::wstring name;
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &property)) &&
        property.vt == VT_LPWSTR && property.pwszVal) name = property.pwszVal;
    PropVariantClear(&property);
    return name;
}

// ABI subset from DTSApo4xWinRTComponent.winmd. Keep unused slots in order.
struct __declspec(uuid("050EFD17-16B7-3453-A00C-F0AF65530C2F")) DtsRpc : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE SkipInitialize() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipInitializeWithError() = 0;
    virtual HRESULT STDMETHODCALLTYPE InitializeEndpoint(HSTRING, bool*) = 0;
    virtual HRESULT STDMETHODCALLTYPE ConnectionInitialized(bool*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipTerminate() = 0;
    virtual HRESULT STDMETHODCALLTYPE Terminate(int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetControlValue(int32_t, int32_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipSetControlForModes() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipSetControlString() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipSetControlStringForForm() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipSetControlStringForMode() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetOperatingMode(int32_t) = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipAutoContent() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipContentSeparation() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMaximum(int32_t, int32_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMinimum(int32_t, int32_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipReset() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipStartListening() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetControlValue(int32_t, int32_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipGetControlString() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipIsIntControl() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipRemapping() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetOperatingMode(int32_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipHeadphoneTuning() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipLicense() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipDefaultRender() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetApoOnAnyEndpoint(uint8_t*, int64_t*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipDefaultHpx() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipEndpointForm() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipDefaultForm() = 0;
    virtual HRESULT STDMETHODCALLTYPE SkipServiceVersion() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetApoOnEndpoint(HSTRING, uint8_t*, int64_t*) = 0;
};

struct RuntimeString {
    HSTRING handle{};
    explicit RuntimeString(const wchar_t* text) {
        WindowsCreateString(text, static_cast<UINT32>(wcslen(text)), &handle);
    }
    ~RuntimeString() { WindowsDeleteString(handle); }
    RuntimeString(const RuntimeString&) = delete;
};

inline constexpr int dtsOffMode = 7, dtsAutomaticMode = 8;
inline constexpr std::wstring_view dtsOperatingModes[]{
    L"music", L"movie", L"vocal", L"", L"", L"game", L"", L"off", L"smart"
};

inline std::wstring_view DtsOperatingModeKey(int mode) {
    return mode >= 0 && mode < static_cast<int>(std::size(dtsOperatingModes)) ? dtsOperatingModes[mode] : L"";
}

inline int DtsOperatingModeId(std::wstring_view key) {
    if (key.empty()) return -1;
    const auto found = std::find(std::begin(dtsOperatingModes), std::end(dtsOperatingModes), key);
    return found == std::end(dtsOperatingModes) ? -1 : static_cast<int>(found - std::begin(dtsOperatingModes));
}

inline int ReadDtsOperatingMode(const Values& values) {
    const auto found = values.find(L"headphoneOperatingMode");
    return found != values.end() ? DtsOperatingModeId(found->second) : -1;
}

inline void ReadDts(Values& values, IMMDevice* output, std::wstring_view key = {}, std::wstring_view target = {}) {
    const AudioLibrary library(L"DTSApo4xWinRTComponent.dll");
    const auto activate = library.Export<HRESULT(WINAPI*)(HSTRING, IActivationFactory**)>("DllGetActivationFactory");
    if (!activate) return;
    RuntimeString service(L"DTSApo4xWinRTComponent.DtsRpcInterface");
    ComPtr<IActivationFactory> factory;
    ComPtr<IInspectable> instance;
    ComPtr<DtsRpc> rpc;
    if (!service.handle || FAILED(activate(service.handle, &factory)) || !factory ||
        FAILED(factory->ActivateInstance(&instance)) || !instance || FAILED(instance.As(&rpc))) return;
    LPWSTR id{};
    if (FAILED(output->GetId(&id)) || !id) return;
    RuntimeString endpoint(id);
    CoTaskMemFree(id);
    bool connected{}, initialized{};
    if (!endpoint.handle || FAILED(rpc->InitializeEndpoint(endpoint.handle, &connected)) || !connected) return;
    int64_t serviceStatus{-1};
    uint8_t attached{255};
    constexpr int32_t spatialEnableControl = 2;
    if (SUCCEEDED(rpc->ConnectionInitialized(&initialized)) && initialized &&
        SUCCEEDED(rpc->GetApoOnEndpoint(endpoint.handle, &attached, &serviceStatus))) {
        bool absent = attached == 0 && serviceStatus == 0;
        if (attached == 0 && serviceStatus == E_FAIL) {
            // On this service version an unbound default endpoint reports E_FAIL
            // with the unavailable-mode sentinel and no valid control range.
            uint8_t anyEndpoint{};
            int64_t anyStatus{-1};
            int32_t mode{-1}, min{-1}, max{-1};
            absent = SUCCEEDED(rpc->GetApoOnAnyEndpoint(&anyEndpoint, &anyStatus)) && anyEndpoint == 1 &&
                     SUCCEEDED(rpc->GetOperatingMode(&mode)) && mode == 10 &&
                     SUCCEEDED(rpc->GetMinimum(spatialEnableControl, &min)) &&
                     SUCCEEDED(rpc->GetMaximum(spatialEnableControl, &max)) && min == 0 && max == 0;
        }
        if (absent) {
            values[L"dts"] = values[L"dtsMode"] = L"notAttached";
        } else if (attached == 1 && serviceStatus == 0) {
            int32_t spatial{}, mode{}, min{-1}, max{-1};
            if (key == L"headphoneOperatingMode") {
                const int requested = DtsOperatingModeId(target);
                if (requested >= 0 && IsBuiltInAnalogHeadset(output) &&
                    SUCCEEDED(rpc->SetOperatingMode(requested))) values[L"dtsWriteAck"] = L"1";
            }
            if (SUCCEEDED(rpc->GetMinimum(spatialEnableControl, &min)) &&
                SUCCEEDED(rpc->GetMaximum(spatialEnableControl, &max)) && min == 0 && max == 1) {
                values[L"dtsCanControl"] = L"1";
                if (key == L"dts" && (target == L"on" || target == L"off") &&
                    SUCCEEDED(rpc->SetControlValue(spatialEnableControl, target == L"on" ? 1 : 0)))
                    values[L"dtsWriteAck"] = L"1";
                if (key == L"dtsMode" && (target == L"music" || target == L"movie") &&
                    SUCCEEDED(rpc->GetControlValue(spatialEnableControl, &spatial)) && (spatial == 0 || spatial == 1) &&
                    SUCCEEDED(rpc->SetOperatingMode(target == L"movie" ? 1 : 0))) {
                    int32_t live{};
                    if (SUCCEEDED(rpc->GetControlValue(spatialEnableControl, &live)) &&
                        (live == spatial || SUCCEEDED(rpc->SetControlValue(spatialEnableControl, spatial))))
                        values[L"dtsWriteAck"] = L"1";
                }
            }
            if (SUCCEEDED(rpc->GetControlValue(spatialEnableControl, &spatial)) && (spatial == 0 || spatial == 1))
                values[L"dts"] = spatial ? L"on" : L"off";
            if (SUCCEEDED(rpc->GetOperatingMode(&mode)) && mode >= 0 && mode < 10) {
                const auto preset = DtsOperatingModeKey(mode);
                if (!preset.empty()) values[L"headphoneOperatingMode"] = preset;
                values[L"dtsMode"] = mode == 0 ? L"music" : mode == 1 ? L"movie" : L"ID " + std::to_wstring(mode);
            }
        }
    }
    rpc->Terminate(&serviceStatus);
}

inline std::string EndpointId(IMMDevice* endpoint) {
    LPWSTR id{};
    if (!endpoint || FAILED(endpoint->GetId(&id))) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, id, -1, nullptr, 0, nullptr, nullptr);
    std::string utf8(size > 0 ? size : 0, '\0');
    if (size > 0) {
        WideCharToMultiByte(CP_UTF8, 0, id, -1, utf8.data(), size, nullptr, nullptr);
        utf8.pop_back();
    }
    CoTaskMemFree(id);
    return utf8;
}

inline std::wstring PlaybackIdentity(IMMDevice* endpoint) {
    const auto id = EndpointId(endpoint);
    return std::wstring(id.begin(), id.end());
}

class ApoPresets {
public:
    static int Mode(bool speaker, std::wstring_view key) {
        const auto& names = speaker ? speakerModes_ : headphonesModes_;
        if (speaker && key == L"Spatial") return speakerSpatial;
        for (int i = 1; i < static_cast<int>(std::size(names)); ++i)
            if (key == names[i]) return i;
        return 0;
    }

    int ReadHeadphoneMode() const {
        const auto get = spatial_.Export<int(__cdecl*)(int*)>("SwsGetHpMode");
        int mode{-1};
        return get && get(&mode) == 0 && mode >= 0 && mode <= 5 ? mode : -1;
    }

    bool SetHeadphoneMode(int mode) const {
        const auto set = spatial_.Export<SetMode>("SwsSetHpMode");
        return mode >= 0 && mode <= 5 && set && set(mode) == 0;
    }

    std::wstring Read(bool speaker) const {
        const int mode = Get(spatial_, speaker ? "SwsGetSpeakerMode" : "SwsGetHpMode", speaker);
        if (!mode) return {};
        if (speaker) {
            const int amplifier = Get(awinic_, "AwGetSpeakerMode", true);
            if (!amplifier) return {};
            if (mode != amplifier) return L"conflict";
        }
        if (speaker && mode == speakerSpatial) return L"Spatial";
        return speaker ? speakerModes_[mode] : headphonesModes_[mode];
    }

    bool CanSet(bool speaker) const {
        return spatial_.Export<SetMode>(speaker ? "SwsSetSpeakerMode" : "SwsSetHpMode") &&
               (!speaker || awinic_.Export<SetMode>("AwSetSpeakerMode"));
    }

    bool Set(bool speaker, std::wstring_view value) const {
        const auto mode = Mode(speaker, value);
        const auto spatial = spatial_.Export<SetMode>(speaker ? "SwsSetSpeakerMode" : "SwsSetHpMode");
        if (!mode || !spatial) return false;
        if (!speaker) return spatial(mode) == 0;
        const auto amplifier = awinic_.Export<SetMode>("AwSetSpeakerMode");
        if (!amplifier || amplifier(mode) != 0) return false;
        return spatial(mode) == 0;
    }

private:
    using SetMode = int(__cdecl*)(int);
    static constexpr int speakerSpatial = 11;
    inline static constexpr const wchar_t* speakerModes_[]{L"", L"music", L"game", L"movie", L"vocal", L"standard"};
    inline static constexpr const wchar_t* headphonesModes_[]{L"", L"dynamic", L"movie", L"music", L"game", L"Stereo"};
    static int Get(const AudioLibrary& api, const char* name, bool speaker) {
        const auto get = api.Export<int(__cdecl*)(int*)>(name);
        int mode{};
        if (!get || get(&mode) != 0) return 0;
        return (mode >= 1 && mode <= 5) || (speaker && mode == speakerSpatial) ? mode : 0;
    }
    const AudioLibrary spatial_{L"SpatialForManagerApi.dll"}, awinic_{L"AwinicAPOUser.dll"};
};

inline constexpr std::wstring_view headphoneForms[]{L"", L"default", L"overEar", L"earbuds", L"inEar"};

inline int HeadphoneFormId(std::wstring_view key) {
    const auto found = std::find(std::begin(headphoneForms) + 1, std::end(headphoneForms), key);
    return found == std::end(headphoneForms) ? -1 : static_cast<int>(found - std::begin(headphoneForms));
}

struct HeadphoneEffectsState {
    int histen{-1}, dts{-1};

    bool Valid() const { return histen >= 0 && histen <= 5 && !DtsOperatingModeKey(dts).empty(); }
    bool operator==(const HeadphoneEffectsState& other) const { return histen == other.histen && dts == other.dts; }

    std::wstring_view Path() const {
        if (!Valid()) return {};
        if (dts != dtsOffMode) return histen == 0 ? L"DTS" : L"conflict";
        if (histen == 0) return L"conflict";
        return histen == 5 ? L"Stereo" : L"Spatial";
    }

    std::wstring_view ValueFor(std::wstring_view key) const {
        if (key == L"headphonePath") return Path();
        if (key == L"headphoneApo" && Path() == L"Spatial") return headphoneForms[histen];
        if (key == L"headphoneDtsMode" && Path() == L"DTS") return DtsOperatingModeKey(dts);
        return {};
    }
};

inline ComPtr<IMMDevice> CurrentAnalogHeadset(std::wstring_view expected) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> output;
    if (expected.empty() ||
        FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&enumerator))) ||
        FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &output)) ||
        PlaybackIdentity(output.Get()) != expected || !IsBuiltInAnalogHeadset(output.Get())) return {};
    return output;
}

inline HeadphoneEffectsState ReadHeadphoneEffects(std::wstring_view endpoint, const ApoPresets& presets) {
    const auto output = CurrentAnalogHeadset(endpoint);
    if (!output) return {};
    Values dts;
    ReadDts(dts, output.Get());
    return {presets.ReadHeadphoneMode(), ReadDtsOperatingMode(dts)};
}

inline bool WriteHeadphoneEffects(std::wstring_view endpoint, const ApoPresets& presets, HeadphoneEffectsState target) {
    const auto live = ReadHeadphoneEffects(endpoint, presets);
    if (!target.Valid() || !live.Valid()) return false;
    const auto setHisten = [&] {
        return live.histen == target.histen || (CurrentAnalogHeadset(endpoint) && presets.SetHeadphoneMode(target.histen));
    };
    if (target.histen == 0 && !setHisten()) return false;
    if (live.dts != target.dts) {
        const auto output = CurrentAnalogHeadset(endpoint);
        if (!output) return false;
        Values result;
        ReadDts(result, output.Get(), L"headphoneOperatingMode", DtsOperatingModeKey(target.dts));
        if (!result.count(L"dtsWriteAck") || ReadDtsOperatingMode(result) != target.dts) return false;
    }
    return target.histen == 0 || setHisten();
}

inline std::wstring ReadAudioPreference(const wchar_t* name) {
    constexpr wchar_t key[] = L"Software\\HONOR\\PCManager\\SmartAudio";
    wchar_t value[64]{};
    DWORD bytes = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, value, &bytes) == ERROR_SUCCESS
        ? value : L"";
}

inline void ReadAudioPreferences(Values& values) {
    for (const auto& item : {std::pair{L"speakerPath", L"PlayOutEffect"},
                             std::pair{L"micPreference", L"MicScene"}}) {
        const auto saved = ReadAudioPreference(item.second);
        constexpr const wchar_t* recognized[]{L"Stereo", L"Spatial", L"DTS", L"SinglePlayer", L"Multiplayer", L"AmbientSound"};
        for (const auto* mode : recognized)
            if (_wcsicmp(saved.c_str(), mode) == 0) values[item.first] = mode;
        if (std::wstring_view(item.first) == L"micPreference") {
            if (saved == L"Individual") values[item.first] = L"SinglePlayer";
            if (saved == L"ByPass") values[item.first] = L"AmbientSound";
        }
    }
}

// The installed Realtek local server exposes one endpoint-scoped command method.
class RealtekEffects {
public:
    explicit RealtekEffects(EDataFlow flow) : capture_(flow == eCapture) {
        if (!IsCharacterizedHonor()) return;
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDevice> endpoint;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&devices))) ||
            FAILED(devices->GetDefaultAudioEndpoint(flow, eMultimedia, &endpoint))) return;
        LPWSTR id{};
        if (FAILED(endpoint->GetId(&id)) || !id) return;
        endpoint_ = id;
        CoTaskMemFree(id);
        constexpr GUID clsid{0x615ac66b, 0x72c3, 0x4deb, {0x8f, 0x22, 0x19, 0xb3, 0x72, 0x14, 0x27, 0x87}};
        constexpr GUID iid{0x5ff6484c, 0x1bc1, 0x49e6, {0xb6, 0x1f, 0xa2, 0x07, 0xd6, 0x56, 0xcb, 0xdc}};
        if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, iid,
                                    reinterpret_cast<void**>(service_.GetAddressOf())))) return;
        int supported{};
        if (Invoke(capture_ ? micSupport : renderSupport, 0, supported)) supported_ = supported == 1;
    }

    std::wstring Identity() const { return supported_ ? endpoint_ : std::wstring{}; }

    std::wstring Read() const {
        int mode{-1};
        if (!supported_ || !Invoke(capture_ ? micGet : renderGet, 0, mode)) return {};
        if (capture_) {
            if (mode == 2) return L"SinglePlayer";
            if (mode == 3) return L"Multiplayer";
            if (mode == 19) return L"AmbientSound";
        } else {
            if (mode == 0) return L"off";
            if (mode == 1) return L"on";
        }
        return {};
    }

    bool Write(std::wstring_view value) const {
        if (!supported_) return false;
        int result{};
        if (!capture_)
            return (value == L"on" || value == L"off") && Invoke(renderSet, value == L"on", result);
        const int mode = value == L"SinglePlayer" ? 2 : value == L"Multiplayer" ? 3 : value == L"AmbientSound" ? 19 : 0;
        if (!mode || !Invoke(micSet, mode, result) || Read() != value) return false;
        return Invoke(mode == 3 ? arrayAiNoise : directionalAiNoise, 1, result);
    }

private:
    using Command = HRESULT(STDMETHODCALLTYPE*)(IUnknown*, const wchar_t*, DWORD, DWORD, DWORD, int*);
    bool Invoke(DWORD command, DWORD value, int& result) const {
        if (!service_ || endpoint_.empty()) return false;
        // The Realtek proxy uses this method at slot 9 of the queried interface.
        const auto execute = reinterpret_cast<Command>((*reinterpret_cast<void***>(service_.Get()))[9]);
        return execute(service_.Get(), endpoint_.c_str(), command, 0, value, &result) == S_OK;
    }
    static constexpr DWORD micSupport = 0x10000220, micGet = 0x10000222, micSet = 0x10000223;
    static constexpr DWORD renderSupport = 0x10000225, renderGet = 0x10000226, renderSet = 0x10000227;
    static constexpr DWORD arrayAiNoise = 0x10000229, directionalAiNoise = 0x1000022b;
    ComPtr<IUnknown> service_;
    std::wstring endpoint_;
    bool capture_{}, supported_{};
};

inline void ReadAudio(Values& values) {
    ReadAudioPreferences(values);
    bool headset{}, analogHeadset{};
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&enumerator)))) {
        const AudioLibrary senary(L"SenaryInterface.dll");
        const auto initialize = senary.Export<int(__cdecl*)()>("Initialize");
        const bool senaryReady = initialize && initialize() == 0;
        ComPtr<IMMDevice> output, input;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &output))) {
            headset = IsHeadsetEndpoint(output.Get());
            analogHeadset = headset && IsBuiltInAnalogHeadset(output.Get());
            if (analogHeadset) values[L"analogHeadset"] = L"1";
            values[L"audioOutput"] = EndpointName(output.Get());
            values[L"audioOutputId"] = PlaybackIdentity(output.Get());
            ComPtr<IAudioEndpointVolume> level;
            BOOL mute{};
            if (SUCCEEDED(output->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void**>(level.GetAddressOf()))) &&
                SUCCEEDED(level->GetMute(&mute))) values[L"mute"] = mute ? L"on" : L"off";
            ReadDts(values, output.Get());
            if (senaryReady) {
                // The original Senary branch queries the playback endpoint for
                // the incoming-call effect, separately from microphone scenes.
                const auto endpoint = EndpointId(output.Get());
                const auto ability = senary.Export<int(__cdecl*)(const char*)>("GetRenderAbilityByEndpoint");
                const auto state = senary.Export<int(__cdecl*)(const char*)>("GetRenderStatus");
                if (!endpoint.empty() && ability && state) {
                    const int capability = ability(endpoint.c_str());
                    const int current = state(endpoint.c_str());
                    if (capability > 0 && (current == 0 || current == 1))
                        values[L"callNoise"] = current ? L"on" : L"off";
                    else if (capability == 0 && current == 2)
                        values[L"callNoise"] = L"senaryNotAvailable";
                }
            }
        }
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eMultimedia, &input))) {
            values[L"audioInput"] = EndpointName(input.Get());
            const auto endpoint = EndpointId(input.Get());
            if (senaryReady && !endpoint.empty()) {
                const auto ability = senary.Export<int(__cdecl*)(const char*)>("GetCaptureAbilityByEndpoint");
                const auto mode = senary.Export<int(__cdecl*)(const char*)>("GetCaptureCurrentMode");
                if (ability && mode) {
                    const int capability = ability(endpoint.c_str());
                    if (capability == 0) values[L"micScene"] = L"unsupported";
                    if (capability > 0) {
                        const int current = mode(endpoint.c_str());
                        constexpr const wchar_t* scenes[]{L"SinglePlayer", L"Multiplayer", L"AmbientSound"};
                        if (current >= 0 && current < static_cast<int>(std::size(scenes)))
                            values[L"micScene"] = scenes[current];
                    }
                }
            }
        }
    }

    for (const auto flow : {eCapture, eRender}) {
        const RealtekEffects native(flow);
        const auto mode = native.Read();
        if (mode.empty()) continue;
        const auto* key = flow == eCapture ? L"micScene" : L"callNoise";
        values[key] = mode;
        values[std::wstring(key) + L"Id"] = native.Identity();
    }

    const ApoPresets presets;
    const auto speakerMode = presets.Read(true);
    if (!speakerMode.empty()) values[L"speakerApo"] = speakerMode;
    if (presets.CanSet(true)) values[L"speakerApoCanSet"] = L"1";
    if (!headset) {
        values[L"headphonePath"] = values[L"headphoneApo"] = values[L"headphoneDtsMode"] = L"headsetNotAttached";
    } else if (analogHeadset) {
        const HeadphoneEffectsState current{presets.ReadHeadphoneMode(),
            ReadDtsOperatingMode(values)};
        if (current.Valid()) {
            values[L"headphoneHistenRaw"] = std::to_wstring(current.histen);
            if (presets.CanSet(false)) values[L"headphoneCanSet"] = L"1";
            for (const auto* key : {L"headphonePath", L"headphoneApo", L"headphoneDtsMode"})
                values[key] = current.ValueFor(key);
        }
    }
}
}

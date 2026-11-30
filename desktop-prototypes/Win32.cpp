#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbt.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "AppResource.h"
#include "NativeToast.h"
#include "NativeAppTheme.h"
#include "NativeDeviceState.h"
#include "NativeAudioState.h"
#include "NativeGraphicsState.h"
#include "NativePeripheralState.h"
#include "NativeSettingsWrite.h"
#include "NativeCameraCapture.h"
#include "NativeReadingSchedule.h"
#include "NativeDynamicDimming.h"
#include "NativeRegistryWatch.h"
#include "UiModel.generated.h"

#ifdef HONOR_INSTALLED_EDITION
#include <exdisp.h>
#include <shlobj.h>
#include <shlguid.h>
#include "../installer/BackgroundTask.h"
#include "NativeHotkeyAudio.h"
#endif

#pragma comment(lib, "dwmapi.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {
using namespace native;
using namespace std::literals;

constexpr UINT BenchMessage = WM_APP + 0x310;
constexpr UINT PreviewMessage = WM_APP + 0x311;
constexpr UINT LayoutCheckMessage = WM_APP + 0x312;
constexpr UINT DeviceReadMessage = WM_APP + 0x313;
constexpr UINT BrightnessEventMessage = WM_APP + 0x314;
constexpr UINT EdgeReportMessage = WM_APP + 0x315;
constexpr UINT CameraCaptureMessage = WM_APP + 0x316;
constexpr UINT PreferenceChangedMessage = WM_APP + 0x317;
constexpr UINT_PTR AutoApplyTimer = 1;
constexpr UINT_PTR FanBoostTimer = 2;
constexpr UINT_PTR DisplayWakeTimer = 3;
constexpr int Header = 112;
constexpr int Footer = 66;
constexpr int RailWidth = 174;
constexpr int DialogFooter = 62;
constexpr std::array<const wchar_t*, 3> modeNames{L"分组设置", L"快捷面板", L"方案工作台"};
constexpr std::array<Icon, 6> navIcons{Icon::battery, Icon::performance, Icon::display,
                                      Icon::keyboard, Icon::audio, Icon::camera};

using appTheme::Matte;
appTheme::Palette palette = appTheme::light;
appTheme::Preference themePreference = appTheme::Preference::system;
constexpr const wchar_t* themeChoices[]{L"跟随系统", L"浅色", L"深色"};
bool darkApp{}, highContrast{};
const auto& background = palette.background;
const auto& surface = palette.surface;
const auto& ink = palette.ink;
const auto& muted = palette.muted;
const auto& line = palette.line;
const auto& divider = palette.divider;
const auto& rail = palette.rail;
const auto& input = palette.input;
const auto& accent = palette.accent;
const auto& accentDark = palette.accentDark;
const auto& tint = palette.tint;
const auto& selected = palette.selected;
const auto& focus = palette.focus;
const auto& good = palette.good;
const auto& bad = palette.bad;

constexpr model::Field gamutField{L"gamut", L"屏幕色域", L"", L"", L"sRGB|sRGB|Photo P3-D65|Photo P3-D65|Cinema P3-D65|Cinema P3-D65|Cinema P3-DCI|Cinema P3-DCI|Adobe RGB|Adobe RGB|BT.709|BT.709|SDTV NTSC|SDTV NTSC|SDTV NTSC 9300K|SDTV NTSC 9300K|SDTV PAL|SDTV PAL|Photography and Printing|Photography and Printing|Game Pro|Game Pro|Magic P3|Magic P3", L"", L"",
                                  L"https://intel.github.io/drivers.gpu.control-library/Control/api.html", -1, -1};
constexpr model::Field iccField{L"icc", L"Windows 色彩配置文件", L"", L"", L"", L"", L"",
                                L"https://learn.microsoft.com/windows/win32/api/wingdi/nf-wingdi-geticmprofilew", -1, -1};
constexpr const wchar_t* speakerModes = L"Spatial|空间音频|standard|标准|vocal|人声|music|音乐|movie|电影|game|游戏";
constexpr const wchar_t* headphoneForms = L"default|通用|overEar|头戴式|inEar|入耳式|earbuds|耳塞式";
constexpr const wchar_t* headphoneDtsModes = L"smart|智能模式|vocal|人声|music|音乐|movie|电影|game|游戏";
constexpr const wchar_t* pickupModes = L"SinglePlayer|单人场景|Multiplayer|多人场景|AmbientSound|环境音";
constexpr const wchar_t* audioSources = L"Stereo|立体声|Spatial|空间音频|DTS|DTS";
constexpr model::Field audioFields[]{
    {L"audioOutput", L"默认播放设备", L"", L"", L"", L"", L"", L"", -1, -1},
    {L"audioInput", L"默认录音设备", L"", L"", L"", L"", L"", L"", -1, -1},
    {L"speakerPath", L"外放音效选择", L"", L"", audioSources, L"", L"", L"", -1, -1},
    {L"headphonePath", L"耳机音效选择", L"", L"", audioSources, L"", L"", L"", -1, -1},
    {L"speakerApo", L"扬声器音效", L"", L"", speakerModes, L"", L"", L"README-standalone.md", -1, -1},
    {L"headphoneApo", L"耳机形态", L"", L"", headphoneForms, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"headphoneDtsMode", L"DTS 音效风格", L"", L"", headphoneDtsModes, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"micPreference", L"原厂麦克风场景选择", L"", L"", pickupModes, L"", L"", L"", -1, -1},
    {L"micScene", L"麦克风拾音", L"", L"", pickupModes, L"", L"", L"honor-smart-audio-mic-evidence-20260921.txt", -1, -1},
    {L"callNoise", L"对端降噪", L"", L"", L"off|关闭|on|开启", L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
};
constexpr const wchar_t* onOff = L"off|关闭|on|开启";
constexpr model::Field additionalFields[]{
    {L"panelEye", L"面板护眼", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"panelEyeStrength", L"面板护眼强度", L"", L"", L"", L"", L"",
     L"hardware-interface-inventory-addendum-3.md", 0, devices::panelLut::eyeLast},
    {L"panelTemperature", L"面板色温", L"", L"", L"normal|原色|warm|暖色|cool|冷色",
     L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"panelTintRed", L"红色增益", L"", L"", L"", L"", L"", L"", 700, 1000},
    {L"panelTintGreen", L"绿色增益", L"", L"", L"", L"", L"", L"", 700, 1000},
    {L"panelTintBlue", L"蓝色增益", L"", L"", L"", L"", L"", L"", 700, 1000},
    {L"panelReading", L"面板电子书", L"", L"", L"off|关闭|00-06|00:00–06:00|06-12|06:00–12:00|12-18|12:00–18:00|18-24|18:00–24:00",
     L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"panelReadingAuto", L"电子书按时段切换", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"hdrApl", L"HDR 峰值亮度策略", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"panelDimming", L"动态调光", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"grayReading", L"桌面灰阶阅读", L"", L"", onOff, L"", L"",
     L"https://learn.microsoft.com/windows/win32/api/magnification/nf-magnification-magsetfullscreencoloreffect", -1, -1},
    {L"factoryScene", L"荣耀基础场景", L"", L"", L"", L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"smartFan", L"Smart Fan", L"", L"",
     L"A0|默认 (A0)|A1|基准测试 (A1)|A2|高性能 (A2)|A3|会议 (A3)|A4|办公和音频 (A4)|A5|电池策略 (A5)|"
     L"A6|视频 (A6)|A7|设备协同 (A7)|A8|聊天 (A8)|A9|浏览器 (A9)|AA|图片和压缩 (AA)|AB|专业应用 (AB)|AC|电池基准测试 (AC)",
     L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"fanBoost", L"短时加强散热", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"firmwarePl1", L"固件 PL1", L"", L"W", L"", L"", L"", L"README-standalone.md", 9, 28},
    {L"firmwarePl2", L"固件 PL2", L"", L"W", L"", L"", L"", L"README-standalone.md", 12, 40},
    {L"fnPriority", L"Fn 键优先模式", L"", L"", L"hotkey|快捷键优先|function|标准功能键优先",
     L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"keyboardTimeout", L"键盘背光熄灭延时", L"", L"", L"5|5 s|10|10 s|15|15 s|30|30 s|60|60 s|300|300 s|0|从不", L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"screenTouchGate", L"荣耀触屏门控", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"touchpad", L"触控板", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"touchpadHaptics", L"按压震动强度", L"", L"", L"0|低|1|中|2|高", L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"touchpadBrightnessEdge", L"左边缘调亮度", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"touchpadVolumeEdge", L"右边缘调音量", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"touchpadControlCenterEdge", L"边缘打开控制中心", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"touchpadWindowEdge", L"角落关闭或最小化窗口", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum-3.md", -1, -1},
    {L"turboState", L"HONOR Turbo", L"", L"", onOff, L"", L"", L"README-standalone.md", -1, -1},
    {L"cameraDesktop", L"桌面应用摄像头权限", L"", L"", onOff, L"", L"", L"", -1, -1},
    {L"honorCamera", L"荣耀摄像头隐私配置", L"", L"", onOff, L"", L"", L"hardware-interface-inventory-addendum.md", -1, -1},
    {L"savedEye", L"荣耀护眼选择", L"", L"", onOff, L"", L"", L"", -1, -1},
    {L"savedEbook", L"荣耀电子书选择", L"", L"", onOff, L"", L"", L"", -1, -1},
    {L"savedGamut", L"荣耀色域选择", L"", L"", L"", L"", L"", L"", -1, -1},
    {L"savedTemperature", L"荣耀色温选择", L"", L"", L"normal|原色|warm|暖色", L"", L"", L"", -1, -1},
};

bool IsAudioSnapshotField(const model::Field& field) {
    const std::wstring_view key(field.key);
    return key == L"mute" || key == L"dts" || key == L"dtsMode" ||
           std::any_of(std::begin(audioFields), std::end(audioFields), [&](const auto& audio) { return &field == &audio; });
}
bool IsDisplaySnapshotField(std::wstring_view key) {
    return key == L"refresh" || key == L"hdr" || key == L"hdrApl" || key == L"appearance" || key == L"icc" || key == L"gamut" ||
           devices::panelLut::IsCurveSetting(key) || key == L"panelReading" || key == L"panelReadingAuto" || key == L"panelDimming" ||
           key == L"grayReading" || key.substr(0, 5) == L"saved";
}

bool demo{};
bool elevated{};
devices::Values writeSnapshot;
int observedEdges = -2;

const wchar_t* EdgeReportStatus() {
    switch (observedEdges) {
    case -1: return tr(L"手势输入接口暂不可用");
    case 0: return tr(L"本次未观测到边缘手势");
    case 1: return tr(L"已观测到左边缘手势");
    case 2: return tr(L"已观测到右边缘手势");
    case 3: return tr(L"已观测到左右边缘手势");
    default: return tr(L"尚无可信设备查询接口");
    }
}

struct Setting {
    const model::Field* def;
    std::wstring current, draft;
    std::vector<std::wstring> choices;
    std::wstring draftScope, draftBase;

    std::wstring Scope() const {
        return devices::EditScope(def->key, writeSnapshot);
    }

    std::wstring Display(const std::wstring& value) const {
        if (value.empty()) return L"—";
        if (value == L"conflict") return tr(def->key == L"headphonePath"sv ?
            L"耳机音效状态冲突" : L"两路 APO 不一致");
        if (def->key == L"hdr"sv && value == L"unsupported") return tr(L"#hdrUnavailable");
        if (value == L"unsupported") return tr(L"该端点不支持");
        if (value == L"requiresElevation") return tr(L"需要管理员权限");
        if (value == L"notPresent") return tr(L"设备未枚举");
        if (value == L"notAttached") return tr(L"当前设备未挂载 DTS");
        if (value == L"headsetNotAttached") return tr(L"当前输出不是耳机");
        if (value == L"noFrequencyLimit") return tr(L"无外部频率限制");
        if (value == L"noGammaBaseline") return tr(L"无基线可比对");
        if (value == L"hidNoReadback") return tr(L"状态未知");
        if (value == L"senaryNotAvailable") return tr(L"Senary 路径无有效读数");
        if (value == L"unknown") return tr(L"状态未知");
        if (value == L"dynamicRefresh") return tr(L"动态刷新率");
        if (value == L"readingGamut") return tr(L"由电子书控制");
        if (value == L"cool") return tr(L"冷色");
        if (value == L"custom") return tr(L"自定义色调");
        if (def->min >= 0) return value + def->unit;
        if (std::wstring_view(def->key) == L"charge" && value == L"full") return L"0–100%";
        for (size_t i = 0; i < choices.size(); i += 2) if (choices[i] == value) return tr(choices[i+1].c_str());
        return value;
    }

    bool Editable() const {
        if (demo) return def->key != L"plan"sv;
        if (def->key == L"panelReading"sv && devices::Value(writeSnapshot, L"panelReadingAuto") == L"on") return false;
        return devices::CanEdit(def->key, current, writeSnapshot, elevated);
    }

    const wchar_t* DisabledReason() const {
        if (demo || Editable()) return nullptr;
        const std::wstring_view key(def->key);
        const auto backend = devices::Writer(key);
        if (current == L"requiresElevation") return tr(L"固件拒绝当前权限的查询");
        if (current == L"notPresent") return tr(L"设备未枚举");
        if (current == L"unsupported" && backend == devices::Backend::realtekEffects) return tr(L"该端点不支持");
        if (current == L"notAttached") return tr(L"当前设备未挂载 DTS");
        if (!elevated && devices::NeedsAdministrator(key, writeSnapshot) &&
            devices::CanEdit(key, current, writeSnapshot, true)) return tr(L"已回读 · 修改需要管理员权限");

        const auto read = [](const wchar_t* name) { return devices::Value(writeSnapshot, name); };
        if (key == L"hdr") {
            const auto restriction = read(L"hdrRestriction");
            if (restriction == L"battery") return tr(L"#hdrBattery");
            if (restriction == L"policy") return tr(L"#hdrPolicy");
            if (restriction == L"display") return tr(L"#hdrDisplayUnsupported");
            if (restriction == L"noDisplay") return tr(L"#hdrNoDisplay");
            return tr(L"#hdrQuery");
        }
        if (backend == devices::Backend::screen) {
            if (read(L"displayId").empty()) return tr(L"#hdrNoDisplay");
            const bool scheduled = read(L"panelReadingAuto") == L"on";
            const bool panelEffect = key == L"gamut" || key == L"panelReading" || key == L"panelReadingAuto" ||
                key == L"panelDimming" || devices::panelLut::IsCurveSetting(key);
            if (panelEffect || key == L"appearance") {
                if (read(L"displaySdr") == L"0") return tr(L"#displaySdrRequired");
                if (read(L"displaySdr").empty()) return tr(L"#displayModeUnavailable");
            }
            if (key == L"gamut") {
                if (scheduled) return tr(L"#stopReadingSchedule");
                if (current == L"readingGamut") return tr(L"#closePanelReading");
                return tr(current.empty() ? L"面板模式暂无法回读" : L"#noVerifiedDisplayWrite");
            }
            if (key == L"refresh") {
                if (current == L"dynamicRefresh") return tr(L"#fixedRefreshRequired");
                if (!current.empty() && choices.size() <= 2) return tr(L"#noAlternateRefresh");
            }
            if (key == L"icc") {
                if (!current.empty() && read(L"iccVerified") != L"1") return tr(L"#iccReadOnly");
                if (choices.size() <= 2) return tr(L"内屏没有可切换的色彩配置文件");
            }
            if (key == L"hdrApl" || (panelEffect && read(L"panelPresetsSupported") != L"1"))
                return tr(L"#noVerifiedDisplayWrite");
            if (key == L"panelReading" && scheduled) return tr(L"#stopReadingSchedule");
            if (key == L"panelReading" || key == L"panelReadingAuto") return tr(L"需要已验证的 sRGB 标定");
            if (key == L"panelEyeStrength" && read(L"panelEye") == L"off") return tr(L"开启面板护眼后可调整");
            if (devices::panelLut::IsCurveSetting(key) || (key == L"appearance" && current == L"unknown"))
                return tr(current.empty() || current == L"unknown" ? L"当前面板曲线未识别" : L"#noVerifiedDisplayWrite");
        }
        if (backend == devices::Backend::touchpadPreference) return tr(L"手势输入接口暂不可用");
        if (key == L"screenTouchGate" && devices::OnOff(current) && Scope().empty()) return tr(L"#touchDeviceRequired");
        if (devices::IsHeadphoneControl(key)) {
            if (current == L"headsetNotAttached" || (!read(L"audioOutputId").empty() && read(L"analogHeadset") != L"1"))
                return tr(L"#analogHeadsetRequired");
            if (read(L"headphoneCanSet") == L"1") {
                if (key == L"headphoneApo" && current.empty()) return tr(L"选择空间音频后可调整");
                if (key == L"headphoneDtsMode" && (current.empty() || current == L"off")) return tr(L"选择 DTS 后可调整");
            }
        }
        if (key == L"speakerApo" && !current.empty() && read(L"speakerApoCanSet") != L"1")
            return tr(L"APO 驱动预设 · 只读");
        if (backend == devices::Backend::realtekEffects && !current.empty() && Scope().empty())
            return tr(L"#audioReadOnly");
        if (backend == devices::Backend::graphics) {
            if (read(L"gpuCanControl") == L"0") return tr(L"#gpuDriverReadOnly");
            return tr(L"#gpuRangeUnavailable");
        }
        if (backend == devices::Backend::package) {
            const auto reason = read(L"packageLimitRestriction");
            if (reason == L"range") return tr(L"#packageLimitRange");
            if (reason == L"source") return tr(L"#powerSourceUnavailable");
            if (reason == L"model") return tr(L"#packageWriteUnavailable");
        }
        if (key == L"turboState" && !current.empty()) {
            const auto plans = read(L"planChoices");
            if (!devices::Listed(plans, devices::PlanId(devices::highPerformancePlan)))
                return tr(L"缺少高性能电源计划，当前无法开启。");
            if (!devices::Listed(plans, devices::PlanId(devices::balancedPowerPlan)))
                return tr(L"#turboBalancedRequired");
            if (!devices::OnOff(current)) return tr(L"#turboUnknownProfile");
        }
        if (backend == devices::Backend::power && current.empty() && !Scope().empty())
            return tr(L"#powerValueUnavailable");
        if (key == L"plan" && choices.size() <= 2) return tr(L"Windows 没有其他可用电源计划");
        if (key == L"grayReading" && current == L"on") return tr(L"#grayOtherApp");
        return nullptr;
    }

    std::wstring Source() const {
        if (demo) return tr(L"示例值 ") + Display(current);
        if (const auto* reason = DisabledReason()) return reason;
        const std::wstring_view key(def->key);
        if (key == L"panelReadingAuto" || key == L"panelDimming" || key == L"hdrApl") return tr(L"此登录会话的自动切换状态");
        if (key == L"gamut") {
            if (current == L"readingGamut") return tr(L"显卡色彩管线回读");
            return tr(current.empty() ? L"面板模式暂无法回读" : L"实测 LUT 与出厂标定一致");
        }
        if (devices::panelLut::IsCurveSetting(key) || key == L"panelReading")
            return tr(L"显卡色彩管线回读");
        if (key == L"speakerPath" || key == L"micPreference" || key.substr(0, 5) == L"saved")
            return current.empty() ? tr(L"未读到荣耀保存的选择") : tr(L"荣耀保存的选择 · 生效状态未知");
        if (key == L"edges") return EdgeReportStatus();
        if (devices::FindTouchpadPreference(key))
            return tr(current.empty() ? L"未保存" : L"本工具保存的选择 · 设备状态未知");
        if (current.empty()) return tr(L"未接入或暂不可读");
        if (current != draft) return tr(L"当前回读 ") + Display(current);
        if (key == L"honorCamera") return tr(L"荣耀驱动保存的配置");
        if (key == L"camera" || key == L"cameraDesktop") return tr(L"Windows 当前用户权限配置");
        if (Editable()) return tr(L"已回读 · 可修改");
        const auto backend = devices::Writer(key);
        return backend == devices::Backend::none ? tr(L"已回读 · 只读") : tr(L"当前值不支持安全修改");
    }

    std::wstring Qualified() const {
        const std::wstring_view key(def->key);
        if (key.substr(0, 2) == L"ac") return std::wstring(tr(L"插电 · ")) + tr(def->label);
        if (key.substr(0, 2) == L"dc" && key != L"dcBrightness" && key != L"dcAdaptive")
            return std::wstring(tr(L"电池 · ")) + tr(def->label);
        return tr(def->label);
    }
};

enum class Style { plain, primary, mode, nav, chip, help, option, fold, profile, link, value };
struct Control {
    HWND handle{};
    RECT box{};
    Style style{};
    Matte matte = Matte::surface;
    bool hover = false;
    int iconIndex = -1;
    std::wstring label, secondary;
    std::function<void()> invoke;
    std::function<bool()> checked;
    Setting* editor{};
    Setting* option{};
    Setting* slider{};
    int sliderPart{};
    bool sliderHasValue{};
};

enum class Art { card, heading, subheading, hint, paragraph, row, rule, tableHead, difference, chargeValue };
struct Drawing {
    Art art;
    RECT box;
    std::wstring text;
    Setting* setting{};
    int gutter{};
    int labelWidth{}, titleHeight{}, noteHeight{};
};

struct Panel {
    HWND handle{}, scrollbar{};
    int width{}, height{}, scroll{}, wheelRemainder{}, total{}, fieldCount{};
    int frameLeft{}, frameWidth{}, builtWidth{}, builtDpi{};
    bool builtForBattery{};
    std::wstring view;
    std::vector<Drawing> art;
    std::vector<std::unique_ptr<Control>> controls;
};

Theme theme;
Toast toast;
HWND window{}, dialog{}, opener{};
HANDLE readyEvent{}, doneEvent{};
HFONT editFont{};
HBRUSH editBrush{};
std::array<Panel, 6> groupedPages;
Panel secondaryPage, modalPage;
HWND shownPage{};
std::vector<std::unique_ptr<Control>> chrome, dialogControls;
std::vector<Setting> settings;
std::map<Setting*, std::wstring> undoValues;
devices::Changes undoChanges;
devices::Values undoSnapshot;
std::map<std::wstring, int> scrollPositions;
std::map<std::wstring, bool> folds;
Control *readButton{}, *toastButton{}, *themeButton{}, *languageButton{}, *applyButton{},
        *discardButton{}, *undoButton{}, *failToggle{};
bool useLanguageOverride{true}, refreshLanguageAfterDialog{};
std::array<Control*, 3> modes{};
std::array<Control*, 6> navigation{};
std::wstring statusText = L"示例当前值已读回";
std::wstring dialogTitle, selectedProfile;
RECT modeBadge{};
int railPixels{}, statusRight{};
enum class Tone { neutral, success, error };
Tone statusTone = Tone::neutral;
int mode = 0;
int category = 0;
bool battery = false, manual = false, building = false, reviewDialog = false;
const wchar_t* supplyHelp = L"supply";

struct DeviceRead {
    devices::Values values;
    int brightness{-1};
    devices::WriteResult result{devices::WriteResult::conflict};
    devices::Changes changes;
    devices::Values expected;
    bool audio{}, system{}, power{}, display{}, camera{}, replayTouchpad{}, replayFailed{};
    unsigned revision{};
};
DeviceRead deviceRead;
std::thread reader;
std::thread edgeObserver;
HANDLE edgeObserverStop{};
std::thread cameraTester;
HANDLE cameraTesterStop{};
enum class ReadReason { automatic, manual, audio, power, display, camera, apply, undo };
ReadReason readReason{};
bool Writing() {
    return reader.joinable() && (readReason == ReadReason::apply || readReason == ReadReason::undo);
}
bool readAgain{};
bool manualReadAgain{};
bool autoApplyAfterRead{};
bool replayTouchpad{};
bool closeAfterRead{};
ULONGLONG autoApplyDue{};
bool powerReadAgain{};
bool displayReadAgain{};
bool audioReadAgain{};
bool cameraReadAgain{};
std::array<devices::RegistryWatch, 7> preferenceWatches;
unsigned brightnessRevision{};
std::array<HPOWERNOTIFY, 4> powerNotifications{};
devices::BrightnessNotifications brightnessWatcher;
bool brightnessWatchActive{};

int Px(int value) { return theme.Px(value); }
RECT Box(int x, int y, int w, int h) { return {x, y, x + w, y + h}; }

std::vector<std::wstring> Split(std::wstring_view text) {
    std::vector<std::wstring> values;
    while (!text.empty()) {
        const size_t end = text.find(L'|');
        values.emplace_back(text.substr(0, end));
        if (end == std::wstring_view::npos) break;
        text.remove_prefix(end + 1);
    }
    return values;
}

Setting& Field(std::wstring_view key) {
    return *std::find_if(settings.begin(), settings.end(), [&](const Setting& field) { return key == field.def->key; });
}

size_t Changes() {
    return std::count_if(settings.begin(), settings.end(), [](const Setting& field) { return field.current != field.draft; });
}

RECT Client(HWND handle) {
    RECT rect{};
    GetClientRect(handle, &rect);
    return rect;
}

Panel& CurrentPage() { return mode == 0 ? groupedPages[category] : secondaryPage; }

void RenderPage(bool force = false);
void Refresh(bool repaintPage = true);
void OpenHelp(std::wstring title, std::wstring message, std::wstring source = L"");
void HelpFor(std::wstring_view extra);
void OpenReview();
void LayoutChrome();
void LayoutDialog();
void Scroll(Panel& panel, int position);
void CloseDialog();
void SelectView(int next);
void SelectCategory(int next);
HWND NewPanel(HWND parent, Panel& panel);
void ReadDevices(ReadReason reason = ReadReason::automatic, devices::Changes changes = {}, devices::Values expected = {});
bool CheckDraft();
void RefreshTheme();
void RefreshLanguage();
void CreateChrome();
void UpdatePanelValues(Panel& panel, const Setting* only = nullptr);
void Complete(bool tryOnly);
void InvalidateValue(Panel& panel, const Setting& field);

void QueueAutoApply(UINT delay = 0) {
    if (demo || !window || Writing() || !Changes()) return;
    const auto wait = std::max(delay, static_cast<UINT>(USER_TIMER_MINIMUM));
    if (SetTimer(window, AutoApplyTimer, wait, nullptr)) autoApplyDue = GetTickCount64() + wait;
}

bool CancelAutoApply() {
    if (!autoApplyDue) return false;
    KillTimer(window, AutoApplyTimer);
    autoApplyDue = 0;
    return true;
}

void CheckEdgeReports() {
    if (demo || edgeObserver.joinable()) return;
    edgeObserverStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!edgeObserverStop) return;
    edgeObserver = std::thread([target = window, stop = edgeObserverStop] {
        PostMessageW(target, EdgeReportMessage, 0, devices::ObserveEdgeReports(stop, 20000));
    });
    statusText = tr(L"请在 20 秒内分别滑动触控板左右边缘");
    statusTone = Tone::neutral;
    Refresh(false);
}

void CheckCameraFrames() {
    if (demo || cameraTester.joinable() || Writing()) return;
    cameraTesterStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!cameraTesterStop) return;
    cameraTester = std::thread([target = window, stop = cameraTesterStop] {
        devices::WriteLock camera(L"Local\\HonorCameraSettings");
        const auto result = camera.Locked() ? devices::CheckCameraFrames(stop) : devices::CameraCaptureResult::busy;
        PostMessageW(target, CameraCaptureMessage, static_cast<WPARAM>(result), 0);
    });
    statusText = tr(L"正在读取摄像头画面");
    statusTone = Tone::neutral;
    Refresh(false);
}

COLORREF MatteColor(Matte matte) {
    switch (matte) {
    case Matte::rail: return rail;
    case Matte::background: return background;
    case Matte::input: return input;
    default: return surface;
    }
}

LRESULT ButtonBackground(WPARAM wParam, LPARAM lParam) {
    const auto* control = reinterpret_cast<const Control*>(
        GetWindowLongPtrW(reinterpret_cast<HWND>(lParam), GWLP_USERDATA));
    const auto dc = reinterpret_cast<HDC>(wParam);
    const COLORREF color = MatteColor(control ? control->matte : Matte::surface);
    SetBkColor(dc, color);
    SetDCBrushColor(dc, color);
    return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
}

LRESULT CALLBACK FocusControl(HWND handle, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR ref) {
    auto& control = *reinterpret_cast<Control*>(ref);
    if (message == WM_ERASEBKGND && !control.editor) return 1;
    if (message == WM_MOUSEMOVE && !control.hover && !control.editor) {
        control.hover = true;
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, handle};
        TrackMouseEvent(&track);
        InvalidateRect(handle, nullptr, FALSE);
    } else if (message == WM_MOUSELEAVE) {
        control.hover = false;
        InvalidateRect(handle, nullptr, FALSE);
    } else if (message == WM_SETFOCUS) {
        HWND parent = GetParent(handle);
        Panel& current = CurrentPage();
        Panel* host = parent == current.handle ? &current : parent == modalPage.handle ? &modalPage : nullptr;
        if (host && !building) {
            if (control.box.top < host->scroll) Scroll(*host, control.box.top - Px(6));
            else if (control.box.bottom > host->scroll + host->height)
                Scroll(*host, control.box.bottom - host->height + Px(6));
        }
    }
    return DefSubclassProc(handle, message, wParam, lParam);
}

Control& AddControl(HWND parent, std::vector<std::unique_ptr<Control>>& controls, std::wstring title,
                    Style style, RECT box, Matte matte, std::function<void()> invoke = {},
                    std::function<bool()> checked = {}, bool edit = false) {
    auto entry = std::make_unique<Control>();
    entry->box = box;
    entry->label = std::move(title);
    entry->style = style;
    entry->matte = matte;
    entry->invoke = std::move(invoke);
    entry->checked = std::move(checked);
    const DWORD styleFlags = edit ? ES_NUMBER | ES_AUTOHSCROLL | ES_CENTER : BS_OWNERDRAW;
    entry->handle = CreateWindowExW(0, edit ? L"EDIT" : L"BUTTON", entry->label.c_str(),
        WS_CHILD | WS_TABSTOP | styleFlags, box.left, box.top, box.right - box.left, box.bottom - box.top,
        parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (entry->handle) {
        SetWindowLongPtrW(entry->handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(entry.get()));
        SetWindowSubclass(entry->handle, FocusControl, 1, reinterpret_cast<DWORD_PTR>(entry.get()));
        SendMessageW(entry->handle, WM_SETFONT, reinterpret_cast<WPARAM>(edit ? editFont : theme.body), FALSE);
        if (edit) SendMessageW(entry->handle, EM_SETLIMITTEXT, 4, 0);
        if (!building) ShowWindow(entry->handle, SW_SHOWNA);
    }
    controls.push_back(std::move(entry));
    return *controls.back();
}

Control& Button(Panel& panel, std::wstring title, Style style, RECT rect,
                std::function<void()> action, std::function<bool()> checked = {}, Matte matte = Matte::surface) {
    return AddControl(panel.handle, panel.controls, std::move(title), style, rect, matte,
                      std::move(action), std::move(checked));
}

LRESULT CALLBACK SliderProcedure(HWND handle, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR);

void Slider(Panel& panel, Setting& field, int part, const std::wstring& name, RECT box) {
    auto control = std::make_unique<Control>();
    control->box = box;
    control->slider = &field;
    control->sliderPart = part;
    control->handle = CreateWindowExW(0, TRACKBAR_CLASSW, name.c_str(), WS_CHILD | WS_TABSTOP | TBS_NOTICKS,
        box.left, box.top, box.right - box.left, box.bottom - box.top, panel.handle, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!control->handle) return;
    const HWND handle = control->handle;
    SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(control.get()));
    SetWindowSubclass(handle, FocusControl, 1, reinterpret_cast<DWORD_PTR>(control.get()));
    SetWindowSubclass(handle, SliderProcedure, 2, 0);
    SendMessageW(handle, TBM_SETRANGE, FALSE, part ? MAKELPARAM(0, 100) : MAKELPARAM(field.def->min, field.def->max));
    SendMessageW(handle, TBM_SETPAGESIZE, 0, 5);
    SetPropW(handle, (L"HonorUi.Slider." + std::wstring(field.def->key) + L"." + std::to_wstring(part)).c_str(),
             reinterpret_cast<HANDLE>(1));
    panel.controls.push_back(std::move(control));
}

void PaintSlider(HWND handle, HDC dc) {
    RECT channel{}, thumb{};
    SendMessageW(handle, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&channel));
    SendMessageW(handle, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
    const bool enabled = IsWindowEnabled(handle) != FALSE;
    const bool reversed = (GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0;
    const RECT area = Client(handle);
    Fill(dc, area, surface);
    if (channel.right <= channel.left || thumb.bottom <= thumb.top) return;
    const LONG middle = (thumb.top + thumb.bottom) / 2;
    Round(dc, {channel.left, middle - Px(2), channel.right, middle + Px(2)}, Px(2), line, line);
    const auto* control = reinterpret_cast<const Control*>(GetWindowLongPtrW(handle, GWLP_USERDATA));
    if (!control || !control->sliderHasValue) return;
    const LONG center = std::clamp((thumb.left + thumb.right) / 2, channel.left, channel.right);
    const LONG fillStart = reversed ? center : channel.left;
    const LONG fillEnd = reversed ? channel.right : center;
    if (enabled && fillEnd > fillStart)
        Round(dc, {fillStart, middle - Px(2), fillEnd, middle + Px(2)}, Px(2), accent, accent);
    const auto color = enabled ? accent : muted;
    Round(dc, Box(center - Px(6), middle - Px(6), Px(12), Px(12)), Px(6), color, color);
    if (GetFocus() == handle) DrawFocusRect(dc, &area);
}

LRESULT CALLBACK SliderProcedure(HWND handle, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PRINT || message == WM_PRINTCLIENT || (message == WM_PAINT && wParam)) {
        PaintSlider(handle, reinterpret_cast<HDC>(wParam));
        return 0;
    }
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(handle, &paint);
        {
            PaintBuffer buffer(dc, Client(handle));
            PaintSlider(handle, buffer.Dc());
        }
        EndPaint(handle, &paint);
        return 0;
    }
    return DefSubclassProc(handle, message, wParam, lParam);
}

void Place(Control& control, RECT rect, bool redraw = true) {
    control.box = rect;
    MoveWindow(control.handle, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, redraw);
}

void PaintControl(const DRAWITEMSTRUCT& item) {
    auto* control = reinterpret_cast<Control*>(GetWindowLongPtrW(item.hwndItem, GWLP_USERDATA));
    if (!control) return;
    const auto style = control->style;
    const RECT area = item.rcItem;
    const bool active = control->checked && control->checked();
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    COLORREF color = disabled ? palette.disabledText : ink;
    COLORREF fill = surface, stroke = line;
    const COLORREF matte = MatteColor(control->matte);

    Fill(item.hDC, area, matte);
    if (style == Style::primary) {
        fill = disabled ? palette.disabledFill : control->hover ? accentDark : accent;
        color = disabled ? palette.disabledText : palette.onAccent;
        stroke = fill;
    } else if (style == Style::nav || style == Style::mode || style == Style::help || style == Style::link) {
        fill = active ? selected : control->hover ? tint : matte;
        stroke = fill;
        if (active || style == Style::help || style == Style::link) color = accentDark;
    } else if (active || control->hover) {
        fill = tint;
        stroke = palette.highlightLine;
        color = accentDark;
    } else if (style == Style::option) {
        fill = input;
    }
    Round(item.hDC, area, Px(style == Style::profile ? 11 : 7), fill, stroke);
    if (style == Style::help) {
        RECT circle = Box((area.right - Px(17)) / 2, (area.bottom - Px(17)) / 2, Px(17), Px(17));
        Round(item.hDC, circle, Px(9), fill, palette.highlightLine);
        Text(item.hDC, theme.smallText, L"?", circle, accentDark, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    } else if (style == Style::nav && control->iconIndex >= 0) {
        DrawIcon(item.hDC, navIcons[control->iconIndex], Px(11), (area.bottom - Px(17)) / 2, Px(17), accentDark);
        WrappedText(item.hDC, active ? theme.strong : theme.body, control->label,
                    {Px(38), Px(2), area.right-Px(6), area.bottom-Px(2)}, color);
    } else if (style == Style::profile) {
        RECT name{Px(12), Px(8), area.right-Px(32), area.bottom};
        name.bottom = name.top + ParagraphHeight(item.hDC, theme.strong, control->label, name.right-name.left);
        WrappedText(item.hDC, theme.strong, control->label, name, color);
        Text(item.hDC, theme.smallText, control->secondary, {Px(12), name.bottom+Px(5), area.right-Px(12), area.bottom-Px(4)},
             muted, DT_WORDBREAK | DT_EDITCONTROL);
    } else if (style == Style::value) {
        Text(item.hDC, theme.body, control->label, {Px(11), 0, area.right-Px(9), area.bottom}, muted);
    } else if (style == Style::option || style == Style::fold) {
        const int size = Px(14);
        const bool open = style == Style::fold && active;
        WrappedText(item.hDC, theme.body, control->label, {Px(11), Px(2), area.right-Px(26), area.bottom-Px(2)}, color);
        Text(item.hDC, theme.smallText, open ? L"−" : style == Style::fold ? L"+" : L"⌄",
             {area.right-Px(25), 0, area.right-Px(25)+size, area.bottom}, muted, DT_VCENTER | DT_SINGLELINE | DT_CENTER);
    } else {
        WrappedText(item.hDC, style == Style::primary || active ? theme.strong : theme.body, control->label,
                    {Px(4), 0, area.right-Px(4), area.bottom}, color, true);
    }
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        RECT outline = area;
        InflateRect(&outline, -Px(2), -Px(2));
        HBRUSH brush = CreateSolidBrush(focus);
        FrameRect(item.hDC, &outline, brush);
        DeleteObject(brush);
    }
}

void Clear(Panel& panel) {
    for (const auto& control : panel.controls) if (control->handle) {
        SetWindowPos(control->handle, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_HIDEWINDOW);
        DestroyWindow(control->handle);
    }
    panel.controls.clear();
    panel.art.clear();
    panel.fieldCount = 0;
}

void Scroll(Panel& panel, int position) {
    panel.scroll = std::clamp(position, 0, std::max(0, panel.total - panel.height));
    SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL};
    info.nMax = std::max(0, panel.total - 1);
    info.nPage = static_cast<UINT>(std::max(0, panel.height));
    info.nPos = panel.scroll;
    if (panel.scrollbar) {
        const int barWidth = GetSystemMetricsForDpi(SM_CXVSCROLL, theme.dpi);
        SetScrollInfo(panel.scrollbar, SB_CTL, &info, FALSE);
        SetWindowPos(panel.scrollbar, HWND_TOP, panel.width, 0, barWidth, panel.height,
                     SWP_NOACTIVATE | SWP_NOREDRAW | (panel.total > panel.height ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    }
    const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | (building ? SWP_SHOWWINDOW : 0);
    HDWP batch = BeginDeferWindowPos(static_cast<int>(panel.controls.size()));
    for (const auto& control : panel.controls) {
        if (!batch) break;
        if (!control->handle) continue;
        const RECT r = control->box;
        batch = DeferWindowPos(batch, control->handle, nullptr, r.left, r.top - panel.scroll,
                              r.right - r.left, r.bottom - r.top, flags);
    }
    if (!batch || !EndDeferWindowPos(batch)) {
        for (const auto& control : panel.controls) if (control->handle) {
            const RECT r = control->box;
            SetWindowPos(control->handle, nullptr, r.left, r.top - panel.scroll,
                         r.right - r.left, r.bottom - r.top, flags);
        }
    }
    if (!building) RedrawWindow(panel.handle, nullptr, nullptr, RDW_INVALIDATE | RDW_NOERASE | RDW_ALLCHILDREN);
}

void ScrollMessage(Panel& panel, UINT message, WPARAM wParam) {
    if (message == WM_MOUSEWHEEL) {
        panel.wheelRemainder += GET_WHEEL_DELTA_WPARAM(wParam);
        const int steps = panel.wheelRemainder / WHEEL_DELTA;
        panel.wheelRemainder %= WHEEL_DELTA;
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        const int amount = lines == WHEEL_PAGESCROLL ? panel.height : Px(18) * std::min(20U, lines);
        Scroll(panel, panel.scroll - steps * amount);
        return;
    }
    int target = panel.scroll;
    switch (LOWORD(wParam)) {
    case SB_LINEUP: target -= Px(22); break;
    case SB_LINEDOWN: target += Px(22); break;
    case SB_PAGEUP: target -= panel.height - Px(24); break;
    case SB_PAGEDOWN: target += panel.height - Px(24); break;
    case SB_TOP: target = 0; break;
    case SB_BOTTOM: target = panel.total; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: {
        SCROLLINFO info{sizeof(info), SIF_TRACKPOS};
        target = GetScrollInfo(panel.scrollbar, SB_CTL, &info) ? info.nTrackPos : HIWORD(wParam);
        break;
    }
    default: return;
    }
    Scroll(panel, target);
}

void PaintScrollbar(HWND handle, HDC dc, const Panel& panel) {
    const RECT area = Client(handle);
    Fill(dc, area, &panel == &modalPage ? surface : background);
    SCROLLBARINFO metrics{sizeof(metrics)};
    if (!GetScrollBarInfo(handle, OBJID_CLIENT, &metrics)) return;
    const int center = area.right / 2;
    const int half = std::max(1, Px(3));
    const RECT thumb{center-half, metrics.xyThumbTop, center+half, metrics.xyThumbBottom};
    const COLORREF color = GetCapture() == handle ? accentDark : muted;
    if (thumb.bottom > thumb.top) Round(dc, thumb, half, color, color);
    constexpr UINT centered = DT_CENTER | DT_SINGLELINE | DT_VCENTER;
    Text(dc, theme.smallText, L"⌃", {0, 0, area.right, metrics.dxyLineButton}, color, centered);
    Text(dc, theme.smallText, L"⌄", {0, area.bottom-metrics.dxyLineButton, area.right, area.bottom}, color, centered);
}

LRESULT CALLBACK ScrollbarProcedure(HWND handle, UINT message, WPARAM wParam, LPARAM lParam,
                                   UINT_PTR, DWORD_PTR data) {
    const auto& panel = *reinterpret_cast<const Panel*>(data);
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(handle, &paint);
        {
            PaintBuffer buffer(dc, paint.rcPaint);
            PaintScrollbar(handle, buffer.Dc(), panel);
        }
        EndPaint(handle, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        PaintScrollbar(handle, reinterpret_cast<HDC>(wParam), panel);
        return 0;
    }
    return DefSubclassProc(handle, message, wParam, lParam);
}

void PaintPanel(Panel& panel, HDC dc, const RECT& clip) {
    const COLORREF base = &panel == &modalPage ? surface : background;
    Fill(dc, clip, base);
    for (const Drawing& drawing : panel.art) {
        RECT rect = drawing.box;
        OffsetRect(&rect, 0, -panel.scroll);
        RECT intersection{};
        if (!IntersectRect(&intersection, &clip, &rect)) continue;
        switch (drawing.art) {
        case Art::card:
            Round(dc, rect, Px(12), surface, line);
            break;
        case Art::heading:
            WrappedText(dc, theme.heading, drawing.text, rect, ink);
            break;
        case Art::subheading:
            WrappedText(dc, theme.strong, drawing.text, rect, ink);
            break;
        case Art::hint:
            WrappedText(dc, theme.smallText, drawing.text, rect, muted);
            break;
        case Art::paragraph:
            Text(dc, theme.body, drawing.text, rect, ink, DT_WORDBREAK);
            break;
        case Art::rule:
            Fill(dc, rect, divider);
            break;
        case Art::chargeValue: {
            devices::ChargeWindow limits;
            const bool valid = devices::ChargeWindow::ParseReadback(drawing.setting->draft, limits);
            std::wstring label = drawing.text + L"  ";
            label += valid ? std::to_wstring(drawing.gutter == 1 ? limits.start : limits.stop) + L"%" : L"—";
            WrappedText(dc, theme.smallText, label, rect, muted);
            break;
        }
        case Art::row: {
            const Setting& field = *drawing.setting;
            const int right = rect.right - drawing.gutter;
            const int titleTop = rect.top + Px(6);
            const int noteTop = titleTop + drawing.titleHeight + Px(4);
            WrappedText(dc, theme.strong, drawing.text,
                        {rect.left, titleTop, rect.left+drawing.labelWidth, titleTop+drawing.titleHeight}, ink);
            const bool dirty = field.current != field.draft;
            const bool charge = demo && field.def->key == L"charge"sv;
            if (charge && *field.def->hint) {
                WrappedText(dc, theme.smallText, tr(field.def->hint),
                            {rect.left, noteTop, right, noteTop+drawing.noteHeight}, muted);
            }
            if (dirty || charge || !demo) {
                const std::wstring value = field.Source();
                const int lower = charge ? rect.bottom - Px(25) : noteTop;
                WrappedText(dc, theme.smallText, value, {rect.left, lower, right, rect.bottom-Px(3)}, dirty ? accentDark : muted);
            } else if (*field.def->hint) {
                WrappedText(dc, theme.smallText, tr(field.def->hint),
                            {rect.left, noteTop, right, noteTop+drawing.noteHeight}, muted);
            }
            if (field.def->min >= 0 && (demo || field.Editable())) {
                const RECT frame = Box(rect.right - Px(89), rect.top + Px(14), Px(89), Px(33));
                Round(dc, frame, Px(6), input, line);
            }
            break;
        }
        case Art::tableHead:
        case Art::difference: {
            const bool head = drawing.art == Art::tableHead;
            Fill(dc, rect, head ? rail : surface);
            Fill(dc, {rect.left, rect.bottom-1, rect.right, rect.bottom}, line);
            const int width = rect.right - rect.left;
            const int second = rect.left + width * 52 / 100;
            const int third = rect.left + width * 76 / 100;
            const Setting* setting = drawing.setting;
            HFONT font = head ? theme.strong : theme.body;
            WrappedText(dc, font, head ? tr(L"设置") : setting->Qualified(), {rect.left+Px(10), rect.top, second-Px(8), rect.bottom}, ink);
            WrappedText(dc, font, head ? tr(L"已读回") : setting->Display(setting->current), {second, rect.top, third-Px(8), rect.bottom}, muted);
            WrappedText(dc, font, head ? tr(L"目标") : setting->Display(setting->draft), {third, rect.top, rect.right-Px(8), rect.bottom}, accentDark);
            break;
        }
        }
    }
}

std::vector<Setting*> profileFields;

void Edited(Setting& item, const std::wstring& value, bool repaintPage = true) {
    if (!item.Editable() || Writing()) return;
    if (item.current == item.draft) {
        item.draftScope = item.Scope();
        item.draftBase = item.current;
    }
    item.draft = value;
    profileFields.erase(std::remove(profileFields.begin(), profileFields.end(), &item), profileFields.end());
    selectedProfile.clear();
    statusText = Changes() ? tr(L"编辑中的值尚未写入") :
                 demo ? tr(L"示例当前值已读回") : tr(L"设备状态已读取");
    statusTone = Tone::neutral;
    Refresh(repaintPage);
}

void Command(HWND control, UINT notification) {
    if (!control || building) return;
    auto* entry = reinterpret_cast<Control*>(GetWindowLongPtrW(control, GWLP_USERDATA));
    if (!entry) return;
    if (entry->editor && notification == EN_CHANGE) {
        wchar_t value[12]{};
        GetWindowTextW(control, value, static_cast<int>(std::size(value)));
        entry->label = value;
        Edited(*entry->editor, value);
        if (entry->editor->def->key == L"brightness"sv || entry->editor->def->key == L"dcBrightness"sv)
            UpdatePanelValues(CurrentPage(), entry->editor);
        QueueAutoApply(400);
    } else if (entry->editor && notification == EN_KILLFOCUS) {
        QueueAutoApply();
    } else if (notification == BN_CLICKED && entry->invoke) {
        // A navigation action may rebuild the window that owns this control.
        const auto invoke = entry->invoke;
        invoke();
    }
}

void Slide(Panel& panel, HWND handle, UINT notification) {
    if (building || !handle) return;
    auto* control = reinterpret_cast<Control*>(GetWindowLongPtrW(handle, GWLP_USERDATA));
    if (!control || !control->slider || !IsWindowEnabled(handle)) return;
    if (notification == TB_ENDTRACK) {
        QueueAutoApply();
        return;
    }
    auto& field = *control->slider;
    const int position = static_cast<int>(SendMessageW(handle, TBM_GETPOS, 0, 0));
    if (!demo && GetCapture() == handle) {
        CancelAutoApply();
        autoApplyAfterRead = false;
    }
    if (control->sliderPart) {
        devices::ChargeWindow limits;
        if (!devices::ChargeWindow::Parse(field.draft, limits)) return;
        constexpr int step = 5;
        const bool lower = control->sliderPart == 1;
        const int previous = lower ? limits.start : limits.stop;
        if (position != previous) {
            const bool stepAction = notification == TB_LINEUP || notification == TB_LINEDOWN ||
                notification == TB_PAGEUP || notification == TB_PAGEDOWN;
            int threshold = (position + step / 2) / step * step;
            if (stepAction)
                threshold = (position > previous ? previous / step + 1 : (previous - 1) / step) * step;
            const int next = lower ? std::min(threshold, (limits.stop - 1) / step * step) :
                std::max(threshold, (limits.start / step + 1) * step);
            if ((position > previous && next > previous) || (position < previous && next < previous)) {
                (lower ? limits.start : limits.stop) = next;
                Edited(field, limits.Key(), false);
            }
        }
    } else if (field.draft != std::to_wstring(position)) {
        Edited(field, std::to_wstring(position), false);
    }
    InvalidateValue(panel, field);
    UpdatePanelValues(panel, &field);
    InvalidateRect(handle, nullptr, FALSE);
}

LRESULT CALLBACK PanelProcedure(HWND handle, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* panel = reinterpret_cast<Panel*>(GetWindowLongPtrW(handle, GWLP_USERDATA));
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(handle, &paint);
        if (panel) {
            PaintBuffer buffer(dc, paint.rcPaint);
            PaintPanel(*panel, buffer.Dc(), paint.rcPaint);
        }
        EndPaint(handle, &paint);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT:
        if (panel) PaintPanel(*panel, reinterpret_cast<HDC>(wParam), Client(handle));
        return 0;
    case WM_COMMAND: Command(reinterpret_cast<HWND>(lParam), HIWORD(wParam)); return 0;
    case WM_HSCROLL: if (panel) Slide(*panel, reinterpret_cast<HWND>(lParam), LOWORD(wParam)); return 0;
    case WM_DRAWITEM: PaintControl(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam)); return TRUE;
    case WM_CTLCOLORBTN: return ButtonBackground(wParam, lParam);
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(wParam), IsWindowEnabled(reinterpret_cast<HWND>(lParam)) ? ink : muted);
        SetBkColor(reinterpret_cast<HDC>(wParam), input);
        return reinterpret_cast<LRESULT>(editBrush);
    case WM_VSCROLL:
    case WM_MOUSEWHEEL:
        if (panel) ScrollMessage(*panel, message, wParam);
        return 0;
    }
    return DefWindowProcW(handle, message, wParam, lParam);
}

void HelpFor(const model::Field& def) {
    const auto show = [&def](std::wstring title, std::wstring detail, std::wstring source) {
        if (const auto* reason = Field(def.key).DisabledReason()) detail = std::wstring(reason) + L"\n\n" + detail;
        OpenHelp(std::move(title), std::move(detail), std::move(source));
    };
    if (def.key == L"hdr"sv) {
        std::wstring detail = ChineseUi() ? def.help : tr(L"#hdr");
        show(tr(def.label), std::move(detail), L"https://support.microsoft.com/en-us/windows/hardware/display-graphics/hdr-settings-in-windows");
        return;
    }
    if (def.key == L"honorCamera"sv) {
        show(tr(def.label), tr(L"#cameraVendor"), def.source);
        return;
    }
    if (def.key == L"panelReadingAuto"sv || def.key == L"panelDimming"sv) {
        show(tr(def.label), tr(def.key == L"panelReadingAuto"sv ? L"#panelReadingAuto" : L"#panelDimming"), def.source);
        return;
    }
    if (devices::panelLut::IsCurveSetting(def.key) || def.key == L"panelReading"sv) {
        const auto* help = def.key == L"panelEye"sv ? L"#panelEye" :
            def.key == L"panelEyeStrength"sv ? L"#panelEyeStrength" :
            def.key == L"panelTemperature"sv ? L"#panelTemperature" :
            devices::panelLut::TintIndex(def.key) >= 0 ? L"#panelTint" : L"#panelReading";
        show(tr(def.label), tr(help), def.source);
        return;
    }
    if (def.key == L"grayReading"sv) {
        show(tr(def.label), tr(L"#grayReading"), def.source);
        return;
    }
    if (def.key == L"gamut"sv || def.key == L"icc"sv) {
        show(tr(def.label), tr(def.key == L"gamut"sv ? L"#gamut" : L"#icc"), def.source);
        return;
    }
    const std::wstring_view settingKey(def.key);
    if (settingKey == L"turboState") { HelpFor(L"turbo"sv); return; }
    if (devices::FindTouchpadPreference(settingKey)) {
        show(tr(def.label), tr(L"#touchpadPreference"), def.source);
        return;
    }
    if (settingKey == L"factoryScene") {
        show(tr(def.label), tr(L"#factoryScene"), def.source);
        return;
    }
    if (settingKey == L"hdrApl") {
        show(tr(def.label), tr(L"#hdrApl"), def.source);
        return;
    }
    if (settingKey == L"fanBoost" || settingKey == L"smartFan") {
        show(tr(def.label), tr(settingKey == L"fanBoost" ? L"#fanBoost" : L"#smartFan"), def.source);
        return;
    }
    if (settingKey == L"fnPriority" || settingKey == L"keyboardTimeout") {
        show(tr(def.label), tr(settingKey == L"fnPriority" ? L"#fnPriority" : L"#keyboardTimeout"), def.source);
        return;
    }
    if (settingKey == L"screenTouchGate") {
        show(tr(def.label), tr(L"#screenTouchGate"), def.source);
        return;
    }
    if (settingKey == L"touchpad") {
        show(tr(def.label), tr(L"#touchpadMaster"), def.source);
        return;
    }
    if (settingKey == L"firmwarePl1" || settingKey == L"firmwarePl2" || settingKey == L"cameraDesktop" || settingKey == L"honorCamera" ||
        settingKey.substr(0, 5) == L"saved") {
        const wchar_t* help = settingKey == L"firmwarePl1" ? L"#firmwarePl1" :
                              settingKey == L"firmwarePl2" ? L"#firmwarePl2" :
                              settingKey == L"cameraDesktop" ? L"#cameraDesktop" :
                              settingKey == L"honorCamera" ? L"#honorCamera" : L"#displaySaved";
        show(tr(def.label), tr(help), def.source);
        return;
    }
    if (settingKey != L"mute" && settingKey != L"dts" && settingKey != L"dtsMode" && IsAudioSnapshotField(def)) {
        const std::wstring_view key(def.key);
        const wchar_t* help = key == L"speakerPath" || key == L"micPreference" ? L"#audioSaved" :
            devices::IsHeadphoneControl(key) ? L"#headphoneEffects" : key == L"speakerApo" ? L"#speakerApo" :
            key == L"micScene" ? L"#micScene" : key == L"callNoise" ? L"#callNoise" : L"#audioEndpoint";
        std::wstring detail = tr(help);
        if (key == L"audioOutput" || key == L"audioInput") {
            const auto& name = Field(key).current;
            if (!name.empty()) detail = name + L"\n\n" + detail;
        }
        show(tr(def.label), std::move(detail), def.source);
        return;
    }
    if (ChineseUi()) {
        std::wstring copy = def.help;
        if (!demo && def.key == L"charge"sv)
            copy += std::wstring(L"\n\n") + tr(L"#chargeSliders") + L" " + tr(L"松开滑杆后自动应用。");
        show(Field(def.key).Qualified(), std::move(copy), def.source);
        return;
    }
    std::wstring key(def.key);
    const bool policy = key.rfind(L"ac", 0) == 0 ||
                        (key.rfind(L"dc", 0) == 0 && key != L"dcBrightness" && key != L"dcAdaptive");
    const bool efficiencyClass = policy && key.back() == L'1';
    if (policy) key = key.substr(2, key.size()-2-(efficiencyClass ? 1 : 0));
    if (key == L"speaker" || key == L"headphone") key = L"effects";
    std::wstring copy = tr((L"#" + key).c_str());
    if (!demo && key == L"charge")
        copy += std::wstring(L"\n\n") + tr(L"#chargeSliders") + L" " + tr(L"松开滑杆后自动应用。");
    if (efficiencyClass) copy += std::wstring(L"\n\n") + tr(L"#class");
    show(Field(def.key).Qualified(), std::move(copy), def.source);
}

void OpenProfileHelp(const model::Profile& profile) {
    if (demo && ChineseUi()) {
        OpenHelp(profile.label, profile.help);
        return;
    }
    std::wstring copy = demo ? tr(L"#profile") : tr(L"选择后会自动应用以下设置，可撤销上次操作。");
    const auto pairs = Split(profile.values);
    for (size_t i = 0; i < pairs.size(); i += 2) {
        const Setting& field = Field(pairs[i]);
        copy += L"\n\n" + field.Qualified() + L"   " + field.Display(pairs[i+1]);
    }
    OpenHelp(tr(profile.label), std::move(copy));
}

void HelpFor(std::wstring_view id) {
    for (const auto& entry : model::extraHelp) if (id == entry.key) {
        std::wstring detail = ChineseUi() ? entry.text : tr((std::wstring(L"#") + entry.key).c_str());
        if (id == L"turbo" && !demo) {
            if (const auto* reason = Field(L"turboState").DisabledReason()) detail = std::wstring(reason) + L"\n\n" + detail;
        }
        OpenHelp(tr(entry.label), std::move(detail), entry.source);
        return;
    }
}

void OptionMenu(HWND anchor, Setting& field) {
    if (!field.Editable() || Writing()) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    for (size_t i = 0; i < field.choices.size(); i += 2) {
        UINT flags = MF_STRING | (field.choices[i] == field.draft ? MF_CHECKED : 0);
        if (std::wstring_view(field.def->key) == L"factoryScene" && field.choices[i] == L"custom") flags |= MF_GRAYED;
        AppendMenuW(menu, flags, i / 2 + 1, tr(field.choices[i+1].c_str()));
    }
    RECT button{};
    GetWindowRect(anchor, &button);
    const UINT align = RightToLeft() ? TPM_RIGHTALIGN | TPM_LAYOUTRTL : TPM_LEFTALIGN;
    const UINT index = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | align,
                                         RightToLeft() ? button.right : button.left, button.bottom, window, nullptr);
    DestroyMenu(menu);
    if (index && index <= field.choices.size() / 2) {
        Edited(field, field.choices[(index - 1) * 2]);
        auto* item = reinterpret_cast<Control*>(GetWindowLongPtrW(anchor, GWLP_USERDATA));
        if (!item || item->option != &field) return;
        item->label = field.Display(field.draft);
        SetWindowTextW(anchor, (std::wstring(tr(field.def->label)) + L"：" + item->label).c_str());
        InvalidateRect(anchor, nullptr, FALSE);
        UpdatePanelValues(CurrentPage(), &field);
        QueueAutoApply();
    }
}

class PageBuilder {
public:
    PageBuilder(Panel& panel, HDC measure) : panel_(panel), measure_(measure) {}

    void Add(Art kind, RECT rect, std::wstring text = L"", Setting* field = nullptr, int gutter = 0) {
        panel_.art.push_back({kind, rect, std::move(text), field, gutter});
    }

    int Title(const wchar_t* label, const wchar_t* hint, int x, int y, int w) {
        const int head = std::max(Px(36), ParagraphHeight(measure_, theme.heading, label, w)+Px(3));
        const int note = std::max(Px(21), ParagraphHeight(measure_, theme.smallText, hint, w)+Px(3));
        Add(Art::heading, Box(x, y, w, head), label);
        Add(Art::hint, Box(x, y+head+Px(3), w, note), hint);
        return y + head + note + Px(18);
    }

    int Row(std::wstring_view key, int x, int top, int width) {
        Setting& field = Field(key);
        const model::Field& def = *field.def;
        const bool charge = demo && key == L"charge";
        const bool chargeSliders = !demo && key == L"charge";
        const bool scalarSlider = !demo && (key == L"brightness" || key == L"dcBrightness" ||
                                            key == L"panelEyeStrength" || devices::panelLut::TintIndex(key) >= 0);
        const bool number = def.min >= 0;
        const int controlWidth = number ? Px(89) : std::max(Px(104), std::min(Px(245), width * 43 / 100));
        const int end = x + width;
        const int labelWidth = charge ? width : width - controlWidth - Px(16);
        std::wstring text = std::wstring(tr(def.label)) + (*def.unit ? L" (" + std::wstring(def.unit) + L")" : L"");
        const int usableLabel = std::max(Px(40), labelWidth-Px(30));
        const int helpX = x + std::min(TextWidth(measure_, theme.strong, text) + Px(4), usableLabel+Px(3));
        const int title = std::max(Px(23), ParagraphHeight(measure_, theme.strong, text, usableLabel)+Px(2));
        int note = std::max(Px(20), ParagraphHeight(measure_, theme.smallText, tr(def.hint), labelWidth)+Px(2));
        if (devices::FindTouchpadPreference(key)) {
            note = std::max(note, ParagraphHeight(measure_, theme.smallText,
                            tr(L"本工具保存的选择 · 设备状态未知"), labelWidth)+Px(2));
        }
        const int stride = std::min(Px(170), (width+Px(6))/3);
        int option = Px(34);
        if (!number) for (size_t i = 1; i < field.choices.size(); i += 2) {
            option = std::max(option, ParagraphHeight(measure_, charge ? theme.strong : theme.body,
                                tr(field.choices[i].c_str()), charge ? stride-Px(15) : controlWidth-Px(37))+Px(7));
        }
        for (const std::wstring& state : {field.Source(), std::wstring(tr(L"未接入或暂不可读")),
                                        std::wstring(tr(L"来自设备回读")), tr(L"当前回读 ") + std::wstring(L"100%")}) {
            note = std::max(note, ParagraphHeight(measure_, theme.smallText, state, labelWidth)+Px(2));
        }
        const int buttonY = charge ? title+note+Px(15) : Px(14);
        const int height = charge ? buttonY+option+Px(32) : std::max({Px(62), title+note+Px(16), option+Px(24)});
        const RECT hit = Box(helpX, top + Px(4), Px(26), Px(27));
        Add(Art::row, Box(x, top, width, height), text, &field, width - labelWidth);
        auto& drawing = panel_.art.back();
        drawing.labelWidth = usableLabel;
        drawing.titleHeight = title;
        drawing.noteHeight = note;
        Button(panel_, tr(L"查看") + text + tr(L"的说明"), Style::help, hit, [&def] { HelpFor(def); });
        ++panel_.fieldCount;
        if (charge) {
            for (size_t index = 0; index < field.choices.size(); index += 2) {
                const std::wstring choice = field.choices[index];
                Button(panel_, tr(field.choices[index+1].c_str()), Style::chip,
                    Box(x + stride * static_cast<int>(index / 2), top + buttonY, stride-Px(6), option),
                    [&field, choice] { Edited(field, choice); }, [&field, choice] { return field.draft == choice; });
            }
        } else if (number && (demo || devices::Writer(key) != devices::Backend::none)) {
            auto& control = AddControl(panel_.handle, panel_.controls, field.draft, Style::option,
                Box(end-Px(84), top+Px(20), Px(79), Px(22)), Matte::input, {}, {}, true);
            control.editor = &field;
            SetPropW(control.handle, L"HonorUi.Numeric", reinterpret_cast<HANDLE>(1));
            SetPropW(control.handle, (L"HonorUi.Field." + std::wstring(key)).c_str(), reinterpret_cast<HANDLE>(1));
            if (!demo) EnableWindow(control.handle, field.Editable() && !Writing());
        } else {
            auto& control = Button(panel_, field.Display(field.draft), demo || field.Editable() ? Style::option : Style::value,
                                   Box(end-controlWidth, top+buttonY, controlWidth, option), {});
            control.option = &field;
            control.invoke = [anchor = control.handle, &field] { OptionMenu(anchor, field); };
            SetWindowTextW(control.handle, (std::wstring(tr(def.label)) + L": " + control.label).c_str());
            EnableWindow(control.handle, field.choices.size() > 2 && field.Editable() && !Writing());
        }
        int extra = 0;
        if (chargeSliders) {
            for (int part = 1; part <= 2; ++part) {
                const std::wstring label = tr(part == 1 ? L"起充下限" : L"停充上限");
                const auto labelHeight = std::max(Px(22), ParagraphHeight(measure_, theme.smallText, label + L"  100%", width));
                const auto y = top + height + extra;
                Add(Art::chargeValue, Box(x, y, width, labelHeight), label, &field, part);
                Slider(panel_, field, part, label, Box(x, y + labelHeight, width, Px(27)));
                extra += labelHeight + Px(32);
            }
        } else if (scalarSlider) {
            Slider(panel_, field, 0, text, Box(x, top + height, width, Px(28)));
            extra = Px(34);
        }
        return height + extra;
    }

    int Group(const std::vector<std::wstring>& fields, int x, int y, int w, const wchar_t* title = nullptr) {
        const size_t start = panel_.art.size();
        Add(Art::card, Box(x, y, w, 0));
        int top = y + Px(5);
        if (title) {
            const int h = std::max(Px(24), ParagraphHeight(measure_, theme.strong, title, w-Px(28))+Px(3));
            Add(Art::subheading, Box(x+Px(14), top+Px(4), w-Px(28), h), title);
            top += h+Px(8);
        }
        for (size_t count = 0; count < fields.size(); ++count) {
            if (count) Add(Art::rule, Box(x+Px(14), top, w-Px(28), 1));
            top += Row(fields[count], x+Px(14), top, w-Px(28));
        }
        panel_.art[start].box.bottom = top + Px(5);
        return top + Px(17);
    }

    int Fold(std::wstring id, const wchar_t* title, int x, int y, int w, const std::function<int(int)>& content) {
        const std::wstring key = panel_.view + L":" + id;
        Button(panel_, title, Style::fold, Box(x, y, w, Px(39)), [key] {
            folds[key] = !folds[key];
            RenderPage(true);
        }, [key] { return folds[key]; }, Matte::background);
        y += Px(47);
        return folds[key] ? content(y) : y + Px(1);
    }

    int Category(int c, int x, int y, int w) {
        switch (c) {
        case 0: return Group({L"charge", L"lid"}, x, y, w);
        case 1: {
            const std::wstring power = battery ? L"dc" : L"ac";
            const int pluggedWidth = std::max(Px(63), TextWidth(measure_, theme.strong, tr(L"插电"))+Px(20));
            const int batteryWidth = std::max(Px(63), TextWidth(measure_, theme.strong, tr(L"电池"))+Px(20));
            const int batteryX = x+pluggedWidth+Px(7);
            Button(panel_, tr(L"插电"), Style::chip, Box(x, y, pluggedWidth, Px(32)), [] {
                if (battery) { battery = false; RenderPage(); }
            }, [] { return !battery; }, Matte::background);
            Button(panel_, tr(L"电池"), Style::chip, Box(batteryX, y, batteryWidth, Px(32)), [] {
                if (!battery) { battery = true; RenderPage(); }
            }, [] { return battery; }, Matte::background);
            Button(panel_, tr(L"查看供电条件的说明"), Style::help, Box(batteryX+batteryWidth+Px(8), y, Px(30), Px(32)),
                   [] { HelpFor(supplyHelp); }, {}, Matte::background);
            y = Group({power+L"Epp", power+L"Max", power+L"Short"}, x, y+Px(44), w);
            y = Fold(L"advanced", tr(L"高级 CPU 设置"), x, y, w, [&](int top) {
                return Group({power+L"Min", power+L"Boost", power+L"ParkMin", power+L"ParkMax", power+L"Long",
                              power+L"Cooling", power+L"Epp1", power+L"Min1", power+L"Max1", power+L"ParkMin1",
                              power+L"ParkMax1"}, x, top, w);
            });
            y = Fold(L"igpu", tr(L"iGPU 核心频率"), x, y, w,
                     [&](int top) { return Group({L"gpuMin", L"gpuMax"}, x, top, w); });
            y = Fold(L"plan", tr(L"电源计划和能力状态"), x, y, w,
                     [&](int top) { return Group({L"plan"}, x, top, w); });
            if (!demo) {
                y = Group({L"turboState", L"factoryScene", L"firmwarePl1", L"firmwarePl2"}, x, y, w, tr(L"当前 CPU 封装功耗上限"));
                return Group({L"smartFan", L"fanBoost"}, x, y, w, tr(L"风扇控制"));
            }
            Add(Art::subheading, Box(x+Px(4), y, w-Px(8), Px(27)), L"HONOR Turbo");
            Button(panel_, tr(L"查看 HONOR Turbo 的说明"), Style::help, Box(x+Px(109), y, Px(27), Px(28)),
                   [] { HelpFor(L"turbo"); }, {}, Matte::background);
            Add(Art::hint, Box(x+Px(4), y+Px(25), w-Px(8), Px(24)),
                demo ? tr(L"缺少高性能电源计划，当前无法开启。") : tr(L"未接入或暂不可读"));
            return y+Px(56);
        }
        case 2:
            y = Group({L"brightness", L"refresh", L"hdr", L"appearance"}, x, y, w);
            if (!demo) {
                y = Group({L"icc", L"gamut", L"panelEye", L"panelEyeStrength", L"panelTemperature", L"panelReading", L"panelReadingAuto", L"panelDimming", L"hdrApl", L"grayReading"}, x, y, w);
                y = Fold(L"panel-tint", tr(L"自定义色调"), x, y, w, [&](int top) {
                    return Group({L"panelTintRed", L"panelTintGreen", L"panelTintBlue"}, x, top, w);
                });
                y = Fold(L"saved-display", tr(L"荣耀保存的显示选择"), x, y, w,
                         [&](int top) { return Group({L"savedGamut", L"savedEye", L"savedTemperature", L"savedEbook"}, x, top, w); });
            }
            return Fold(L"display-plan", tr(L"电池侧显示策略"), x, y, w,
                         [&](int top) { return Group({L"dcBrightness", L"dcAdaptive"}, x, top, w); });
        case 3: {
            if (demo) return Group({L"keyboard", L"edges", L"screenTouch"}, x, y, w);
            y = Group({L"keyboard", L"keyboardTimeout", L"fnPriority"}, x, y, w);
            y = Group({L"touchpad", L"screenTouchGate", L"screenTouch"}, x, y, w);
            y = Group({L"touchpadHaptics", L"touchpadBrightnessEdge", L"touchpadVolumeEdge",
                       L"touchpadControlCenterEdge", L"touchpadWindowEdge"}, x, y, w, tr(L"触控板设置"));
            const auto* label = tr(L"验证左右边缘手势");
            const int height = std::max(Px(34), ParagraphHeight(measure_, theme.body, label, w-Px(24)) + Px(10));
            const int width = std::min(w, TextWidth(measure_, theme.strong, label) + Px(28));
            Button(panel_, label, Style::plain, Box(x, y+Px(8), width, height), CheckEdgeReports, {}, Matte::background);
            return y + height + Px(16);
        }
        case 4:
            if (!demo) {
                y = Group({L"speakerApo", L"headphonePath", L"headphoneApo", L"headphoneDtsMode"}, x, y, w, L"Smart Audio");
                y = Group({L"audioOutput", L"mute", L"audioInput"}, x, y, w, tr(L"Windows 音频端点"));
                y = Group({L"micPreference", L"micScene", L"callNoise"}, x, y, w, tr(L"麦克风与降噪"));
                if (devices::IsCharacterizedHonor()) return y;
                return Fold(L"dts", L"DTS", x, y, w,
                            [&](int top) { return Group({L"dts", L"dtsMode"}, x, top, w); });
            }
            y = Group({L"mute", L"speaker", L"headphone"}, x, y, w);
            return Fold(L"dts", tr(L"Realtek 耳机 · DTS"), x, y, w,
                         [&](int top) { return Group({L"dts", L"dtsMode"}, x, top, w); });
        case 5: {
            if (demo) return Group({L"camera", L"cameraDevice"}, x, y, w);
            y = Group({L"camera", L"cameraDesktop", L"honorCamera", L"cameraDevice"}, x, y, w);
            const auto* label = tr(L"检测摄像头画面");
            const int height = std::max(Px(34), ParagraphHeight(measure_, theme.body, label, w-Px(24)) + Px(10));
            const int width = std::min(w, TextWidth(measure_, theme.strong, label) + Px(28));
            Button(panel_, label, Style::plain, Box(x, y+Px(8), width, height), CheckCameraFrames, {}, Matte::background);
            return y + height + Px(16);
        }
        default: return y;
        }
    }

    int ReviewRows(int x, int y, int w) {
        Add(Art::tableHead, Box(x, y, w, Px(36)));
        y += Px(36);
        for (auto& field : settings) if (field.current != field.draft) {
            const int valueWidth = w*24/100-Px(8);
            const int h = std::max({Px(41), ParagraphHeight(measure_, theme.body, field.Qualified(), w*52/100-Px(18))+Px(11),
                ParagraphHeight(measure_, theme.body, field.Display(field.current), valueWidth)+Px(11),
                ParagraphHeight(measure_, theme.body, field.Display(field.draft), valueWidth)+Px(11)});
            Add(Art::difference, Box(x, y, w, h), L"", &field);
            y += h;
        }
        return y;
    }

    int Paragraphs(const std::wstring& value, int x, int y, int w) {
        std::wstring_view remaining(value);
        while (!remaining.empty()) {
            const size_t separator = remaining.find(L"\n\n");
            const std::wstring_view part = remaining.substr(0, separator);
            const int h = ParagraphHeight(measure_, theme.body, part, w) + Px(3);
            Add(Art::paragraph, Box(x, y, w, h), std::wstring(part));
            y += h + Px(9);
            if (separator == std::wstring_view::npos) break;
            remaining.remove_prefix(separator+2);
        }
        return y;
    }
private:
    Panel& panel_;
    HDC measure_;
};

bool CanApplyProfile(const model::Profile& profile) {
    if (demo) return true;
    if (Writing()) return false;
    const auto pairs = Split(profile.values);
    for (size_t i = 0; i < pairs.size(); i += 2) {
        const auto& field = Field(pairs[i]);
        if (field.current == pairs[i + 1]) continue;
        if (!field.Editable()) return false;
        if (pairs[i] == L"refresh" && !devices::Listed(devices::Value(writeSnapshot, L"refreshChoices"), pairs[i + 1]))
            return false;
    }
    return true;
}

void ApplyProfile(const model::Profile& profile) {
    if (!CanApplyProfile(profile)) return;
    for (Setting* field : profileFields) field->draft = field->current;
    profileFields.clear();
    const auto pairs = Split(profile.values);
    for (size_t i = 0; i < pairs.size(); i += 2) {
        Setting& field = Field(pairs[i]);
        field.draftBase = field.current;
        field.draftScope = field.Scope();
        field.draft = pairs[i+1];
        if (field.draft != field.current) profileFields.push_back(&field);
    }
    selectedProfile = profile.key;
    statusText = tr(L"方案已填入草稿");
    statusTone = Tone::neutral;
    RenderPage();
    QueueAutoApply();
    for (const auto& control : CurrentPage().controls)
        if (control->style == Style::profile && control->label == tr(profile.label)) {
            SetFocus(control->handle);
            break;
        }
}

void ToggleManual() {
    manual = !manual;
    if (manual) {
        constexpr const wchar_t* view[] = {L"", L"quick-details", L"profile-details"};
        folds[std::wstring(view[mode]) + L":category-" + std::to_wstring(category)] = true;
    }
    RenderPage();
}

void UpdatePanelValues(Panel& panel, const Setting* only) {
    building = true;
    for (const auto& control : panel.controls) {
        if (only && control->editor != only && control->option != only && control->slider != only) continue;
        if (control->slider) {
            const Setting& field = *control->slider;
            int position = devices::IntValue(field.draft);
            if (control->sliderPart) {
                devices::ChargeWindow limits;
                position = devices::ChargeWindow::ParseReadback(field.draft, limits) ?
                    (control->sliderPart == 1 ? limits.start : limits.stop) : -1;
            }
            const int minimum = control->sliderPart ? 0 : field.def->min;
            const int maximum = control->sliderPart ? 100 : field.def->max;
            const bool valid = position >= minimum && position <= maximum;
            const bool validityChanged = std::exchange(control->sliderHasValue, valid) != valid;
            EnableWindow(control->handle, valid && field.Editable() && !Writing());
            // Redrawing also updates the common control's thumb rectangle and hit testing.
            const bool moved = valid && SendMessageW(control->handle, TBM_GETPOS, 0, 0) != position;
            if (moved) SendMessageW(control->handle, TBM_SETPOS, TRUE, position);
            if (moved || validityChanged) InvalidateRect(control->handle, nullptr, FALSE);
        }
        if (control->editor && !demo) EnableWindow(control->handle, control->editor->Editable() && !Writing());
        if (control->editor && control->label != control->editor->draft) {
            control->label = control->editor->draft;
            SetWindowTextW(control->handle, control->label.c_str());
        } else if (control->option) {
            const Setting& field = *control->option;
            if (!demo) {
                const bool editable = field.Editable() && field.choices.size() > 2;
                const auto style = editable ? Style::option : Style::value;
                if (control->style != style) {
                    control->style = style;
                    InvalidateRect(control->handle, nullptr, FALSE);
                }
                EnableWindow(control->handle, editable && !Writing());
            }
            std::wstring value = field.Display(field.draft);
            if (control->label != value) {
                control->label = std::move(value);
                SetWindowTextW(control->handle, (std::wstring(tr(field.def->label)) + L"：" + control->label).c_str());
            }
        }
    }
    building = false;
}

void InvalidateValue(Panel& panel, const Setting& field) {
    for (const Drawing& row : panel.art) {
        if ((row.art != Art::row && row.art != Art::chargeValue) || row.setting != &field) continue;
        RECT rect = row.box;
        OffsetRect(&rect, 0, -panel.scroll);
        InvalidateRect(panel.handle, &rect, FALSE);
    }
}

void ShowPage(HWND next) {
    const HWND previous = std::exchange(shownPage, next);
    constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW;
    struct Visibility { HWND handle; UINT show; };
    std::array<Visibility, navigation.size()+2> updates{};
    int count = 0;
    updates[count++] = {next, SWP_SHOWWINDOW};
    if (previous && previous != next) updates[count++] = {previous, SWP_HIDEWINDOW};
    const bool showNavigation = mode == 0;
    for (const auto* item : navigation) {
        const bool visible = (GetWindowLongPtrW(item->handle, GWL_STYLE) & WS_VISIBLE) != 0;
        if (visible != showNavigation)
            updates[count++] = {item->handle, static_cast<UINT>(showNavigation ? SWP_SHOWWINDOW : SWP_HIDEWINDOW)};
    }
    HDWP swap = BeginDeferWindowPos(count);
    for (int i = 0; swap && i < count; ++i)
        swap = DeferWindowPos(swap, updates[i].handle, nullptr, 0, 0, 0, 0, flags | updates[i].show);
    if (swap && EndDeferWindowPos(swap)) return;
    for (int i = 0; i < count; ++i)
        SetWindowPos(updates[i].handle, nullptr, 0, 0, 0, 0, flags | updates[i].show);
}

void RenderPage(bool force) {
    Panel& page = CurrentPage();
    const RECT client = Client(window);
    const int left = mode == 0 ? railPixels : 0;
    const int width = client.right - left;
    const int height = client.bottom - Px(Header+Footer);
    if (width <= Px(78) || height <= 0) return;
    if (!page.handle) page.handle = NewPanel(window, page);
    if (!page.handle) return;
    const bool resized = page.frameLeft != left || page.frameWidth != width || page.height != height;
    page.frameLeft = left;
    page.frameWidth = width;
    page.width = width - GetSystemMetricsForDpi(SM_CXVSCROLL, theme.dpi);
    page.height = height;
    if (resized) SetWindowPos(page.handle, nullptr, left, Px(Header), width, height,
                              SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
    const bool switching = shownPage != page.handle;
    const auto present = [&](bool redraw) {
        if (switching) ShowPage(page.handle);
        Refresh();
        if (redraw || switching || resized) {
            constexpr UINT flags = RDW_INVALIDATE | RDW_NOERASE | RDW_ALLCHILDREN | RDW_UPDATENOW;
            if (switching) {
                const RECT body = Box(0, Px(Header), client.right, height);
                RedrawWindow(window, &body, nullptr, flags);
            } else {
                RedrawWindow(page.handle, nullptr, nullptr, flags);
            }
        }
    };
    if (mode == 0 && !force && page.builtWidth == page.width && page.builtDpi == theme.dpi &&
        (category != 1 || page.builtForBattery == battery)) {
        if (resized) Scroll(page, page.scroll);
        UpdatePanelValues(page);
        present(false);
        return;
    }
    if (!page.view.empty()) scrollPositions[page.view] = page.scroll;
    if (mode == 0) page.view = L"group:" + std::to_wstring(category);
    else if (mode == 1) page.view = manual ? L"quick-details" : L"quick";
    else page.view = manual ? L"profile-details" : L"profiles";
    const int position = scrollPositions[page.view];
    building = true;
    Clear(page);
    HDC dc = GetDC(page.handle);
    PageBuilder ui(page, dc);
    const int x = Px(28);
    const int w = page.width - x * 2;
    auto corner = [&](const wchar_t* label, int y) {
        const int width = std::min(w/2, std::max(Px(96), TextWidth(dc, theme.strong, label)+Px(24)));
        const int height = std::max(Px(34), ParagraphHeight(dc, theme.strong, label, width-Px(8))+Px(6));
        Button(page, label, Style::plain, Box(x+w-width, y+Px(3), width, height), ToggleManual, {}, Matte::background);
        return w-width-Px(10);
    };
    int top = Px(23);
    if (mode == 0) {
        const auto& item = model::categories[category];
        const auto* hint = !demo && category == 4 ? tr(L"查看荣耀保存的选择、音频驱动预设和设备状态。") : tr(item.hint);
        top = ui.Category(category, x, ui.Title(tr(item.label), hint, x, top, w), w);
    } else if (manual) {
        const wchar_t* heading = mode == 1 ? tr(L"全部设置") : tr(L"手动设置");
        const int headingWidth = corner(mode == 1 ? tr(L"返回快捷面板") : tr(L"返回方案"), top);
        top = ui.Title(heading, tr(L"设置和方案共用一份草稿。"), x, top, headingWidth);
        for (int i = 0; i < static_cast<int>(std::size(model::categories)); ++i) {
            top = ui.Fold(L"category-" + std::to_wstring(i), tr(model::categories[i].label),
                          x, top, w, [&](int row) { return ui.Category(i, x, row, w); });
        }
    } else if (mode == 1) {
        const int headingWidth = corner(tr(L"全部设置"), top);
        top = ui.Title(tr(L"快捷面板"), tr(L"集中放置经常要调整的硬件设置。"), x, top, headingWidth);
        const int gap = Px(12);
        const int half = (w-gap)/2;
        if (half < Px(300)) {
            top = ui.Group({L"charge"}, x, top, w, tr(L"充电保护"));
            top = ui.Group({L"brightness", L"refresh"}, x, top, w, tr(L"显示"));
            top = ui.Group({L"keyboard", L"edges"}, x, top, w, tr(L"键盘与触控"));
            top = ui.Group({L"dcEpp", L"dcMax"}, x, top, w, tr(L"电池侧 CPU"));
        } else {
        const int right = x+half+gap;
        const int first = ui.Group({L"charge"}, x, top, half, tr(L"充电保护"));
        const int second = ui.Group({L"brightness", L"refresh"}, right, top, w-half-gap, tr(L"显示"));
        top = std::max(first, second);
        const int third = ui.Group({L"keyboard", L"edges"}, x, top, half, tr(L"键盘与触控"));
        const int fourth = ui.Group({L"dcEpp", L"dcMax"}, right, top, w-half-gap, tr(L"电池侧 CPU"));
        top = std::max(third, fourth);
        }
    } else {
        const int headingWidth = corner(tr(L"手动设置"), top);
        top = ui.Title(tr(L"方案工作台"), tr(L"选择一组设置，确认差异后再应用。"), x, top, headingWidth);
        const int gap = Px(10), stride = (w+gap)/3;
        int cardHeight = Px(78);
        for (const auto& profile : model::profiles) {
            cardHeight = std::max(cardHeight, ParagraphHeight(dc, theme.strong, tr(profile.label), stride-gap-Px(44)) +
                ParagraphHeight(dc, theme.smallText, tr(profile.hint), stride-gap-Px(24)) + Px(25));
        }
        for (size_t i = 0; i < std::size(model::profiles); ++i) {
            const auto& profile = model::profiles[i];
            const int left = x + stride * static_cast<int>(i);
            auto& card = Button(page, tr(profile.label), Style::profile, Box(left, top, stride-gap, cardHeight),
                [&profile] { ApplyProfile(profile); }, [&profile] { return selectedProfile == profile.key; }, Matte::background);
            card.secondary = tr(profile.hint);
            EnableWindow(card.handle, CanApplyProfile(profile));
            Button(page, std::wstring(tr(L"查看")) + tr(profile.label) + tr(L"的说明"), Style::help,
                   Box(left+stride-gap-Px(33), top+Px(6), Px(25), Px(25)),
                   [&profile] { OpenProfileHelp(profile); });
        }
        top += cardHeight+Px(20);
        ui.Add(Art::subheading, Box(x, top, w, Px(32)), tr(L"待应用差异"));
        top += Px(35);
        if (Changes()) top = ui.ReviewRows(x, top, w);
        else {
            ui.Add(Art::hint, Box(x, top, w, Px(31)), tr(L"选择一个方案或手动编辑，差异会出现在这里。"));
            top += Px(36);
        }
    }
    ReleaseDC(page.handle, dc);
    page.total = top + Px(12);
    page.builtWidth = page.width;
    page.builtDpi = theme.dpi;
    page.builtForBattery = battery;
    Scroll(page, position);
    building = false;
    UpdatePanelValues(page);
    present(true);
}

void Refresh(bool repaintPage) {
    if (!window || !undoButton) return;
    Panel& page = CurrentPage();
    const size_t count = Changes();
    if (applyButton) EnableWindow(applyButton->handle, count != 0 && !reader.joinable());
    EnableWindow(discardButton->handle, !Writing());
    EnableWindow(undoButton->handle, !reader.joinable());
    ShowWindow(discardButton->handle, count ? SW_SHOWNA : SW_HIDE);
    ShowWindow(undoButton->handle, !count && !(demo ? undoValues.empty() : undoChanges.empty()) ? SW_SHOWNA : SW_HIDE);
    RECT client = Client(window);
    RECT footer{0, client.bottom-Px(Footer), client.right, client.bottom};
    InvalidateRect(window, &footer, FALSE);
    if (!repaintPage) return;
    for (const auto& item : chrome) {
        if (item->style == Style::nav || item->style == Style::mode)
            InvalidateRect(item->handle, nullptr, FALSE);
    }
    if (page.handle) InvalidateRect(page.handle, nullptr, FALSE);
    for (const auto& control : page.controls) {
        if (control->style == Style::chip || control->style == Style::profile)
            InvalidateRect(control->handle, nullptr, FALSE);
    }
}

void SetReadback(Setting& field, std::wstring value) {
    const bool dirty = field.current != field.draft;
    field.current = std::move(value);
    if (!dirty) field.draft = field.current;
}

void ReadDevices(ReadReason reason, devices::Changes changes, devices::Values expected) {
    if (demo || !window) return;
    if (reader.joinable()) {
        if (reason == ReadReason::manual) manualReadAgain = true;
        if (reason == ReadReason::automatic) readAgain = true;
        if (reason == ReadReason::audio) audioReadAgain = true;
        if (reason == ReadReason::power) powerReadAgain = true;
        if (reason == ReadReason::display) displayReadAgain = true;
        if (reason == ReadReason::camera) cameraReadAgain = true;
        return;
    }
    readReason = reason;
    deviceRead = {};
    deviceRead.changes = std::move(changes);
    deviceRead.expected = std::move(expected);
    deviceRead.system = reason != ReadReason::audio && reason != ReadReason::power &&
        reason != ReadReason::display && reason != ReadReason::camera;
    deviceRead.camera = reason == ReadReason::camera;
    deviceRead.power = deviceRead.system || reason == ReadReason::power;
    deviceRead.display = deviceRead.system || reason == ReadReason::display;
    deviceRead.audio = reason == ReadReason::manual || reason == ReadReason::audio ||
        std::any_of(deviceRead.changes.begin(), deviceRead.changes.end(), [](const auto& change) {
            const auto backend = devices::Writer(change.key);
            return backend == devices::Backend::apo || backend == devices::Backend::mute ||
                   backend == devices::Backend::dts || backend == devices::Backend::realtekEffects;
        });
    deviceRead.revision = brightnessRevision;
    if (deviceRead.system) deviceRead.replayTouchpad = std::exchange(replayTouchpad, false);
    reader = std::thread([target = window] {
        const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(apartment)) {
            if (!deviceRead.changes.empty()) deviceRead.result = devices::ApplySettings(deviceRead.changes, deviceRead.expected);
            if (deviceRead.audio) devices::ReadAudio(deviceRead.values);
            if (deviceRead.system) {
                devices::Brightness monitor;
                if (monitor.Connect()) deviceRead.brightness = monitor.Read();
                devices::ReadHonorFirmware(deviceRead.values);
                devices::IgclFrequencyReader().Read(deviceRead.values);
            }
        }
        if (deviceRead.display) {
            devices::ReadDisplay(deviceRead.values);
            if (devices::panelLut::SupportsNativePresets(devices::Value(deviceRead.values, L"displayId")))
                deviceRead.values[L"hdrApl"] = devices::HdrAplActive() ? L"on" : L"off";
            devices::ReadSavedDisplayChoices(deviceRead.values);
        }
        if (deviceRead.camera) devices::ReadCameraPreferences(deviceRead.values);
        if (deviceRead.system) {
            devices::ReadPeripherals(deviceRead.values);
            const bool enabledTouchpad = deviceRead.result == devices::WriteResult::verified &&
                std::any_of(deviceRead.changes.begin(), deviceRead.changes.end(), [](const auto& change) {
                    return change.key == L"touchpad" && change.after == L"on";
                });
            if (deviceRead.replayTouchpad || enabledTouchpad) {
                devices::WriteLock lock(devices::settingsApplyMutex);
                deviceRead.replayFailed = !lock.Locked() || !devices::ReapplyTouchpadPreferences(deviceRead.values);
            }
        }
        if (deviceRead.system && devices::IsCharacterizedHonor())
            deviceRead.values[L"fanBoost"] = devices::FanBoostActive() ? L"on" : L"off";
        if (deviceRead.power) {
            devices::ReadPower(deviceRead.values);
            devices::ReadFactoryScene(deviceRead.values);
        }
        if (SUCCEEDED(apartment)) CoUninitialize();
        PostMessageW(target, DeviceReadMessage, 0, 0);
    });
    if (reason == ReadReason::manual || Writing()) {
        const bool hasPreferences = std::any_of(deviceRead.changes.begin(), deviceRead.changes.end(), [](const auto& change) {
            return devices::FindTouchpadPreference(change.key) != nullptr;
        });
        statusText = Writing() ? tr(hasPreferences ? L"正在应用设置" : L"正在写入并回读设置") :
                                 tr(L"正在读取设备状态");
        statusTone = Tone::neutral;
    }
    UpdatePanelValues(CurrentPage());
    Refresh();
}

void DeviceReadComplete() {
    if (!reader.joinable()) return;
    reader.join();
    auto& brightness = Field(L"brightness");
    if (deviceRead.system && (brightnessRevision == deviceRead.revision ||
        (!deviceRead.changes.empty() && deviceRead.brightness >= 0))) {
        SetReadback(brightness, deviceRead.brightness < 0 ? L"" : std::to_wstring(deviceRead.brightness));
    }
    if (deviceRead.power) for (const auto* key : {L"planId", L"planChoices", L"planLabels", L"factorySceneRaw", L"factorySceneSource"})
        writeSnapshot[key] = devices::Value(deviceRead.values, key);
    if (deviceRead.system) for (const auto* key : {L"gpuCanControl", L"gpuMin", L"gpuMax", L"cameraDeviceId", L"screenTouchId", L"touchpadPreferenceDevice", L"firmwarePl1", L"firmwarePl2", L"packagePowerSource", L"packageLimitRestriction"})
        writeSnapshot[key] = devices::Value(deviceRead.values, key);
    if (deviceRead.display) for (const auto* key : {
            L"displayId", L"displaySdr", L"hdrRestriction", L"panelPresetsSupported", L"refreshChoices", L"iccChoices", L"iccScope", L"iccAdmin", L"iccVerified",
            L"grayReadingOwned", L"gamutCanSet", L"gamutChoices", L"panelEye", L"panelCurveCanSet", L"panelTintCanSet", L"panelTintExact", L"panelReadingAuto", L"panelReadingCanSet", L"panelDimmingCanSet"})
        writeSnapshot[key] = devices::Value(deviceRead.values, key);
    if (deviceRead.audio) for (const auto* key : {L"audioOutputId", L"analogHeadset", L"speakerApoCanSet", L"dtsCanControl", L"micSceneId",
            L"callNoiseId", L"headphoneCanSet", L"headphoneHistenRaw", L"headphoneOperatingMode"})
        writeSnapshot[key] = devices::Value(deviceRead.values, key);
    for (auto& field : settings) {
        if (&field == &brightness) continue;
        const std::wstring_view key(field.def->key);
        if ((deviceRead.display && (key == L"icc" || key == L"refresh" || key == L"gamut")) ||
            (deviceRead.power && key == L"plan")) {
            const auto available = devices::Value(writeSnapshot, std::wstring(key) + L"Choices");
            const auto labels = key == L"plan" ? devices::Value(writeSnapshot, L"planLabels") : L"";
            size_t labelStart = 0;
            field.choices.clear();
            for (size_t begin = 0; begin < available.size();) {
                const auto end = available.find(L'\n', begin);
                if (end == available.npos) break;
                const auto choice = available.substr(begin, end - begin);
                field.choices.push_back(choice);
                std::wstring caption = key == L"refresh" ? choice + L" Hz" : choice;
                if (key == L"gamut") {
                    constexpr std::pair<std::wstring_view, const wchar_t*> gamutLabels[]{
                        {L"Native gamut", L"原生色域"},
                        {L"Photo P3-D65", L"摄影 P3-D65"},
                        {L"Cinema P3-D65", L"影院 P3-D65"},
                        {L"Cinema P3-DCI", L"影院 P3-DCI"},
                        {L"Graphic design P3-D50", L"平面设计 P3-D50"},
                        {L"Photographic printing Adobe RGB-D65", L"照片印刷 Adobe RGB-D65"},
                        {L"Game enhancement", L"游戏增强"},
                    };
                    for (const auto& [name, label] : gamutLabels) if (choice == name) {
                        caption = label;
                        break;
                    }
                }
                if (key == L"plan") {
                    const auto labelEnd = labels.find(L'\n', labelStart);
                    if (labelEnd != labels.npos) {
                        caption = labels.substr(labelStart, labelEnd - labelStart);
                        labelStart = labelEnd + 1;
                    }
                }
                field.choices.push_back(std::move(caption));
                begin = end + 1;
            }
        }
        if (deviceRead.power && key == L"factoryScene") {
            const int source = devices::IntValue(devices::Value(writeSnapshot, L"factorySceneSource"));
            field.choices = {L"custom", L"自定义组合"};
            constexpr const wchar_t* labels[]{
                L"节能／均衡", L"高性能", L"节能 · 轻载", L"节能 · 中载", L"节能 · 高负载",
                L"均衡 · 轻载", L"均衡 · 中载", L"均衡 · 高负载", L"高性能"};
            for (size_t i = 0; i < std::size(devices::factorySceneProfiles); ++i) {
                const auto& profile = devices::factorySceneProfiles[i];
                if (profile.source != source) continue;
                field.choices.emplace_back(profile.id);
                field.choices.emplace_back(labels[i]);
            }
        }
        if (IsAudioSnapshotField(*field.def) ? deviceRead.audio : IsDisplaySnapshotField(key) ? deviceRead.display :
            key == L"plan" || key == L"factoryScene" || devices::FindPowerIndex(key) ? deviceRead.power :
            devices::IsCameraPreference(key) ? deviceRead.camera || deviceRead.system : deviceRead.system)
            SetReadback(field, devices::Value(deviceRead.values, field.def->key));
    }
    if (deviceRead.system) {
        if (Field(L"fanBoost").current == L"on") SetTimer(window, FanBoostTimer, devices::fanBoostDuration + 250, nullptr);
        else KillTimer(window, FanBoostTimer);
    }
    if (deviceRead.changes.empty()) {
        if (!Changes() && (readReason == ReadReason::manual || statusText == tr(L"正在读取设备状态"))) {
            statusText = tr(L"设备状态已读取");
            statusTone = Tone::neutral;
        }
    } else {
        const auto result = deviceRead.result;
        const bool verified = result == devices::WriteResult::verified &&
            std::all_of(deviceRead.changes.begin(), deviceRead.changes.end(), [](const auto& change) {
                if (devices::EditScope(change.key, deviceRead.expected) != Field(change.key).Scope()) return false;
                const auto& current = Field(change.key).current;
                if (change.key == L"panelEyeStrength" && current == L"253") {
                    const int target = devices::IntValue(change.after);
                    if (target >= 249 && target <= 257) return true;
                }
                return current == change.after;
            });
        const bool hasPreferences = std::any_of(deviceRead.changes.begin(), deviceRead.changes.end(), [](const auto& change) {
            return devices::FindTouchpadPreference(change.key) != nullptr;
        });
        if (verified) {
            undoChanges.clear();
            if (readReason != ReadReason::undo) {
                undoSnapshot = writeSnapshot;
                for (const auto& change : deviceRead.changes) {
                    if (change.key == L"factoryScene")
                        undoSnapshot[L"factorySceneUndo"] = devices::Value(deviceRead.expected, L"factorySceneRaw");
                    if (devices::panelLut::TintIndex(change.key) >= 0 ||
                        (change.key == L"panelTemperature" && change.before == L"custom"))
                        undoSnapshot[L"panelRestoreCurve"] = devices::Value(deviceRead.expected, L"panelTintExact");
                    if (devices::IsHeadphoneControl(change.key)) {
                        undoSnapshot[L"headphoneRestoreHisten"] = devices::Value(deviceRead.expected, L"headphoneHistenRaw");
                        undoSnapshot[L"headphoneRestoreDts"] = devices::Value(deviceRead.expected, L"headphoneOperatingMode");
                    }
                    if (!devices::FindTouchpadPreference(change.key) || !change.before.empty())
                        undoChanges.push_back({change.key, Field(change.key).current, change.before});
                }
            }
            profileFields.clear();
            selectedProfile.clear();
        }
        for (const auto& change : deviceRead.changes) {
            auto& field = Field(change.key);
            field.draft = field.current;
        }
        if (hasPreferences) statusText = tr(verified ? L"触控板选择已发送并保存" : L"应用失败，请核对保存值和设备状态");
        else if (verified) statusText = readReason == ReadReason::undo ? tr(L"上次操作已撤销并读回") :
            tr(L"已应用并读回 ") + std::to_wstring(deviceRead.changes.size()) + tr(L" 项");
        else if (result == devices::WriteResult::cameraInUse) statusText = tr(L"摄像头被占用，Windows 拒绝关闭");
        else if (result == devices::WriteResult::failedRestored) statusText = tr(L"写入未验证，已回读确认恢复原值");
        else if (result == devices::WriteResult::conflict) statusText = tr(L"写入前检查未通过，请核对当前状态");
        else statusText = tr(L"结果无法确认，请查看当前回读");
        statusTone = verified ? Tone::success : Tone::error;
    }
    if (deviceRead.replayFailed) {
        statusText = tr(L"未能重新下发触控板设置");
        statusTone = Tone::error;
    }
    UpdatePanelValues(CurrentPage());
    if (mode == 2 && !manual) RenderPage();
    else Refresh();
    if (dialog && reviewDialog) LayoutDialog();
    if (std::exchange(closeAfterRead, false)) {
        autoApplyAfterRead = false;
        if (Changes()) Complete(false);
        DestroyWindow(window);
        return;
    }
    if (std::exchange(autoApplyAfterRead, false) && Changes()) QueueAutoApply();
    else if (std::exchange(manualReadAgain, false)) {
        readAgain = audioReadAgain = powerReadAgain = displayReadAgain = cameraReadAgain = false;
        ReadDevices(ReadReason::manual);
    } else if (std::exchange(readAgain, false)) ReadDevices();
    else if (std::exchange(powerReadAgain, false)) ReadDevices(ReadReason::power);
    else if (std::exchange(displayReadAgain, false)) ReadDevices(ReadReason::display);
    else if (std::exchange(audioReadAgain, false)) ReadDevices(ReadReason::audio);
    else if (std::exchange(cameraReadAgain, false)) ReadDevices(ReadReason::camera);
}

void UpdateBrightness(unsigned percent) {
    auto& field = Field(L"brightness");
    if (percent > 100 || field.current.empty()) return;
    const std::wstring value = std::to_wstring(percent);
    if (value == field.current) return;
    ++brightnessRevision;
    const bool draftOpen = field.current != field.draft;
    const bool writePending = reader.joinable() && (readReason == ReadReason::apply || readReason == ReadReason::undo);
    SetReadback(field, value);
    Panel& panel = CurrentPage();
    UpdatePanelValues(panel, &field);
    InvalidateValue(panel, field);
    if (!writePending && std::any_of(undoChanges.begin(), undoChanges.end(), [](const auto& c) { return c.key == L"brightness"; })) {
        undoChanges.clear();
        Refresh();
    }
    if (draftOpen) {
        if (!writePending && !Changes()) {
            statusText = tr(L"设备状态已读取");
            statusTone = Tone::neutral;
        }
        if (mode == 2 && !manual) RenderPage();
        else Refresh();
        if (dialog && reviewDialog) LayoutDialog();
    }
}

void DevicePowerEvent(WPARAM event, LPARAM parameter) {
    if (demo) return;
    if (event == PBT_APMRESUMEAUTOMATIC) {
#ifdef HONOR_INSTALLED_EDITION
        replayTouchpad = !background::Ready();
#else
        replayTouchpad = true;
#endif
        ReadDevices();
        return;
    }
    if (event != PBT_POWERSETTINGCHANGE || !parameter) return;
    const auto& notice = *reinterpret_cast<const POWERBROADCAST_SETTING*>(parameter);
    if (notice.PowerSetting == devices::brightnessNotice && !brightnessWatchActive &&
        notice.DataLength == sizeof(DWORD)) {
        DWORD percent{};
        std::memcpy(&percent, notice.Data, sizeof(percent));
        UpdateBrightness(percent);
    } else if (notice.PowerSetting == devices::sessionDisplayNotice && notice.DataLength == sizeof(DWORD)) {
        DWORD state{};
        std::memcpy(&state, notice.Data, sizeof(state));
        if (state == 1) SetTimer(window, DisplayWakeTimer, 350, nullptr);
        else KillTimer(window, DisplayWakeTimer);
    } else if (notice.PowerSetting == devices::planNotice || notice.PowerSetting == devices::sourceNotice) {
        ReadDevices();
        if (notice.PowerSetting == devices::sourceNotice) SetTimer(window, DisplayWakeTimer, 500, nullptr);
    }
}

const wchar_t* BadgeLabel() { return demo ? tr(L"界面演示") : tr(L"实机状态"); }

void LayoutChrome() {
    if (!undoButton) return;
    const RECT r = Client(window);
    if (r.right <= Px(300) || r.bottom <= Px(260)) return;
    HDC dc = GetDC(window);
    const auto fit = [&](const Control& button, int minimum) {
        return std::max(Px(minimum), TextWidth(dc, theme.strong, button.label)+Px(24));
    };
    int edge = r.right-Px(21);
    const int readWidth = fit(*readButton, 90), toastWidth = fit(*toastButton, 94);
    Place(*readButton, Box(edge-readWidth, Px(18), readWidth, Px(32)));
    edge -= readWidth+Px(7);
    Place(*toastButton, Box(edge-toastWidth, Px(18), toastWidth, Px(32)));
    edge -= toastWidth+Px(10);
    const int badgeWidth = std::max(Px(73), TextWidth(dc, theme.smallText, BadgeLabel())+Px(20));
    modeBadge = Box(edge-badgeWidth, Px(20), badgeWidth, Px(28));
    int x = Px(18);
    for (size_t i = 0; i < modes.size(); ++i) {
        const int width = fit(*modes[i], 104);
        Place(*modes[i], Box(x, Px(68), width, Px(31)));
        x += width+Px(6);
    }
    const int languageWidth = fit(*languageButton, 76);
    const int languageLeft = r.right-Px(21)-languageWidth;
    Place(*languageButton, Box(languageLeft, Px(68), languageWidth, Px(31)));
    const int themeWidth = std::min(fit(*themeButton, 125), std::max(Px(90), languageLeft-x-Px(7)));
    Place(*themeButton, Box(languageLeft-Px(7)-themeWidth, Px(68), themeWidth, Px(31)));
    railPixels = Px(RailWidth);
    for (const auto* nav : navigation)
        railPixels = std::max(railPixels, std::min(Px(250), TextWidth(dc, theme.strong, nav->label)+Px(70)));
    int y = Px(Header+12);
    for (size_t i = 0; i < navigation.size(); ++i) {
        const int width = railPixels - Px(22);
        const int height = std::max(Px(36), ParagraphHeight(dc, theme.strong, navigation[i]->label, width-Px(44))+Px(7));
        Place(*navigation[i], Box(Px(11), y, width, height), false);
        y += height+Px(3);
    }
    const int buttonY = r.bottom-Px(50);
    const int secondary = std::max(fit(*discardButton, 108), fit(*undoButton, 108));
    int applyLeft = r.right-Px(22);
    if (applyButton) {
        const int applyWidth = fit(*applyButton, 132);
        applyLeft -= applyWidth;
        Place(*applyButton, Box(applyLeft, buttonY, applyWidth, Px(34)));
    }
    statusRight = applyLeft-Px(17)-secondary;
    Place(*discardButton, Box(statusRight+Px(8), buttonY, secondary, Px(34)));
    Place(*undoButton, discardButton->box);
    ReleaseDC(window, dc);
    RenderPage();
    InvalidateRect(window, nullptr, FALSE);
}

void RefreshTheme() {
    bool nextDark{}, nextContrast{};
    const auto next = appTheme::Resolve(themePreference, nextDark, nextContrast);
    if (editBrush && nextDark == darkApp && nextContrast == highContrast &&
        std::memcmp(&next, &palette, sizeof(palette)) == 0) return;
    darkApp = nextDark;
    highContrast = nextContrast;
    palette = next;
    if (editBrush) DeleteObject(editBrush);
    editBrush = CreateSolidBrush(input);
    appTheme::Frame(window, palette, darkApp, highContrast);
    appTheme::Frame(dialog, palette, darkApp, highContrast);
    if (dialog) RedrawWindow(dialog, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    if (window) RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

std::wstring ThemeLabel() {
    return std::wstring(tr(L"主题")) + L" · " + tr(themeChoices[static_cast<size_t>(themePreference)]);
}

UINT TrackChromeMenu(HMENU menu, const Control& anchor) {
    RECT button{};
    GetWindowRect(anchor.handle, &button);
    const UINT align = RightToLeft() ? TPM_LEFTALIGN | TPM_LAYOUTRTL : TPM_RIGHTALIGN;
    return TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | align,
        RightToLeft() ? button.left : button.right, button.bottom, window, nullptr);
}

void ChooseTheme() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    for (size_t i = 0; i < std::size(themeChoices); ++i) {
        AppendMenuW(menu, MF_STRING | (i == static_cast<size_t>(themePreference) ? MF_CHECKED : 0),
                    i+1, tr(themeChoices[i]));
    }
    const UINT command = TrackChromeMenu(menu, *themeButton);
    DestroyMenu(menu);
    if (command == 0 || command > std::size(themeChoices)) return;
    themePreference = static_cast<appTheme::Preference>(command-1);
    appTheme::SavePreference(themePreference);
    themeButton->label = ThemeLabel();
    SetWindowTextW(themeButton->handle, themeButton->label.c_str());
    RefreshTheme();
    LayoutChrome();
}

void RefreshLanguage() {
    if (!window || !languageButton || building) return;
    const size_t next = ResolveUiLanguage(useLanguageOverride);
    if (next == uiLanguage) return;
    if (dialog) {
        refreshLanguageAfterDialog = true;
        return;
    }
    const bool visible = IsWindowVisible(window);
    const bool languageFocused = GetFocus() == languageButton->handle;
    if (visible) SendMessageW(window, WM_SETREDRAW, FALSE, 0);
    building = true;
    const auto resetPage = [](Panel& page) {
        if (!page.handle) return;
        if (!page.view.empty()) scrollPositions[page.view] = page.scroll;
        Clear(page);
        DestroyWindow(page.handle);
        page = Panel{};
    };
    for (auto& page : groupedPages) resetPage(page);
    resetPage(secondaryPage);
    shownPage = nullptr;
    for (const auto& control : chrome) DestroyWindow(control->handle);
    chrome.clear();
    applyButton = undoButton = nullptr;
    toast.Dismiss();
    uiLanguage = next;
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    const auto direction = static_cast<LONG_PTR>(WS_EX_LAYOUTRTL | WS_EX_RTLREADING);
    const auto nextStyle = (style & ~direction) | UiDirection();
    if (nextStyle != style) {
        SetWindowLongPtrW(window, GWL_EXSTYLE, nextStyle);
        SetWindowPos(window, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    theme.Reset(theme.dpi);
    editFont = theme.body;
    SetWindowTextW(window, tr(L"HONOR 硬件控制"));
    if (readyEvent) SetPropW(window, L"HonorUi.Locale", reinterpret_cast<HANDLE>(uiLanguage+1));
    statusText = demo ? tr(L"示例当前值已读回") : tr(L"设备状态已读取");
    statusTone = Tone::neutral;
    building = false;
    CreateChrome();
    LayoutChrome();
    if (visible) SendMessageW(window, WM_SETREDRAW, TRUE, 0);
    if (languageFocused) SetFocus(languageButton->handle);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_NOERASE | RDW_ALLCHILDREN);
}

void ChooseLanguage() {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, 1, tr(L"跟随系统"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < std::size(uiLanguages); ++i) AppendMenuW(menu, MF_STRING, i+2, uiLanguages[i].name);
    CheckMenuRadioItem(menu, 1, static_cast<UINT>(std::size(uiLanguages)+1),
                       static_cast<UINT>(ReadLanguagePreference()+2), MF_BYCOMMAND);
    const UINT command = TrackChromeMenu(menu, *languageButton);
    DestroyMenu(menu);
    if (command < 1 || command > std::size(uiLanguages)+1) return;
    if (!SaveLanguagePreference(static_cast<int>(command)-2)) {
        statusText = tr(L"无法保存语言设置");
        statusTone = Tone::error;
        Refresh(false);
        return;
    }
    useLanguageOverride = false;
    RefreshLanguage();
    statusText = tr(L"语言设置已保存");
    statusTone = Tone::success;
    Refresh(false);
    if (const UINT message = UiLanguageChangedMessage()) PostMessageW(HWND_BROADCAST, message, 0, 0);
}

void SelectView(int next) {
    if (mode == next) return;
    mode = next;
    manual = false;
    LayoutChrome();
    SetFocus(modes[mode]->handle);
    if (mode == 0 && category == 4) ReadDevices(ReadReason::audio);
}

void SelectCategory(int next) {
    category = next;
    RenderPage();
    if (!readyEvent) SetFocus(navigation[category]->handle);
    if (category == 4) ReadDevices(ReadReason::audio);
    if (category == 1) ReadDevices(ReadReason::power);
    if (category == 2) ReadDevices(ReadReason::display);
}

void PaintChrome(HDC dc, const RECT& r, const RECT& clip) {
    Fill(dc, clip, surface);
    Round(dc, Box(Px(20), Px(16), Px(37), Px(37)), Px(10), accent, accent);
    DrawIcon(dc, Icon::sliders, Px(28), Px(24), Px(21), palette.onAccent);
    const int titleWidth = std::max(Px(120), static_cast<int>(modeBadge.left)-Px(86));
    const HFONT titleFont = TextWidth(dc, theme.title, tr(L"硬件控制")) > titleWidth ? theme.strong : theme.title;
    WrappedText(dc, titleFont, tr(L"硬件控制"), Box(Px(69), Px(8), titleWidth, Px(34)), ink);
    Text(dc, theme.smallText, L"HONOR MRB-XXX", Box(Px(70), Px(43), Px(157), Px(17)), muted);
    RECT badge = modeBadge;
    Round(dc, badge, Px(12), rail, rail);
    Text(dc, theme.smallText, BadgeLabel(), badge, accentDark, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    Fill(dc, {0, Px(60), r.right, Px(61)}, divider);
    Fill(dc, {0, Px(Header)-1, r.right, Px(Header)}, line);
    if (mode == 0) {
        Fill(dc, {0, Px(Header), railPixels, r.bottom-Px(Footer)}, rail);
        Fill(dc, {railPixels-1, Px(Header), railPixels, r.bottom-Px(Footer)}, line);
    } else {
        Fill(dc, {0, Px(Header), r.right, r.bottom-Px(Footer)}, background);
    }
    const int bottom = r.bottom-Px(Footer);
    Fill(dc, {0, bottom, r.right, bottom+1}, line);
    const int count = static_cast<int>(Changes());
    const COLORREF tone = statusTone == Tone::error ? bad : statusTone == Tone::success ? good : muted;
    const COLORREF dotColor = count ? accent : tone;
    Round(dc, Box(Px(21), bottom+Px(30), Px(8), Px(8)), Px(4), dotColor, dotColor);
    std::wstring summary = count ? std::to_wstring(count) + tr(L" 项待应用  ·  ") + statusText : statusText;
    WrappedText(dc, theme.body, summary, {Px(38), bottom+Px(4), statusRight-Px(4), r.bottom-Px(4)}, tone);
}

void Discard() {
    CancelAutoApply();
    autoApplyAfterRead = false;
    for (auto& field : settings) field.draft = field.current;
    profileFields.clear();
    selectedProfile.clear();
    statusText = tr(L"已放弃草稿");
    statusTone = Tone::neutral;
    RenderPage();
}

void Undo() {
    if (!demo) {
        if (!undoChanges.empty()) ReadDevices(ReadReason::undo, undoChanges, undoSnapshot);
        return;
    }
    for (auto& [setting, value] : undoValues) setting->current = setting->draft = value;
    undoValues.clear();
    statusText = tr(L"上次操作已撤销并读回");
    statusTone = Tone::success;
    RenderPage();
}

void Complete(bool tryOnly) {
    if (!demo) {
        if (reader.joinable()) return;
        if (!CheckDraft()) {
            if (dialog) CloseDialog();
            return;
        }
        devices::Changes changes;
        for (auto& field : settings) {
            if (field.current == field.draft) continue;
            if (field.def->min >= 0) field.draft = std::to_wstring(devices::IntValue(field.draft));
            if (field.current != field.draft) changes.push_back({field.def->key, field.current, field.draft});
        }
        if (!changes.empty()) ReadDevices(ReadReason::apply, std::move(changes), writeSnapshot);
        else {
            UpdatePanelValues(CurrentPage());
            Refresh();
        }
        if (dialog) CloseDialog();
        return;
    }
    const bool failure = reviewDialog && failToggle && failToggle->checked && failToggle->checked();
    if (failure || tryOnly) {
        statusText = failure ? tr(L"模拟回读不一致，已恢复原值，草稿可重试。") : tr(L"已试改、回读并恢复原值");
        statusTone = failure ? Tone::error : Tone::success;
    } else {
        undoValues.clear();
        for (auto& field : settings) if (field.current != field.draft) {
            undoValues[&field] = field.current;
            field.current = field.draft;
        }
        statusText = tr(L"已应用并读回 ") + std::to_wstring(undoValues.size()) + tr(L" 项");
        statusTone = Tone::success;
        selectedProfile.clear();
        profileFields.clear();
    }
    if (dialog) CloseDialog();
    RenderPage();
}

bool CheckDraft() {
    auto invalid = [](std::wstring label, std::wstring message) {
        statusText = std::move(label) + std::move(message);
        statusTone = Tone::error;
        Refresh();
        return false;
    };
    for (const auto& field : settings) if (field.current != field.draft) {
        if (!demo && (!field.Editable() || field.draftScope != field.Scope() || field.draftBase != field.current))
            return invalid(field.Qualified(), tr(L"的设备或计划已变化，请重新选择。"));
        if (field.def->min < 0) continue;
        const std::wstring& value = field.draft;
        if (value.empty() || value.size() > 4 || value.find_first_not_of(L"0123456789") != std::wstring::npos)
            return invalid(field.Qualified(), tr(L"需要填写有效整数。"));
        const int number = std::stoi(value);
        if (number < field.def->min || number > field.def->max)
            return invalid(field.Qualified(), tr(L"超出允许范围。"));
    }
    if (!demo) {
        const auto changed = [](const wchar_t* key) { const auto& field = Field(key); return field.current != field.draft; };
        const bool modeChange = changed(L"refresh") || changed(L"hdr") || changed(L"icc");
        if ((changed(L"appearance") && (modeChange || changed(L"gamut"))) ||
            (changed(L"gamut") && (modeChange || changed(L"grayReading"))) ||
            ((changed(L"panelEye") || changed(L"panelEyeStrength") || changed(L"panelTemperature") ||
              changed(L"panelReading") || changed(L"panelTintRed") || changed(L"panelTintGreen") ||
              changed(L"panelTintBlue")) &&
             (modeChange || changed(L"appearance") || changed(L"gamut") || changed(L"grayReading"))) ||
            (changed(L"icc") && changed(L"hdr")))
            return invalid(L"", tr(L"请分开应用显示模式和色彩调整。"));
        if ((changed(L"plan") && changed(L"turboState")) ||
            ((changed(L"plan") || changed(L"turboState")) && std::any_of(settings.begin(), settings.end(), [](const auto& field) {
                return field.current != field.draft && devices::Writer(field.def->key) == devices::Backend::power;
            }))) return invalid(L"", tr(L"请先应用电源计划，再修改计划中的设置。"));
    }
    constexpr std::array<std::pair<std::wstring_view, std::wstring_view>, 4> limits{{
        {L"Min", L"Max"}, {L"ParkMin", L"ParkMax"}, {L"Min1", L"Max1"}, {L"ParkMin1", L"ParkMax1"}
    }};
    for (const wchar_t* power : {L"ac", L"dc"}) for (const auto& [low, high] : limits) {
        const Setting& first = Field(std::wstring(power) + std::wstring(low));
        const Setting& last = Field(std::wstring(power) + std::wstring(high));
        if (first.current == first.draft && last.current == last.draft) continue;
        const int a = devices::IntValue(first.draft), b = devices::IntValue(last.draft);
        if (a < 0 || b < 0 || a > b)
            return invalid(first.Qualified(), tr(L"须小于或等于对应上限。"));
    }
    const auto& pl1 = Field(L"firmwarePl1");
    const auto& pl2 = Field(L"firmwarePl2");
    if (pl1.current != pl1.draft || pl2.current != pl2.draft) {
        const auto sustained = devices::IntValue(pl1.draft);
        const auto burst = devices::IntValue(pl2.draft);
        if (sustained >= 0 && burst >= 0 && sustained > burst)
            return invalid(pl1.Qualified(), tr(L"须小于或等于对应上限。"));
        if (devices::Value(writeSnapshot, L"packagePowerSource") == L"1" && sustained >= 0 && sustained < 18)
            return invalid(pl1.Qualified(), tr(L"超出允许范围。"));
    }
    const auto& low = Field(L"gpuMin");
    const auto& high = Field(L"gpuMax");
    if ((low.current != low.draft || high.current != high.draft) &&
        devices::IntValue(low.draft) > devices::IntValue(high.draft))
        return invalid(low.Qualified(), tr(L"须小于或等于对应上限。"));
    return true;
}

bool failReadback = false;
std::wstring helpText, helpSource;

#ifdef HONOR_INSTALLED_EDITION
void OpenWithExplorer(const wchar_t* path) {
    using background::ComPtr;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(init)) return;
    {
        ComPtr<IShellWindows> shellWindows;
        ComPtr<IDispatch> desktop, viewDispatch, application;
        ComPtr<IServiceProvider> services;
        ComPtr<IShellBrowser> browser;
        ComPtr<IShellView> view;
        ComPtr<IShellFolderViewDual> folder;
        ComPtr<IShellDispatch2> shell;
        VARIANT location{}, empty{};
        location.vt = VT_I4;
        location.lVal = CSIDL_DESKTOP;
        long windowId{};
        HRESULT hr = CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER,
            IID_PPV_ARGS(shellWindows.GetAddressOf()));
        if (SUCCEEDED(hr)) hr = shellWindows->FindWindowSW(&location, &empty, SWC_DESKTOP,
            &windowId, SWFO_NEEDDISPATCH, desktop.GetAddressOf());
        if (hr == S_OK && desktop) hr = desktop.As(&services);
        else hr = E_FAIL;
        if (SUCCEEDED(hr)) hr = services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(browser.GetAddressOf()));
        if (SUCCEEDED(hr)) hr = browser->QueryActiveShellView(view.GetAddressOf());
        if (SUCCEEDED(hr)) hr = view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(viewDispatch.GetAddressOf()));
        if (SUCCEEDED(hr)) hr = viewDispatch.As(&folder);
        if (SUCCEEDED(hr)) hr = folder->get_Application(application.GetAddressOf());
        if (SUCCEEDED(hr)) hr = application.As(&shell);
        if (SUCCEEDED(hr)) {
            VARIANT show{};
            show.vt = VT_I4;
            show.lVal = SW_SHOWNORMAL;
            shell->ShellExecute(background::Bstr(path).value, empty, empty, empty, show);
        }
    }
    CoUninitialize();
}
#endif

void OpenSource() {
    if (helpSource.empty()) return;
#ifdef HONOR_INSTALLED_EDITION
    if (helpSource.rfind(L"https://", 0) == 0) OpenWithExplorer(helpSource.c_str());
#else
    if (helpSource.rfind(L"https://", 0) == 0) {
        ShellExecuteW(dialog, L"open", helpSource.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    wchar_t module[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, module, MAX_PATH)) return;
    const auto reference = std::filesystem::path(module).parent_path().parent_path().parent_path().parent_path() / helpSource;
    ShellExecuteW(dialog, L"open", reference.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#endif
}

void LayoutDialog() {
    if (!dialog || !modalPage.handle) return;
    const RECT r = Client(dialog);
    const int width = r.right;
    const int body = r.bottom-Px(DialogFooter);
    modalPage.width = width-GetSystemMetricsForDpi(SM_CXVSCROLL, theme.dpi);
    modalPage.height = body;
    SetWindowPos(modalPage.handle, nullptr, 0, 0, width, body, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
    const int scroll = modalPage.scroll;
    building = true;
    Clear(modalPage);
    HDC dc = GetDC(modalPage.handle);
    PageBuilder ui(modalPage, dc);
    const int x = Px(22);
    const int w = modalPage.width-x*2;
    int y = Px(19);
    const int headingHeight = std::max(Px(37), ParagraphHeight(dc, theme.heading, dialogTitle, w)+Px(2));
    ui.Add(Art::heading, Box(x, y, w, headingHeight), dialogTitle);
    y += headingHeight+Px(14);
    if (reviewDialog) {
        y = ui.Paragraphs(demo ? tr(L"确认前可核对示例当前值和目标值。试改并恢复会保留这一份草稿。") :
                         tr(L"应用前检查当前值，写入后逐项回读确认。"), x, y, w);
        y = ui.ReviewRows(x, y+Px(8), w);
        if (demo) {
            const int testWidth = std::min(w, std::max(Px(228), TextWidth(dc, theme.strong, tr(L"模拟回读不一致并恢复原值"))+Px(22)));
            const int testHeight = std::max(Px(33), ParagraphHeight(dc, theme.strong,
                tr(L"模拟回读不一致并恢复原值"), testWidth-Px(8))+Px(8));
            failToggle = &Button(modalPage, tr(L"模拟回读不一致并恢复原值"), Style::chip,
                Box(x, y+Px(16), testWidth, testHeight), [] {
                    failReadback = !failReadback;
                    InvalidateRect(failToggle->handle, nullptr, FALSE);
                }, [] { return failReadback; });
            y += testHeight+Px(22);
        }
    } else {
        y = ui.Paragraphs(helpText, x, y, w);
        if (!helpSource.empty()) {
            Button(modalPage, helpSource.rfind(L"https://", 0) == 0 ? tr(L"查看官方文档") : tr(L"查看本机实验记录"),
                   Style::link, Box(x, y, std::min(w, Px(270)), Px(32)), OpenSource);
            y += Px(39);
        }
    }
    int right = width-Px(22);
    for (auto control = dialogControls.rbegin(); control != dialogControls.rend(); ++control) {
        const int buttonWidth = std::max(Px(85), TextWidth(dc, theme.strong, (*control)->label)+Px(24));
        Place(**control, Box(right-buttonWidth, body+Px(14), buttonWidth, Px(33)));
        right -= buttonWidth+Px(8);
    }
    ReleaseDC(modalPage.handle, dc);
    modalPage.total = y+Px(18);
    Scroll(modalPage, scroll);
    building = false;
    RedrawWindow(dialog, nullptr, nullptr, RDW_INVALIDATE | RDW_NOERASE | RDW_ALLCHILDREN);
}

void CloseDialog() {
    if (!dialog) return;
    HWND current = dialog;
    dialog = nullptr;
    EnableWindow(window, TRUE);
    Clear(modalPage);
    DestroyWindow(current);
    modalPage = Panel{};
    dialogControls.clear();
    failToggle = nullptr;
    reviewDialog = false;
    if (opener && IsWindow(opener)) SetFocus(opener);
    opener = nullptr;
    if (std::exchange(refreshLanguageAfterDialog, false)) {
        if (const UINT message = UiLanguageChangedMessage()) PostMessageW(window, message, 0, 0);
    }
}

LRESULT CALLBACK DialogProcedure(HWND handle, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_SIZE:
        if (modalPage.handle && !dialogControls.empty()) LayoutDialog();
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(handle, &paint);
        Fill(dc, paint.rcPaint, surface);
        RECT client = Client(handle);
        int footer = client.bottom-Px(DialogFooter);
        Fill(dc, {0, footer, client.right, footer+1}, line);
        EndPaint(handle, &paint);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        const RECT client = Client(handle);
        Fill(dc, client, surface);
        const int footer = client.bottom-Px(DialogFooter);
        Fill(dc, {0, footer, client.right, footer+1}, line);
        return 0;
    }
    case WM_COMMAND: Command(reinterpret_cast<HWND>(lParam), HIWORD(wParam)); return 0;
    case WM_DRAWITEM: PaintControl(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam)); return TRUE;
    case WM_CTLCOLORBTN: return ButtonBackground(wParam, lParam);
    case WM_MOUSEWHEEL: ScrollMessage(modalPage, message, wParam); return 0;
    case WM_CLOSE: CloseDialog(); return 0;
    }
    return DefWindowProcW(handle, message, wParam, lParam);
}

HWND NewPanel(HWND parent, Panel& panel) {
    const auto instance = GetModuleHandleW(nullptr);
    HWND handle = CreateWindowExW(WS_EX_CONTROLPARENT, L"HonorUiPane", tr(L"设置内容"),
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, parent, nullptr, instance, &panel);
    if (handle) {
        panel.scrollbar = CreateWindowExW(0, L"SCROLLBAR", nullptr, WS_CHILD | WS_CLIPSIBLINGS | SBS_VERT,
                                          0, 0, 0, 0, handle, nullptr, instance, nullptr);
        if (panel.scrollbar) SetWindowSubclass(panel.scrollbar, ScrollbarProcedure, 1, reinterpret_cast<DWORD_PTR>(&panel));
    }
    return handle;
}

void ShowDialog(bool review) {
    if (dialog) return;
    opener = GetFocus();
    reviewDialog = review;
    failReadback = false;
    RECT parent{};
    GetWindowRect(window, &parent);
    const int width = Px(652);
    const int height = std::clamp(static_cast<int>(parent.bottom-parent.top)-Px(44), Px(370), Px(600));
    dialog = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT | UiDirection(), L"HonorUiDialog", dialogTitle.c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        (parent.left+parent.right-width)/2, (parent.top+parent.bottom-height)/2, width, height,
        window, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!dialog) return;
    appTheme::Frame(dialog, palette, darkApp, highContrast);
    modalPage.handle = NewPanel(dialog, modalPage);
    if (!modalPage.handle) { DestroyWindow(dialog); dialog = nullptr; return; }
    if (review) {
        AddControl(dialog, dialogControls, tr(L"取消"), Style::plain, {}, Matte::surface, CloseDialog);
        if (demo) AddControl(dialog, dialogControls, tr(L"试改并恢复"), Style::plain, {}, Matte::surface, [] { Complete(true); });
        AddControl(dialog, dialogControls, tr(L"应用并回读"), Style::primary, {}, Matte::surface, [] { Complete(false); });
    } else {
        AddControl(dialog, dialogControls, tr(L"关闭说明"), Style::primary, {}, Matte::surface, CloseDialog);
    }
    LayoutDialog();
    const int available = static_cast<int>(Client(dialog).bottom);
    const int desired = std::min(available, std::max(Px(238), modalPage.total + Px(DialogFooter)));
    if (desired < available) {
        const int adjusted = height - available + desired;
        SetWindowPos(dialog, nullptr, (parent.left+parent.right-width)/2, (parent.top+parent.bottom-adjusted)/2,
                     width, adjusted, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ShowWindow(modalPage.handle, SW_SHOWNA);
    EnableWindow(window, FALSE);
    ShowWindow(dialog, SW_SHOW);
    SetFocus(dialogControls.front()->handle);
}

void OpenHelp(std::wstring title, std::wstring message, std::wstring source) {
    dialogTitle = std::move(title);
    helpText = std::move(message);
#ifdef HONOR_INSTALLED_EDITION
    if (source.rfind(L"https://", 0) != 0) source.clear();
#endif
    helpSource = std::move(source);
    ShowDialog(false);
}

void OpenReview() {
    if (!Changes() || !CheckDraft()) return;
    dialogTitle = tr(L"核对待应用设置");
    ShowDialog(true);
}

void CreateChrome() {
    readButton = &AddControl(window, chrome, tr(L"重新读取"), Style::plain, {}, Matte::surface, [] {
        if (!demo) { ReadDevices(ReadReason::manual); return; }
        statusText = tr(L"示例当前值已重新读取");
        statusTone = Tone::success;
        Refresh();
    });
    toastButton = &AddControl(window, chrome, tr(L"浮窗预览"), Style::plain, {}, Matte::surface, [] {
        toast.Show({Icon::microphone, tr(L"麦克风已静音"), tr(L"浮窗样式预览"), native::accentDark},
                   {darkApp ? ToastTheme::dark : ToastTheme::light, false});
    });
    themeButton = &AddControl(window, chrome, ThemeLabel(), Style::plain, {}, Matte::surface, ChooseTheme);
    languageButton = &AddControl(window, chrome, tr(L"语言"), Style::plain, {}, Matte::surface, ChooseLanguage);
    for (size_t i = 0; i < modes.size(); ++i)
        modes[i] = &AddControl(window, chrome, tr(modeNames[i]), Style::mode, {}, Matte::surface,
            [i] { SelectView(static_cast<int>(i)); }, [i] { return mode == static_cast<int>(i); });
    for (size_t i = 0; i < navigation.size(); ++i) {
        navigation[i] = &AddControl(window, chrome, tr(model::categories[i].label), Style::nav, {}, Matte::rail,
            [i] { SelectCategory(static_cast<int>(i)); }, [i] { return category == static_cast<int>(i); });
        navigation[i]->iconIndex = static_cast<int>(i);
    }
    if (demo) applyButton = &AddControl(window, chrome, tr(L"预览并应用"), Style::primary, {}, Matte::surface, OpenReview);
    discardButton = &AddControl(window, chrome, tr(L"放弃更改"), Style::plain, {}, Matte::surface, Discard);
    undoButton = &AddControl(window, chrome, tr(L"撤销上次"), Style::plain, {}, Matte::surface, Undo);
}

void RunBench(WPARAM action) {
    if (!doneEvent) return;
    Setting& charge = Field(L"charge");
    if (action >= 1 && action <= std::size(model::categories)) SelectCategory(static_cast<int>(action-1));
    else if (action == 101) {
        charge.draft = charge.current == L"full" ? L"protect" : L"full";
        Complete(false);
    } else if (action == 102) Undo();
    else if (action == 201 || action == 202) SelectView(static_cast<int>(action-200));
    else if (action == 203) SelectView(0);
    else if (action == 211) {
        charge.draft = L"protect";
        RenderPage();
        OpenReview();
    } else if (action == 212) CloseDialog();
    RedrawWindow(window, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
    SetPropW(window, L"HonorUi.Rows", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(CurrentPage().fieldCount)));
    SetPropW(window, L"HonorUi.Charge", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(charge.current == L"full" ? 1 : 2)));
    SetEvent(doneEvent);
}

int CheckControls(HWND parent, const std::vector<std::unique_ptr<Control>>& controls, int width) {
    HDC dc = GetDC(parent);
    int violations = 0;
    for (const auto& entry : controls) {
        const Control& control = *entry;
        if (!control.handle || !IsWindowVisible(control.handle) || control.style == Style::help) continue;
        const RECT box = control.box;
        if (box.left < 0 || box.right > width) ++violations;
        const int availableWidth = box.right-box.left-Px(control.style == Style::nav ? 44 :
            control.style == Style::option || control.style == Style::fold ? 37 : control.style == Style::profile ? 44 : 8);
        const int availableHeight = box.bottom-box.top;
        const HFONT font = control.style == Style::option || control.style == Style::fold ? theme.body : theme.strong;
        int need = ParagraphHeight(dc, font, control.label, availableWidth);
        if (control.style == Style::profile) {
            need += ParagraphHeight(dc, theme.smallText, control.secondary, box.right-box.left-Px(24))+Px(17);
        }
        if (availableHeight < need) {
            ++violations;
            SetPropW(control.handle, L"HonorUi.Clipped", reinterpret_cast<HANDLE>(1));
        } else {
            RemovePropW(control.handle, L"HonorUi.Clipped");
        }
    }
    ReleaseDC(parent, dc);
    return violations;
}

std::array<HICON, 2> windowIcons{};

void UpdateWindowIcons(HWND handle, UINT dpi) {
    constexpr struct { WPARAM kind; int width, height; } sizes[] = {
        {ICON_BIG, SM_CXICON, SM_CYICON}, {ICON_SMALL, SM_CXSMICON, SM_CYSMICON}
    };
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    for (size_t i = 0; i < windowIcons.size(); ++i) {
        const auto& size = sizes[i];
        const auto icon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_HARDWARE_CONTROL), IMAGE_ICON,
            GetSystemMetricsForDpi(size.width, dpi), GetSystemMetricsForDpi(size.height, dpi), LR_DEFAULTCOLOR));
        if (!icon) continue;
        SendMessageW(handle, WM_SETICON, size.kind, reinterpret_cast<LPARAM>(icon));
        if (const auto previous = std::exchange(windowIcons[i], icon)) DestroyIcon(previous);
    }
}

#ifdef HONOR_INSTALLED_EDITION
void RevealSettings(HWND handle) {
    if (IsIconic(handle)) ShowWindow(handle, SW_RESTORE);
    const HWND popup = GetLastActivePopup(handle);
    const HWND target = popup && IsWindowVisible(popup) ? popup : handle;
    if (!SetForegroundWindow(target)) {
        // A hardware event is not a Win32 input event. Show the window even when focus is locked.
        constexpr UINT show = SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_SHOWWINDOW;
        SetWindowPos(target, HWND_TOPMOST, 0, 0, 0, 0, show);
        SetWindowPos(target, HWND_NOTOPMOST, 0, 0, 0, 0, show);
    }
}

int SyncMicrophoneLed() {
    if (!devices::HasAdministratorToken()) return ERROR_ELEVATION_REQUIRED;
    if (!devices::IsCharacterizedHonor()) return ERROR_NOT_SUPPORTED;
    const auto init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(init)) return static_cast<int>(init);
    const bool synchronized = [] {
        const auto volume = hotkeys::DefaultVolume(eCapture);
        BOOL muted{};
        devices::HonorFirmwareReader firmware;
        return volume && SUCCEEDED(volume->GetMute(&muted)) && SUCCEEDED(firmware.Open()) &&
               firmware.WriteMicMuteLed(muted != FALSE);
    }();
    CoUninitialize();
    return synchronized ? 0 : ERROR_WRITE_FAULT;
}
#endif

LRESULT CALLBACK Procedure(HWND handle, UINT message, WPARAM wParam, LPARAM lParam) {
#ifdef HONOR_INSTALLED_EDITION
    if (message == background::activateSettingsMessage) {
        RevealSettings(handle);
        return 0;
    }
#endif
    if (message >= 0xC000) {
        if (message == UiLanguageChangedMessage()) {
            RefreshLanguage();
            return 0;
        }
        if (message == devices::PanelOutputChangedMessage()) {
            ReadDevices(ReadReason::display);
            return 0;
        }
        if (const auto restored = devices::EppRestoredMessage(); restored && message == restored) {
            ReadDevices(ReadReason::power);
            return 0;
        }
    }
    switch (message) {
    case WM_TIMER:
        if (wParam == DisplayWakeTimer) {
            KillTimer(handle, DisplayWakeTimer);
            ReadDevices(ReadReason::display);
            return 0;
        }
        if (wParam == FanBoostTimer) {
            KillTimer(handle, FanBoostTimer);
            ReadDevices();
            return 0;
        }
        if (wParam != AutoApplyTimer) break;
        if (!autoApplyDue) return 0;
        if (GetTickCount64() < autoApplyDue) return 0;
        CancelAutoApply();
        if (!demo && Changes() && !Writing()) {
            if (reader.joinable()) autoApplyAfterRead = true;
            else Complete(false);
        }
        return 0;
    case WM_ACTIVATE:
        if (!dialog && LOWORD(wParam) != WA_INACTIVE && mode == 0) {
            if (category == 4) ReadDevices(ReadReason::audio);
            if (category == 1) ReadDevices(ReadReason::power);
            if (category == 2) ReadDevices(ReadReason::display);
        }
        break;
    case WM_SETTINGCHANGE:
        RefreshLanguage();
        if (window) RefreshTheme();
        break;
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        if (window) RefreshTheme();
        break;
    case WM_DISPLAYCHANGE:
        ReadDevices();
        break;
    case WM_DEVICECHANGE:
        if (wParam == DBT_DEVNODES_CHANGED) ReadDevices();
        break;
    case WM_POWERBROADCAST:
        DevicePowerEvent(wParam, lParam);
        return TRUE;
    case DeviceReadMessage:
        DeviceReadComplete();
        return 0;
    case BrightnessEventMessage:
        if (wParam == devices::brightnessWatchReady) brightnessWatchActive = true;
        else if (wParam == devices::brightnessWatchEnded) brightnessWatchActive = false;
        else UpdateBrightness(static_cast<unsigned>(wParam));
        return 0;
    case PreferenceChangedMessage:
        ReadDevices(static_cast<ReadReason>(wParam));
        return 0;
    case CameraCaptureMessage: {
        if (cameraTester.joinable()) cameraTester.join();
        if (cameraTesterStop) CloseHandle(std::exchange(cameraTesterStop, nullptr));
        const auto result = static_cast<devices::CameraCaptureResult>(wParam);
        using R = devices::CameraCaptureResult;
        const wchar_t* text = L"未能读到摄像头画面";
        switch (result) {
        case R::picture: text = L"已读到摄像头画面"; break;
        case R::dark: text = L"已取帧，画面接近全黑"; break;
        case R::absent: text = L"未找到可采集的 FHD 摄像头"; break;
        case R::denied: text = L"当前采集接口拒绝访问"; break;
        case R::timeout: text = L"摄像头取帧超时"; break;
        case R::busy: text = L"摄像头设置正在更改"; break;
        default: break;
        }
        statusText = tr(text);
        statusTone = result == R::picture ? Tone::success : Tone::neutral;
        Refresh(false);
        return 0;
    }
    case EdgeReportMessage:
        if (edgeObserver.joinable()) edgeObserver.join();
        if (edgeObserverStop) CloseHandle(std::exchange(edgeObserverStop, nullptr));
        observedEdges = static_cast<int>(lParam);
        statusText = EdgeReportStatus();
        statusTone = observedEdges > 0 ? Tone::success : Tone::neutral;
        InvalidateValue(CurrentPage(), Field(L"edges"));
        Refresh(false);
        return 0;
    case WM_SIZE:
        if (window && !building && wParam != SIZE_MINIMIZED) LayoutChrome();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize = {Px(694), Px(453)};
        return 0;
    }
    case WM_DPICHANGED: {
        if (!window) return 0;
        theme.Reset(HIWORD(wParam));
        editFont = theme.body;
        UpdateWindowIcons(handle, HIWORD(wParam));
        const auto* bounds = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(handle, nullptr, bounds->left, bounds->top, bounds->right-bounds->left, bounds->bottom-bounds->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(handle, &paint);
        {
            PaintBuffer buffer(dc, paint.rcPaint);
            PaintChrome(buffer.Dc(), Client(handle), paint.rcPaint);
        }
        EndPaint(handle, &paint);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: {
        const RECT client = Client(handle);
        PaintChrome(reinterpret_cast<HDC>(wParam), client, client);
        return 0;
    }
    case WM_DRAWITEM: PaintControl(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam)); return TRUE;
    case WM_CTLCOLORBTN: return ButtonBackground(wParam, lParam);
    case WM_COMMAND: Command(reinterpret_cast<HWND>(lParam), HIWORD(wParam)); return 0;
    case WM_MOUSEWHEEL: ScrollMessage(CurrentPage(), message, wParam); return 0;
    case BenchMessage: RunBench(wParam); return 0;
    case LayoutCheckMessage:
        if (doneEvent) {
            const Panel& panel = dialog ? modalPage : CurrentPage();
            HWND top = dialog ? dialog : window;
            const int issues = CheckControls(top, dialog ? dialogControls : chrome, Client(top).right)
                + CheckControls(panel.handle, panel.controls, panel.width);
            SetPropW(handle, L"HonorUi.LayoutIssues", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(issues+1)));
            SetEvent(doneEvent);
        }
        return 0;
    case PreviewMessage:
        if (doneEvent) {
            const ToastTheme theme = wParam == 1 ? ToastTheme::light :
                wParam == 2 ? ToastTheme::dark : ToastTheme::system;
            toast.Show({Icon::microphone, tr(L"麦克风已静音"), tr(L"当前输入设备"), accentDark}, {theme, lParam != 0});
            SetEvent(doneEvent);
        }
        return 0;
    case WM_CLOSE:
        if (!demo && (CancelAutoApply() || autoApplyAfterRead) && Changes() && !Writing()) {
            if (reader.joinable()) {
                closeAfterRead = true;
                return 0;
            }
            Complete(false);
        }
        if (dialog) CloseDialog();
        DestroyWindow(handle);
        return 0;
    case WM_DESTROY:
        brightnessWatcher.Stop();
        for (auto& watch : preferenceWatches) watch.Stop();
        if (cameraTesterStop) SetEvent(cameraTesterStop);
        if (cameraTester.joinable()) cameraTester.join();
        if (cameraTesterStop) CloseHandle(std::exchange(cameraTesterStop, nullptr));
        if (edgeObserverStop) SetEvent(edgeObserverStop);
        if (edgeObserver.joinable()) edgeObserver.join();
        if (edgeObserverStop) CloseHandle(std::exchange(edgeObserverStop, nullptr));
        for (HPOWERNOTIFY registration : powerNotifications)
            if (registration) UnregisterPowerSettingNotification(registration);
        if (reader.joinable()) reader.join();
        RemovePropW(handle, L"HonorUi.Rows");
        RemovePropW(handle, L"HonorUi.Charge");
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(handle, message, wParam, lParam);
}

#ifdef HONOR_INSTALLED_EDITION
constexpr auto mainWindowClass = background::settingsWindowClass;
#else
constexpr wchar_t mainWindowClass[] = L"HonorUiWin32";
#endif

bool Register(HINSTANCE instance) {
    const struct {const wchar_t* name; WNDPROC proc;} kinds[] = {
        {mainWindowClass, Procedure}, {L"HonorUiPane", PanelProcedure}, {L"HonorUiDialog", DialogProcedure}
    };
    for (const auto& kind : kinds) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = kind.proc;
        wc.hInstance = instance;
        wc.lpszClassName = kind.name;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&wc)) return false;
    }
    return true;
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
#ifdef HONOR_INSTALLED_EDITION
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
#endif
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int count = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &count);
#ifdef HONOR_INSTALLED_EDITION
    if (argv && count == 2 && argv[1] == std::wstring_view(background::micLedArgument)) {
        LocalFree(argv);
        return SyncMicrophoneLed();
    }
#endif
    if (argv && count == 2 && argv[1] == L"--camera-capture-worker"sv) {
        LocalFree(argv);
        return devices::CameraCaptureWorker();
    }
    if (argv && count == 2 && argv[1] == L"--fan-boost-worker"sv) {
        LocalFree(argv);
        return devices::HoldFanBoost();
    }
    if (argv && count == 2 && argv[1] == L"--hdr-apl-worker"sv) {
        LocalFree(argv);
        return devices::HoldHdrApl();
    }
    if (argv && count == 2 && argv[1] == L"--dynamic-dimming-worker"sv) {
        LocalFree(argv);
        return devices::HoldDynamicDimming();
    }
    if (argv && count == 2 && argv[1] == L"--panel-reading-worker"sv) {
        LocalFree(argv);
        return devices::HoldPanelReadingSchedule();
    }
    if (argv && count == 2 && argv[1] == L"--desktop-reading-worker"sv) {
        LocalFree(argv);
        return devices::HoldDesktopReadingMode();
    }
    demo = argv && count >= 2 && (argv[1] == L"--demo"sv || argv[1] == L"--bench"sv);
    elevated = devices::HasAdministratorToken();
#ifdef HONOR_INSTALLED_EDITION
    if (!demo && !elevated) {
        const bool scheduledLaunch = argv && count == 2 && argv[1] == std::wstring_view(background::settingsArgument);
        LocalFree(argv);
        if (scheduledLaunch) return ERROR_ELEVATION_REQUIRED;
        const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        HRESULT hr = init;
        if (SUCCEEDED(init)) {
            const auto path = background::ModulePath();
            hr = path.empty() ? E_UNEXPECTED : background::OpenSettings(path);
            CoUninitialize();
        }
        if (FAILED(hr)) MessageBoxW(nullptr, L"Windows could not open the hardware settings for this account.",
            L"HONOR Hardware Control", MB_OK | MB_ICONERROR);
        return FAILED(hr) ? 5 : 0;
    }
    const background::Handle instanceLock(demo ? nullptr :
        CreateMutexW(nullptr, FALSE, L"Local\\HonorHardwareControl.SettingsWindow"));
    const DWORD lockStatus = GetLastError();
    if (!demo && (!instanceLock.value || lockStatus == ERROR_ALREADY_EXISTS)) {
        LocalFree(argv);
        return background::ActivateSettingsWindow() || lockStatus == ERROR_ALREADY_EXISTS ? 0 : 5;
    }
#endif
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);
    SelectUiLanguage();
    theme.Reset(static_cast<int>(GetDpiForSystem()));
    editFont = theme.body;
    if (argv && count == 3 && std::wstring_view(argv[1]) == L"--bench") {
        const std::wstring token = L"Local\\HonorUi-" + std::wstring(argv[2]);
        readyEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE, (token+L"-ready").c_str());
        doneEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE, (token+L"-done").c_str());
        wchar_t scale[10]{};
        if (GetEnvironmentVariableW(L"HONOR_UI_TEST_DPI", scale, static_cast<DWORD>(std::size(scale)))) {
            const long dpi = wcstol(scale, nullptr, 10);
            if (dpi >= 96 && dpi <= 240) {
                layoutTestDpi = static_cast<int>(dpi);
                theme.Reset(layoutTestDpi);
                editFont = theme.body;
            }
        }
        folds[L"group:1:advanced"] = folds[L"group:1:igpu"] = folds[L"group:1:plan"] = true;
    }
    LocalFree(argv);
    statusText = demo ? tr(L"示例当前值已读回") : tr(L"正在读取设备状态");
    themePreference = appTheme::ReadPreference();
    RefreshTheme();
    settings.reserve(std::size(model::fields)+std::size(audioFields)+std::size(additionalFields)+2);
    for (const auto& field : model::fields) {
        const wchar_t* initialValue = demo ? field.value : L"";
        settings.push_back({&field, initialValue, initialValue, Split(field.options)});
    }
    if (!demo) {
        settings.push_back({&gamutField, {}, {}, Split(gamutField.options)});
        settings.push_back({&iccField, {}, {}, {}});
        for (const auto& field : audioFields) settings.push_back({&field, {}, {}, Split(field.options)});
        for (const auto& field : additionalFields) settings.push_back({&field, {}, {}, Split(field.options)});
    }
    if (!Register(instance)) return 3;
    window = CreateWindowExW(WS_EX_CONTROLPARENT | UiDirection() | (readyEvent ? WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW : 0),
        mainWindowClass, tr(L"HONOR 硬件控制"), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, Px(940), Px(685), nullptr, nullptr, instance, nullptr);
    if (!window) return 4;
#ifdef HONOR_INSTALLED_EDITION
    // Activation carries no data and only changes the visibility of this existing window.
    ChangeWindowMessageFilterEx(window, background::activateSettingsMessage, MSGFLT_ALLOW, nullptr);
#endif
    if (readyEvent) SetPropW(window, L"HonorUi.Locale", reinterpret_cast<HANDLE>(uiLanguage+1));
    const int windowDpi = static_cast<int>(GetDpiForWindow(window));
    UpdateWindowIcons(window, windowDpi > 0 ? windowDpi : GetDpiForSystem());
    if (!layoutTestDpi && windowDpi > 0 && windowDpi != theme.dpi) {
        theme.Reset(windowDpi);
        editFont = theme.body;
        SetWindowPos(window, nullptr, 0, 0, Px(940), Px(685), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    const DWM_WINDOW_CORNER_PREFERENCE radius = DWMWCP_ROUND;
    DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &radius, sizeof(radius));
    appTheme::Frame(window, palette, darkApp, highContrast);
    CreateChrome();
    LayoutChrome();
    ShowWindow(window, readyEvent ? SW_SHOWNOACTIVATE : SW_SHOW);
#ifdef HONOR_INSTALLED_EDITION
    if (!demo) RevealSettings(window);
#endif
    RedrawWindow(window, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
    if (readyEvent) SetEvent(readyEvent);
    if (!demo) {
        powerNotifications[0] = RegisterPowerSettingNotification(window, &devices::brightnessNotice, DEVICE_NOTIFY_WINDOW_HANDLE);
        powerNotifications[1] = RegisterPowerSettingNotification(window, &devices::planNotice, DEVICE_NOTIFY_WINDOW_HANDLE);
        powerNotifications[2] = RegisterPowerSettingNotification(window, &devices::sourceNotice, DEVICE_NOTIFY_WINDOW_HANDLE);
        powerNotifications[3] = RegisterPowerSettingNotification(window, &devices::sessionDisplayNotice, DEVICE_NOTIFY_WINDOW_HANDLE);
        brightnessWatcher.Start(window, BrightnessEventMessage);
        const auto watch = [](size_t index, HKEY root, const wchar_t* path, bool subtree, ReadReason reason) {
            preferenceWatches[index].Start(root, path, subtree, window, PreferenceChangedMessage, static_cast<WPARAM>(reason));
        };
        watch(0, HKEY_CURRENT_USER, devices::cameraConsent, false, ReadReason::camera);
        watch(1, HKEY_CURRENT_USER, devices::CameraConsentPath(L"cameraDesktop").c_str(), false, ReadReason::camera);
        watch(2, HKEY_LOCAL_MACHINE, devices::honorCameraConfig, false, ReadReason::camera);
        watch(3, HKEY_CURRENT_USER,
            L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ICM\\ProfileAssociations\\Display\\{4d36e96e-e325-11ce-bfc1-08002be10318}",
            true, ReadReason::display);
        watch(4, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e96e-e325-11ce-bfc1-08002be10318}",
            true, ReadReason::display);
        watch(5, HKEY_LOCAL_MACHINE, L"SOFTWARE\\HONOR\\PCManager\\LCDEnhancement", false, ReadReason::display);
        watch(6, HKEY_CURRENT_USER, L"SOFTWARE\\HONOR\\PCManager\\SmartAudio", false, ReadReason::audio);
#ifdef HONOR_INSTALLED_EDITION
        replayTouchpad = !background::Ready();
#else
        replayTouchpad = true;
#endif
        ReadDevices();
    }
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!demo && !dialog && message.message == WM_KEYDOWN && message.wParam == VK_RETURN &&
            GetPropW(message.hwnd, L"HonorUi.Numeric")) {
            QueueAutoApply();
            continue;
        }
        if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE && dialog) {
            CloseDialog();
            continue;
        }
        if (message.message == WM_KEYDOWN && (message.wParam == VK_PRIOR || message.wParam == VK_NEXT)) {
            Panel& active = dialog ? modalPage : CurrentPage();
            ScrollMessage(active, WM_VSCROLL, message.wParam == VK_NEXT ? SB_PAGEDOWN : SB_PAGEUP);
            continue;
        }
        if (!IsDialogMessageW(dialog ? dialog : window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    for (const auto icon : windowIcons) if (icon) DestroyIcon(icon);
    if (editBrush) DeleteObject(editBrush);
    if (readyEvent) CloseHandle(readyEvent);
    if (doneEvent) CloseHandle(doneEvent);
    return 0;
}

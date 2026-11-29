#pragma once

#include "NativePanelLut.h"

namespace devices::panelLut {

#include "NativePanelPresetSamples.inc"

inline bool SupportsNativePresets(std::wstring_view panel) {
    return IsCharacterizedHonor() && panel.find(L"#EDO4179#") != panel.npos;
}

enum class Temperature { normal, warm, cool };
inline constexpr int eyeCenter = 246;
inline constexpr int eyeLast = 496;

struct CurveMode {
    bool eye{};
    Temperature temperature{};
    int eyePosition{eyeCenter};
};

inline std::wstring_view TemperatureName(Temperature temperature) {
    switch (temperature) {
    case Temperature::warm: return L"warm";
    case Temperature::cool: return L"cool";
    default: return L"normal";
    }
}

inline std::array<double, 3> TemperatureRgb(Temperature temperature) {
    switch (temperature) {
    case Temperature::warm: return {1, 0.9999476671218872, 0.9334936141967773};
    case Temperature::cool: return {0.9201945066452026, 0.920255184173584, 1};
    default: return {1, 1, 1};
    }
}

inline double Srgb(double linear) {
    return linear <= 0.0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1 / 2.4) - 0.055;
}

inline double Linear(double srgb) {
    return srgb <= 0.04045 ? srgb / 12.92 : std::pow((srgb + 0.055) / 1.055, 2.4);
}

inline constexpr double EyeBlueGain(int position) {
    constexpr double neutral = 0.91;
    if (position < 249) return neutral + (1 - neutral) * 0.65 * (249 - position) / 249;
    if (position <= 257) return neutral;
    return neutral * (1 - 0.1 * (position - 257) / 239);
}

inline int EyePosition(double gain) {
    constexpr double deadBandTolerance = 0.00001;
    if (!std::isfinite(gain) || gain < EyeBlueGain(eyeLast) - deadBandTolerance ||
        gain > EyeBlueGain(0) + deadBandTolerance) return -1;
    constexpr double neutral = EyeBlueGain(249);
    if (std::abs(gain - neutral) < deadBandTolerance) return 253;
    const double position = gain > neutral ? 249 * (1 - (gain - neutral) / ((1 - neutral) * 0.65)) :
        257 + 239 * (neutral - gain) / (0.1 * neutral);
    return std::clamp(static_cast<int>(std::lround(position)), 0, eyeLast);
}

inline std::vector<double> RgbCurve(std::array<double, 3> rgb) {
    for (auto& gain : rgb) gain = Srgb(gain);
    constexpr auto count = Reader::curveCount;
    std::vector<double> curve(3 * count);
    for (size_t i = 0; i < count; ++i) {
        const double point = i / double(count - 1);
        const double encoded = Srgb(point);
        for (size_t channel = 0; channel < rgb.size(); ++channel)
            curve[channel * count + i] = Linear(encoded * rgb[channel]);
    }
    return curve;
}

inline std::vector<double> PresetCurve(CurveMode mode) {
    auto rgb = TemperatureRgb(mode.temperature);
    if (mode.eye) rgb[2] = Linear(Srgb(rgb[2]) * Srgb(EyeBlueGain(mode.eyePosition)));
    return RgbCurve(rgb);
}

inline bool SameCurve(const std::vector<double>& live, const std::vector<double>& expected) {
    if (live.size() != 3 * Reader::curveCount || live.size() != expected.size()) return false;
    return std::equal(live.begin(), live.end(), expected.begin(), [](double a, double b) {
        return std::isfinite(a) && std::abs(a - b) < 0.00002;
    });
}

inline bool IdentifyCurve(const std::vector<double>& curve, CurveMode& mode) {
    constexpr size_t count = Reader::curveCount;
    if (curve.size() != 3 * count) return false;
    for (const auto temperature : {Temperature::normal, Temperature::warm, Temperature::cool}) {
        const auto rgb = TemperatureRgb(temperature);
        if (!(std::abs(curve[count - 1] - rgb[0]) < 0.00002 &&
              std::abs(curve[2 * count - 1] - rgb[1]) < 0.00002)) continue;
        CurveMode candidate{false, temperature};
        const double blue = curve.back();
        if (std::abs(blue - rgb[2]) >= 0.00002) {
            candidate.eye = true;
            candidate.eyePosition = EyePosition(Linear(Srgb(blue) / Srgb(rgb[2])));
            if (candidate.eyePosition < 0) continue;
        }
        if (SameCurve(curve, PresetCurve(candidate))) {
            mode = candidate;
            return true;
        }
    }
    return false;
}

inline constexpr std::array<std::wstring_view, 3> tintKeys{L"panelTintRed", L"panelTintGreen", L"panelTintBlue"};
inline constexpr int tintMinimum = 700;
inline constexpr int tintMaximum = 1000;

inline int TintIndex(std::wstring_view key) {
    const auto field = std::find(tintKeys.begin(), tintKeys.end(), key);
    return field == tintKeys.end() ? -1 : static_cast<int>(field - tintKeys.begin());
}

inline bool IdentifyTint(const std::vector<double>& curve, std::array<double, 3>& rgb) {
    constexpr auto count = Reader::curveCount;
    if (curve.size() != 3 * count) return false;
    for (size_t i = 0; i < rgb.size(); ++i) {
        rgb[i] = curve[(i + 1) * count - 1];
        if (!(rgb[i] >= tintMinimum / 1000.0 - 0.00002 && rgb[i] <= 1.0)) return false;
    }
    return SameCurve(curve, RgbCurve(rgb));
}

inline std::wstring TintValue(double gain) { return std::to_wstring(std::lround(gain * 1000)); }

inline std::wstring EncodeTint(const std::array<double, 3>& rgb) {
    wchar_t value[32]{};
    swprintf_s(value, L"%d,%d,%d", static_cast<int>(std::lround(rgb[0] * 1000000)),
        static_cast<int>(std::lround(rgb[1] * 1000000)), static_cast<int>(std::lround(rgb[2] * 1000000)));
    return value;
}

inline bool DecodeTint(const std::wstring& value, std::array<double, 3>& rgb) {
    int numbers[3]{};
    if (swscanf_s(value.c_str(), L"%d,%d,%d", &numbers[0], &numbers[1], &numbers[2]) != 3) return false;
    for (size_t i = 0; i < rgb.size(); ++i) {
        if (numbers[i] < tintMinimum * 1000 || numbers[i] > 1000000) return false;
        rgb[i] = numbers[i] / 1000000.0;
    }
    return EncodeTint(rgb) == value;
}

inline bool IsCurveSetting(std::wstring_view key) {
    return key == L"panelEye" || key == L"panelEyeStrength" || key == L"panelTemperature" || TintIndex(key) >= 0;
}

inline constexpr const wchar_t* eyePreferenceKey = L"Software\\HonorHardwareControl\\Display";

inline int SavedEyePosition() {
    DWORD position{}, bytes = sizeof(position);
    if (RegGetValueW(HKEY_CURRENT_USER, eyePreferenceKey, L"EyePosition", RRF_RT_REG_DWORD,
                     nullptr, &position, &bytes) == ERROR_SUCCESS && position <= eyeLast) return position;
    return eyeCenter;
}

inline bool SaveEyePosition(int position) {
    const DWORD value = position;
    return RegSetKeyValueW(HKEY_CURRENT_USER, eyePreferenceKey, L"EyePosition", REG_DWORD,
                          &value, sizeof(value)) == ERROR_SUCCESS;
}

inline constexpr std::array<std::wstring_view, 4> readingPeriods{L"00-06", L"06-12", L"12-18", L"18-24"};
using ReadingMatrix = std::array<std::array<unsigned, 3>, 3>;
inline constexpr std::array<ReadingMatrix, 4> readingMatrices{{
    {{{270, 631, 99}, {235, 562, 86}, {194, 482, 71}}},
    {{{333, 333, 189}, {333, 333, 183}, {333, 333, 161}}},
    {{{333, 333, 130}, {333, 333, 120}, {333, 333, 100}}},
    {{{310, 531, 99}, {285, 462, 86}, {244, 382, 71}}}
}};

inline int ReadingPeriod(std::wstring_view value) {
    const auto match = std::find(readingPeriods.begin(), readingPeriods.end(), value);
    return match == readingPeriods.end() ? -1 : static_cast<int>(match - readingPeriods.begin());
}

inline std::vector<Sample> ReadingBase() {
    static_assert(std::size(factorySrgbCodes) == 3 * Reader::sampleCount);
    std::vector<Sample> cube(Reader::sampleCount);
    for (size_t i = 0; i < cube.size(); ++i)
        cube[i] = {factorySrgbCodes[3 * i] / 4095.0, factorySrgbCodes[3 * i + 1] / 4095.0,
                   factorySrgbCodes[3 * i + 2] / 4095.0};
    return cube;
}

inline Sample ApplyReadingMatrix(size_t index, const ReadingMatrix& matrix) {
    const auto* rgb = &factorySrgbCodes[3 * index];
    const auto apply = [rgb](const auto& row) {
        return (rgb[0] * row[0] + rgb[1] * row[1] + rgb[2] * row[2]) / 4095000.0;
    };
    return {apply(matrix[0]), apply(matrix[1]), apply(matrix[2])};
}

inline std::vector<Sample> ReadingCube(int period) {
    const auto& matrix = readingMatrices.at(period);
    std::vector<Sample> cube(Reader::sampleCount);
    for (size_t i = 0; i < cube.size(); ++i) cube[i] = ApplyReadingMatrix(i, matrix);
    return cube;
}

inline int IdentifyReading(const std::vector<Sample>& actual) {
    if (actual.size() != Reader::sampleCount) return -1;
    const auto& white = actual.back();
    const auto close = [](double observed, double expected) {
        return std::isfinite(observed) && std::abs(observed - expected) <= 1.5 / 1024;
    };
    for (int period = 0; period < static_cast<int>(readingPeriods.size()); ++period) {
        const auto candidate = ApplyReadingMatrix(actual.size() - 1, readingMatrices[period]);
        if (close(white.red, candidate.red) && close(white.green, candidate.green) &&
            close(white.blue, candidate.blue) && Matches(actual, ReadingCube(period))) return period;
    }
    return -1;
}

}

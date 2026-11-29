#pragma once

#include <charconv>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <cstdlib>

#include "NativeGraphicsState.h"

namespace devices::panelLut {
// IGCL 1.1 display ABI. The public getter reports 3D LUT values as normalized doubles.
struct EncoderId {
    alignas(8) uint32_t windowsId{};
    std::byte other[12]{};
};
struct DisplayTiming {
    uint32_t size{sizeof(DisplayTiming)};
    uint8_t version{};
    uint64_t pixelClock{};
    uint32_t width{}, height{}, hTotal{}, vTotal{}, hBlank{}, vBlank{}, hSync{}, vSync{};
    float refresh{};
    uint32_t standard{};
    uint8_t vic{};
};
struct DisplayProperties {
    uint32_t size{sizeof(DisplayProperties)};
    uint8_t version{};
    EncoderId id;
    uint32_t type{}, mux{}, converter{};
    uint8_t spec[3]{};
    uint32_t outputBpc{}, converterFlags{}, flags{}, features{}, featureSupport{}, intelFeatures{}, intelSupport{};
    DisplayTiming timing;
    uint32_t reserved[16]{};
};
struct Primaries {
    uint32_t size{sizeof(Primaries)};
    uint8_t version{};
    double coordinates[8]{};
};
struct Format {
    uint32_t size{sizeof(Format)};
    uint8_t version{};
    uint32_t bits{};
    bool floatingPoint{};
    uint32_t encoding{}, colorSpace{}, colorModel{};
    Primaries primaries;
    double maxBrightness{}, minBrightness{};
};
struct Sample { double red{}, green{}, blue{}; };
struct Cube {
    uint32_t size{sizeof(Cube)};
    uint8_t version{};
    uint32_t samplesPerChannel{};
    Sample* samples{};
};
struct Curve {
    uint32_t size{sizeof(Curve)};
    uint8_t version{};
    uint32_t sampling{}, count{}, channels{};
    double* samples{};
    double* positions{};
};
static_assert(sizeof(Curve) == 40);
struct Block {
    uint32_t size{sizeof(Block)};
    uint8_t version{};
    uint32_t id{}, type{};
    alignas(8) std::byte configuration[128]{};
};
struct Pipeline {
    uint32_t size{sizeof(Pipeline)};
    uint8_t version{};
    uint32_t query{};
    Format input, output;
    uint32_t count{};
    Block* blocks{};
};
struct SetPipeline {
    uint32_t size{sizeof(SetPipeline)};
    uint8_t version{};
    uint32_t operation{2};  // CTL_PIXTX_CONFIG_OPERTAION_TYPE_SET_CUSTOM
    uint32_t flags{};
    uint32_t count{1};
    Block* blocks{};
};
static_assert(sizeof(SetPipeline) == 32);
static_assert(sizeof(DisplayProperties) == 200 && offsetof(DisplayProperties, flags) == 48);
static_assert(sizeof(Format) == 120 && sizeof(Pipeline) == 272 && sizeof(Block) == 144);

class Reader {
public:
    Reader() {
        library_ = LoadLibraryExW(L"ControlLib.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library_) return;
        const auto init = Export<uint32_t(*)(IgclInit*, void**)>("ctlInit");
        close_ = Export<decltype(close_)>("ctlClose");
        adapters_ = Export<Enumerate>("ctlEnumerateDevices");
        displays_ = Export<Enumerate>("ctlEnumerateDisplayOutputs");
        properties_ = Export<decltype(properties_)>("ctlGetDisplayProperties");
        get_ = Export<decltype(get_)>("ctlPixelTransformationGetConfig");
        set_ = Export<decltype(set_)>("ctlPixelTransformationSetConfig");
        if (!init || !close_ || !adapters_ || !displays_ || !properties_ || !get_) return;
        IgclInit args;
        args.flags = 0;
        if (init(&args, &session_) != 0) session_ = nullptr;
    }
    ~Reader() { if (session_) close_(session_); if (library_) FreeLibrary(library_); }
    Reader(const Reader&) = delete;

    std::vector<Sample> Read(UINT32 target, bool* factoryDefault = nullptr) const {
        if (factoryDefault) *factoryDefault = false;
        void* active{};
        Block block;
        if (!Resolve(target, active, block)) return {};
        Cube cube;
        std::memcpy(&cube, block.configuration, sizeof(cube));
        std::vector<Sample> samples(sampleCount);
        cube.size = sizeof(cube);
        cube.samples = samples.data();
        std::memcpy(block.configuration, &cube, sizeof(cube));
        Pipeline query;
        query.query = 1;  // CTL_PIXTX_CONFIG_QUERY_TYPE_CURRENT
        query.blocks = &block;
        query.count = 1;
        const auto expected = block.id;
        const uint32_t status = get_(active, &query);
        if (query.count != 1 || block.id != expected || block.type != 2) return {};
        if (status != 0) {
            // On the characterized SDR panel, this status follows a 3D-block reset.
            if (factoryDefault && status == 0x4800000f && !ReadRgbCurve(target).empty()) *factoryDefault = true;
            return {};
        }
        return samples;
    }

    std::vector<double> ReadRgbCurve(UINT32 target) const {
        void* active{};
        Block block;
        if (!Resolve(target, active, block, 1)) return {};
        Curve curve;
        std::memcpy(&curve, block.configuration, sizeof(curve));
        std::vector<double> samples(3 * curveCount);
        curve.size = sizeof(curve);
        curve.samples = samples.data();
        curve.positions = nullptr;
        std::memcpy(block.configuration, &curve, sizeof(curve));
        Pipeline query;
        query.query = 1;
        query.blocks = &block;
        query.count = 1;
        const auto expected = block.id;
        if (get_(active, &query) != 0 || query.count != 1 || block.id != expected || block.type != 1) return {};
        return samples;
    }

    uint32_t WriteRgbCurve(UINT32 target, std::vector<double> samples) const {
        void* active{};
        Block block;
        if (!set_ || samples.size() != 3 * curveCount || !Resolve(target, active, block, 1)) return UINT32_MAX;
        Curve curve;
        std::memcpy(&curve, block.configuration, sizeof(curve));
        curve.size = sizeof(curve);
        curve.samples = samples.data();
        curve.positions = nullptr;
        std::memcpy(block.configuration, &curve, sizeof(curve));
        SetPipeline set;
        set.blocks = &block;
        return set_(active, &set);
    }

    bool HasSetter() const { return set_ != nullptr; }

    uint32_t Write(UINT32 target, std::vector<Sample> samples) const {
        void* active{};
        Block block;
        if (!set_ || samples.size() != sampleCount || !Resolve(target, active, block)) return UINT32_MAX;
        Cube cube;
        std::memcpy(&cube, block.configuration, sizeof(cube));
        cube.size = sizeof(cube);
        cube.samples = samples.data();
        std::memcpy(block.configuration, &cube, sizeof(cube));
        SetPipeline set;
        set.blocks = &block;
        return set_(active, &set);
    }

    uint32_t RestoreDefault(UINT32 target) const {
        void* active{};
        Block block;
        if (!set_ || !Resolve(target, active, block)) return UINT32_MAX;
        SetPipeline set;
        set.operation = 1;  // CTL_PIXTX_CONFIG_OPERTAION_TYPE_RESTORE_DEFAULT
        set.blocks = &block;
        return set_(active, &set);
    }

    inline static constexpr size_t sampleCount = 17 * 17 * 17;
    inline static constexpr size_t curveCount = 2049;

private:
    bool Resolve(UINT32 target, void*& active, Block& result, uint32_t type = 2) const {
        if (!session_) return false;
        for (const auto adapter : List(adapters_, session_)) {
            for (const auto display : List(displays_, adapter)) {
                DisplayProperties current;
                if (properties_(display, &current) != 0 || current.type != 1 ||
                    (current.flags & 3) != 3 || current.id.windowsId != target) continue;
                if (active) return false;
                active = display;
            }
        }
        if (!active) return false;
        Pipeline query;
        std::array<Block, 32> blocks{};
        query.blocks = blocks.data();
        if (get_(active, &query) != 0 || !query.count || query.count > blocks.size() ||
            get_(active, &query) != 0 || query.count > blocks.size()) return false;
        bool found{};
        for (UINT32 i = 0; i < query.count; ++i) {
            const auto& block = blocks[i];
            if (block.type != type) continue;
            if (block.size != sizeof(Block)) return false;
            if (type == 1) {
                Curve curve;
                std::memcpy(&curve, block.configuration, sizeof(curve));
                // The other 1D LUT is the single-channel sRGB linearizer.
                if (curve.channels != 3) continue;
                if ((curve.size && curve.size != sizeof(Curve)) || curve.sampling != 0 || curve.count != curveCount) return false;
            } else {
                Cube cube;
                std::memcpy(&cube, block.configuration, sizeof(cube));
                if ((cube.size && cube.size != sizeof(Cube)) || cube.samplesPerChannel != 17) return false;
            }
            if (found) return false;
            result = block;
            found = true;
        }
        return found;
    }

    using Enumerate = uint32_t(*)(void*, uint32_t*, void**);
    template<class Fn> Fn Export(const char* name) const {
        return reinterpret_cast<Fn>(GetProcAddress(library_, name));
    }
    static std::vector<void*> List(Enumerate enumerate, void* parent) {
        uint32_t count{};
        if (enumerate(parent, &count, nullptr) != 0 || !count || count > 64) return {};
        std::vector<void*> list(count);
        if (enumerate(parent, &count, list.data()) != 0 || count > list.size()) return {};
        list.resize(count);
        return list;
    }
    HMODULE library_{};
    void* session_{};
    uint32_t(*close_)(void*){};
    uint32_t(*properties_)(void*, DisplayProperties*){};
    uint32_t(*get_)(void*, Pipeline*){};
    uint32_t(*set_)(void*, SetPipeline*){};
    Enumerate adapters_{}, displays_{};
};

inline std::vector<Sample> ParseFactoryLut(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto length = file.tellg();
    if (length <= 0 || length > 512 * 1024) return {};
    std::string contents(static_cast<size_t>(length), '\0');
    file.seekg(0);
    if (!file.read(contents.data(), length)) return {};
    constexpr std::string_view open = "<GMP_Feature>";
    const auto start = contents.find(open), end = contents.find("</GMP_Feature>", start);
    if (start == contents.npos || end == contents.npos) return {};
    auto at = start + open.size();
    const auto skip = [&] {
        while (at < end && std::string_view(" ,\t\r\n").find(contents[at]) != std::string_view::npos) ++at;
    };
    std::vector<Sample> samples(Reader::sampleCount);
    for (auto& sample : samples) {
        for (auto* component : {&sample.red, &sample.green, &sample.blue}) {
            skip();
            unsigned expected{};
            const auto parsed = std::from_chars(contents.data()+at, contents.data()+end, expected);
            if (parsed.ec != std::errc{} || expected > 4095) return {};
            *component = expected / 4095.0;
            at = parsed.ptr - contents.data();
        }
    }
    skip();
    return at == end ? samples : std::vector<Sample>{};
}

inline bool Matches(const std::vector<Sample>& actual, const std::vector<Sample>& factory) {
    if (actual.size() != Reader::sampleCount || factory.size() != actual.size()) return false;
    const auto same = [](double live, double known) {
        // The factory file has 12-bit codes, while the driver readback rounds to 10 bits.
        return std::isfinite(live) && live >= 0 && live <= 1 &&
               std::abs(std::lround(live * 1024) - std::lround(known * 1024)) <= 1;
    };
    for (size_t i = 0; i < actual.size(); ++i)
        if (!same(actual[i].red, factory[i].red) || !same(actual[i].green, factory[i].green) ||
            !same(actual[i].blue, factory[i].blue)) return false;
    return true;
}

inline constexpr std::wstring_view factoryGamutModes[]{
    L"sRGB", L"Photo P3-D65", L"Cinema P3-D65", L"Cinema P3-DCI", L"Graphic design P3-D50", L"BT.709-BT.1886",
    L"BT.601 SMPTE-C", L"BT.601 SMPTE-C 9300K", L"BT.601 EBU", L"Photographic printing Adobe RGB-D65", L"Game enhancement", L"Magic P3"
};

inline constexpr wchar_t nativeGamut[] = L"Native gamut";

inline bool IsFactoryGamut(std::wstring_view label) {
    return label == nativeGamut || std::find(std::begin(factoryGamutModes), std::end(factoryGamutModes), label) != std::end(factoryGamutModes);
}

inline bool HasBundledCalibration(std::wstring_view panel) {
    constexpr wchar_t hardwareId[] = L"#EDO4179#4&2c7f9254&0&UID8388688#";
    return panel.find(hardwareId) != panel.npos;
}

inline constexpr uint16_t bundledCalibration[][3 * Reader::sampleCount] = {
#include "NativeFactoryGamutSamples.inc"
};
static_assert(std::size(bundledCalibration) == std::size(factoryGamutModes));

inline std::vector<Sample> BundledSamples(size_t mode) {
    if (mode >= std::size(bundledCalibration)) return {};
    std::vector<Sample> samples(Reader::sampleCount);
    const auto& data = bundledCalibration[mode];
    for (size_t i = 0; i < samples.size(); ++i) {
        samples[i] = {data[3 * i] / 4095.0, data[3 * i + 1] / 4095.0, data[3 * i + 2] / 4095.0};
    }
    return samples;
}

struct FactoryProfile {
    std::wstring label;
    std::filesystem::path file;
    bool bundled{};

    bool Available() const { return bundled || !file.empty(); }

    std::vector<Sample> SamplesFor(std::wstring_view requested) const {
        if (!bundled) return ParseFactoryLut(FileFor(requested));
        const auto found = std::find(std::begin(factoryGamutModes), std::end(factoryGamutModes), requested);
        return BundledSamples(static_cast<size_t>(found - std::begin(factoryGamutModes)));
    }

    std::filesystem::path FileFor(std::wstring_view requested) const {
        const auto found = std::find(std::begin(factoryGamutModes), std::end(factoryGamutModes), requested);
        if (file.empty() || found == std::end(factoryGamutModes)) return {};
        auto name = file.filename().wstring();
        name.resize(name.find_last_of(L'_') + 1);
        return file.parent_path() / (name + std::to_wstring(found - std::begin(factoryGamutModes)) + L".xml");
    }
};

inline FactoryProfile NativeProfile(bool bundled = false) {
    if (bundled) return {nativeGamut, {}, true};
    wchar_t system[MAX_PATH]{};
    const auto length = GetSystemDirectoryW(system, static_cast<UINT>(std::size(system)));
    if (!length || length >= std::size(system)) return {};
    auto file = std::filesystem::path(system) / L"spool" / L"drivers" / L"color" /
                L"AAWCBB5819800189_display_factory_calibration_0.xml";
    if (ParseFactoryLut(file).empty()) return {};
    return {nativeGamut, std::move(file)};
}

inline FactoryProfile Identify(const std::vector<Sample>& cube, bool bundled = false) {
    if (cube.empty()) return {};
    if (bundled) {
        FactoryProfile match;
        for (size_t i = 0; i < std::size(factoryGamutModes); ++i) {
            if (!Matches(cube, BundledSamples(i))) continue;
            if (match.Available()) return {};
            match = {std::wstring(factoryGamutModes[i]), {}, true};
        }
        if (match.Available()) return match;
    }
    wchar_t system[MAX_PATH]{};
    const auto length = GetSystemDirectoryW(system, static_cast<UINT>(std::size(system)));
    if (!length || length >= std::size(system)) return {};
    const auto color = std::filesystem::path(system) / L"spool" / L"drivers" / L"color";
    FactoryProfile result;
    for (size_t index = 0; index < std::size(factoryGamutModes); ++index) {
        const auto pattern = color / (L"*_display_factory_calibration_" + std::to_wstring(index) + L".xml");
        WIN32_FIND_DATAW file{};
        const HANDLE files = FindFirstFileW(pattern.c_str(), &file);
        if (files == INVALID_HANDLE_VALUE) continue;
        bool ambiguous = false;
        do {
            if (file.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            const auto path = color / file.cFileName;
            if (!Matches(cube, ParseFactoryLut(path))) continue;
            if (!result.label.empty()) { ambiguous = true; break; }
            result = {std::wstring(factoryGamutModes[index]), path};
        } while (FindNextFileW(files, &file));
        FindClose(files);
        if (ambiguous) return {};
    }
    return result;
}

inline std::wstring Read(UINT32 target, bool* writable = nullptr) {
    Reader driver;
    const auto factory = Identify(driver.Read(target));
    if (writable) *writable = driver.HasSetter() && !factory.file.empty() &&
        !ParseFactoryLut(factory.FileFor(factory.label == L"sRGB" ? L"Photo P3-D65" : L"sRGB")).empty();
    return factory.label;
}

}

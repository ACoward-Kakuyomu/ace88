#include "audio_resampler.h"
#include "host_clock.h"
#include "rom_files.h"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string_view>

namespace {

using namespace ace88;
using namespace ace88::frontend;

void expect(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

void audioResampling()
{
    constexpr int inputRate = Machine::audioSampleRate;
    constexpr int beepHz = inputRate / 32;
    for (int rate : {44'100, 48'000, 96'000}) {
        const int inaudible = rate / 2 + 6000;
        std::vector<StereoSample> input(inputRate / 8);
        for (std::size_t i = 0; i < input.size(); ++i) {
            const double t = static_cast<double>(i) / inputRate;
            input[i] = {static_cast<std::int16_t>(i % 32 < 16 ? 8000 : -8000),
                        static_cast<std::int16_t>(
                            8000 * std::sin(2 * std::numbers::pi * 1000 * t) +
                            12000 * std::sin(2 * std::numbers::pi * inaudible * t))};
        }

        AudioResampler resampler(rate);
        std::vector<StereoSample> whole, part, split;
        resampler.convert(input, whole);
        const auto expected = input.size() * rate / inputRate;
        expect(whole.size() <= expected && whole.size() + rate / 500 >= expected,
               "Playback uses the host rate with at most 2 ms of filter lookahead");
        const auto amplitude = [&](int hz, std::int16_t StereoSample::*channel) {
            double real = 0, imaginary = 0;
            const int count = rate / 10;
            for (int i = 0; i < count; ++i) {
                const double angle = 2 * std::numbers::pi * hz * i / rate;
                const double sample = whole[rate / 100 + i].*channel;
                real += sample * std::cos(angle);
                imaginary += sample * std::sin(angle);
            }
            return 2 * std::hypot(real, imaginary) / count;
        };
        expect(std::abs(amplitude(1000, &StereoSample::right) - 8000) < 80 &&
                   amplitude(beepHz, &StereoSample::left) > 10'000 &&
                   amplitude(3 * beepHz, &StereoSample::left) > 3300,
               "Resampling preserves a 1 kHz tone and the in-band square-wave harmonics");
        expect(amplitude(rate - inaudible, &StereoSample::right) < 12,
               "An above-Nyquist tone folds back at less than -60 dB");
        if (rate < 50'000) {
            expect(amplitude(rate - beepHz * 5, &StereoSample::left) < 20,
                   "The square wave's fifth harmonic does not fold into the audible band");
        }
        expect(amplitude(1000, &StereoSample::left) < 5 &&
                   amplitude(beepHz, &StereoSample::right) < 5,
               "Left and right channels stay independent");

        resampler.reset();
        const std::span<const StereoSample> source(input);
        for (std::size_t offset = 0; offset < input.size();) {
            const auto chunk = source.subspan(offset).first(std::min(137u + offset % 83, input.size() - offset));
            resampler.convert(chunk, part);
            split.insert(split.end(), part.begin(), part.end());
            offset += chunk.size();
        }
        expect(whole == split, "Arbitrary PCM chunks preserve the filter history and exact rate phase");
        resampler.reset();
        std::ranges::fill(input, StereoSample{});
        resampler.convert(input, part);
        expect(part.size() == whole.size() &&
                   std::ranges::all_of(part, [](auto sample) { return sample == StereoSample{}; }),
               "Reset clears the phase and old PCM before playback resumes");
    }
    for (const auto rate : {44'100, 48'000, 96'000, inputRate, 192'000}) {
        AudioResampler reference(rate), limited(rate);
        std::vector<StereoSample> input(931), whole, truncated;
        for (int i = 0; i < static_cast<int>(input.size()); ++i) {
            input[i] = {static_cast<std::int16_t>(289 * i % 30000 - 15000),
                        static_cast<std::int16_t>(113 * i % 28000 - 14000)};
        }
        const std::span<const StereoSample> source(input);
        for (std::size_t offset = 0; offset < source.size();) {
            const auto chunk = source.subspan(offset).first(std::min<std::size_t>(143, source.size() - offset));
            const std::size_t limit = (offset / 143 % 3) * 9;
            reference.convert(chunk, whole);
            limited.convert(chunk, truncated, limit);
            expect(std::ranges::equal(truncated, std::span(whole).first(std::min(limit, whole.size()))),
                   "Dropping output gives the same retained samples as truncation");
            offset += chunk.size();
        }
        reference.convert(input, whole);
        limited.convert(input, truncated);
        expect(whole == truncated, "Discards preserve phase and history when output resumes");
    }
    const std::vector<StereoSample> constant(inputRate / 100, {8000, -12'000});
    std::vector<StereoSample> output;
    AudioResampler(inputRate).convert(constant, output);
    expect(output == constant, "PCM passes through at the native rate");
    AudioResampler(192'000).convert(constant, output);
    expect(output.size() > constant.size() &&
               std::ranges::all_of(std::span(output).subspan(192),
                                   [&](auto sample) { return sample == constant.front(); }),
           "Upsampling preserves the steady-state levels of both channels");
}

void write(const std::filesystem::path& path, std::span<const std::uint8_t> bytes)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size())) {
        throw std::runtime_error("Test fixture could not be written");
    }
}

bool rejected(const RomSource& source)
{
    try {
        static_cast<void>(loadRoms(source));
        return false;
    } catch (const std::runtime_error&) {
        return true;
    }
}

void verifyPacked(const std::filesystem::path& base, std::span<const std::uint8_t> bytes,
                  const std::filesystem::path& fa)
{
    const auto split = loadRoms({RomLayout::Fa, fa, base/"custom.fnt"});
    const auto full = loadRoms({RomLayout::P88sr, base/"full.rom", base/"custom.fnt", fa/"kanji1.rom"});
    const auto shortRom = loadRoms({RomLayout::P88sr, base/"short.rom"});
    expect(full.n88 == split.n88 && full.expansion == split.expansion && full.disk == split.disk &&
           full.n && full.n->front() == bytes[0x16000] && (*full.n)[0x5fff] == bytes[0x1bfff] &&
           (*full.n)[0x6000] == bytes[0x8000] && full.n->back() == bytes[0x9fff] &&
           full.font && full.font->front() == bytes[0x14000] && !shortRom.n,
           "P88SR forwards every bank and uses only the first 2 KiB of the disk area");
    expect(split.kanji1 && full.kanji1 && *split.kanji1 == *full.kanji1 &&
           (*split.kanji1)[0x1000] == 0x76 && split.font == full.font && !shortRom.kanji1,
           "A separate display font preserves both automatic and explicit Kanji ROM input");
}

void verifyPbios(const std::filesystem::path& pbios, std::span<const std::uint8_t> bytes)
{
    write(pbios/"n88.rom", bytes.first(0x8000));
    write(pbios/"disk.rom", bytes.subspan(0x14000, 0x7FF));
    expect(rejected({RomLayout::Pbios, pbios}), "Reject short sub ROM");
    write(pbios/"disk.rom", bytes.subspan(0x14000, 0x800));
    const auto compatible = loadRoms({RomLayout::Pbios, pbios});
    expect(compatible.n88 && std::ranges::equal(*compatible.n88, bytes.first(0x8000)) &&
           compatible.disk && std::ranges::equal(std::get<ace88::DiskSubsystem::FaRom>(*compatible.disk),
                                                  bytes.subspan(0x14000, 0x800)) &&
           !compatible.n && !compatible.expansion[0], "pbios pair needs no expansion ROM");
}

void verifyOptionalKanjiAndDictionary(const std::filesystem::path& base, std::span<const std::uint8_t> bytes)
{
    const auto japanese = base / "ma-japanese-aliases";
    std::filesystem::create_directories(japanese);
    write(japanese / "n88.rom", bytes.first(0x8000));
    write(japanese / "n88sub.rom", bytes.subspan(0x14000, 0x800));
    const std::vector<std::uint8_t> kanji2(0x20000, 0x52), dictionary(0x80000, 0x94);
    write(japanese / "kanji2.rom", kanji2);
    write(japanese / "n88jisho.rom", dictionary);
    const auto japaneseRoms = loadRoms({RomLayout::Ma, japanese});
    expect(japaneseRoms.kanji2 && std::ranges::equal(*japaneseRoms.kanji2, kanji2) &&
           japaneseRoms.dictionary && std::ranges::equal(*japaneseRoms.dictionary, dictionary),
           "Load the optional level 2 and dictionary ROMs from the selected directory");
    expect(!japaneseRoms.font, "The level 2 ROM is not an ANK font source");
    write(japanese / "kanji2.rom", std::span(kanji2).first(1));
    expect(!loadRoms({RomLayout::Ma, japanese}).kanji2, "An invalid optional level 2 ROM is absent");
    write(japanese / "kanji2.rom", kanji2);
    write(japanese / "n88jisho.rom", std::span(dictionary).first(1));
    expect(!loadRoms({RomLayout::Ma, japanese}).dictionary, "An invalid optional dictionary ROM is absent");
}

void verifyAutomaticFont(const std::filesystem::path& base, std::span<const std::uint8_t> bytes,
                         const std::filesystem::path& fa, const RomImages& split)
{
    const auto fullPath = base / "full.rom";
    const auto badPath = base / "bad.rom";
    const auto m88 = base / "m88";
    std::filesystem::create_directories(m88);
    const auto m88Rom = m88 / "PC88.rom";
    const auto m88Font = m88 / "font.rom";
    write(m88Rom, bytes);
    write(m88Font, bytes.subspan(0x14000, 0x1800));
    std::filesystem::remove(m88/"n88knj1.rom");
    expect(!loadRoms({RomLayout::P88sr, m88Rom}).font && rejected({RomLayout::P88sr, fullPath, m88Font}),
           "Ignore an invalid automatic font and reject an invalid explicit font");
    write(m88/"n88knj1.rom", *split.kanji1);
    expect(loadRoms({RomLayout::P88sr, m88Rom}).font == split.font,
           "An invalid automatic font falls back to the local Kanji ROM");
    const auto explicitKanji = loadRoms({RomLayout::P88sr, m88Rom, {}, fa/"kanji1.rom"});
    expect(explicitKanji.font == split.font,
           "An explicitly selected Kanji ROM supplies the ANK font");
    for (const auto size : {0x7FF, 0x801, 0x17FF, 0x1801}) {
        write(badPath, bytes.first(size));
        expect(rejected({RomLayout::P88sr, fullPath, badPath}), "Reject unsupported font sizes");
    }
}

void verifySplitDiskRom(const std::filesystem::path& base, std::span<const std::uint8_t> bytes,
                        const RomImages& split)
{
    const auto ma = base / "ma-split";
    std::filesystem::create_directories(ma);
    write(ma / "n88.rom", bytes.first(0x8000));
    std::filesystem::remove(ma / "disk.rom");
    write(ma / "n88sub.rom", bytes.subspan(0x14000, 0x2000));
    expect(!rejected({RomLayout::Fa, ma}), "Accept an 8 KiB sub ROM under the QUASI88 name");
    const auto maRoms = loadRoms({RomLayout::Fa, ma});
    auto twoHd = ace88::D88Image::blank();
    twoHd[0x1B] = 0x20;
    const auto defaultMachine = std::make_unique<Machine>(MachineConfig{}, maRoms);
    expect(!defaultMachine->mountD88(0, twoHd), "An 8 KiB split disk ROM still uses 2D by default");
    const MachineConfig maConfig{.model = MachineModel::Ma};
    const auto maMachine = std::make_unique<Machine>(maConfig, maRoms);
    expect(maMachine->mountD88(0, twoHd), "Explicit MA with an 8 KiB split disk ROM accepts 2HD");
    const auto maWithFaRom = std::make_unique<Machine>(maConfig, split);
    expect(!maWithFaRom->mountD88(0, twoHd), "MA with a 2 KiB disk ROM keeps its 2D controller");
    write(ma / "disk.rom", bytes.subspan(0x14000, 0x801));
    expect(rejected({RomLayout::Fa, ma}), "Report an invalid preferred disk.rom even beside a valid alias");
}

void roms()
{
    std::filesystem::create_directories("m6-test-fixtures/fa");
    std::filesystem::create_directories("m6-test-fixtures/pbios");
    const std::filesystem::path base = "m6-test-fixtures";
    const auto fa = base / "fa";
    const auto pbios = base / "pbios";
    std::vector<std::uint8_t> blob(0x1C000);
    constexpr std::array ranges{0x0000,0x8000,0xA000,0xC000,0xE000,0x10000,0x12000,0x14000,0x14800,0x16000,0x1C000};
    for (unsigned i = 0; i < ranges.size() - 1; ++i) {
        std::fill(blob.begin() + ranges[i], blob.begin() + ranges[i + 1], 0x21 + i);
    }
    const auto bytes = std::span(blob);
    write(fa/"n88.rom", bytes.first(0x8000));
    write(fa/"n80.rom", bytes.subspan(0x8000, 0x8000));
    for (unsigned i=0; i<4; ++i) {
        write(fa/("n88_" + std::to_string(i) + ".rom"), bytes.subspan(0xC000 + i*0x2000, 0x2000));
    }
    write(fa/"disk.rom", bytes.subspan(0x14000, 0x800));
    std::vector<std::uint8_t> kanji(0x20000);
    kanji[0x1000] = 0x76;
    kanji[0x17FF] = 0xAE;
    write(fa/"kanji1.rom", kanji);
    const auto split = loadRoms({RomLayout::Fa, fa});
    expect(split.n88 && split.n && split.disk && split.font && split.kanji1 &&
           std::ranges::equal(*split.kanji1, kanji) &&
           (*split.font)[0] == 0x76 && split.font->back() == 0xAE,
           "FA primary, optional slots, and ANK extraction");
    write(base/"custom.fnt", bytes.subspan(0x14000, 0x800));
    const auto fullPath = base/"full.rom";
    const auto shortPath = base/"short.rom";
    const auto badPath = base/"bad.rom";
    write(fullPath, bytes);
    write(shortPath, bytes.first(0x16000));
    verifyPacked(base, bytes, fa);
    verifyAutomaticFont(base, bytes, fa, split);
    for (const auto size : {0x15FFF, 0x16001, 0x1BFFF}) {
        write(badPath, bytes.first(size));
        expect(rejected({RomLayout::P88sr, badPath}), "Reject invalid combined sizes");
    }
    verifyPbios(pbios, bytes);

    verifySplitDiskRom(base, bytes, split);
    verifyOptionalKanjiAndDictionary(base, bytes);

    const auto rhythmPath = base / "rhythm.rom";
    const auto overridePath = base / "alternate-rhythm.rom";
    std::filesystem::remove(rhythmPath);
    expect(!loadOptionalRhythmRom(base, {}), "A missing default rhythm ROM is optional");
    const RhythmRom rhythm{0x41};
    const RhythmRom alternate{0x52};
    write(rhythmPath, rhythm);
    write(overridePath, alternate);
    expect(loadOptionalRhythmRom(base, {}) == rhythm, "Load rhythm.rom from the default ROM directory");
    expect(loadOptionalRhythmRom(base, overridePath) == alternate, "An explicit rhythm ROM wins over the default");
    try {
        loadOptionalRhythmRom(base, base / "absent-rhythm.rom");
        expect(false, "A missing explicit rhythm ROM must fail even with a valid default");
    } catch (const std::runtime_error&) {
    }
    write(rhythmPath, std::span(rhythm).first(1));
    expect(loadOptionalRhythmRom(base, overridePath) == alternate, "An override bypasses an invalid default");
    try {
        loadOptionalRhythmRom(base, {});
        expect(false, "An invalid default rhythm ROM must fail size validation");
    } catch (const std::runtime_error&) {
    }
}

void romDiscovery()
{
    const std::filesystem::path root = "m6-test-fixtures/rom-layout-discovery";
    const auto pair = root / "pair";
    std::filesystem::create_directories(pair);
    std::filesystem::create_directories(root / "FA");
    std::filesystem::create_directories(root / "MA");
    std::filesystem::create_directories(root / "pbios");
    expect(findRomSources(root / "missing").empty(), "A missing ROM directory has no candidates");

    const std::vector<std::uint8_t> main(0x8000, 0x42), disk(0x800, 0x53), packed(0x16000, 0x64);
    write(pair / "n88.rom", main);
    write(pair / "disk.rom", disk);
    write(pair / "font.rom", disk);
    const auto minimal = findRomSources(pair);
    expect(minimal.size() == 1 && minimal.front().layout == RomLayout::Fa &&
           minimal.front().path == pair, "A minimal split pair is a standard ROM set");
    const auto minimalRoms = loadRoms(minimal.front());
    expect(minimalRoms.font && !minimalRoms.n && !minimalRoms.expansion[0],
           "Missing optional ROMs do not change the layout of a split pair");

    write(root / "PC88.rom", packed);
    write(root / "n88.rom", main);
    std::filesystem::remove(root / "disk.rom");
    std::filesystem::remove(root / "n88sub.rom");
    try {
        findRomSources(root);
        expect(false, "An incomplete split pair must block packed fallback");
    } catch (const std::runtime_error& error) {
        expect(std::string_view(error.what()).find("n88sub.rom") != std::string_view::npos,
               "Name the missing sub CPU ROM");
    }
    expect(rejected({RomLayout::Fa, root}), "Explicit split loading also requires the sub CPU ROM");
    std::filesystem::remove(root / "n88.rom");
    write(root / "n88sub.rom", disk);
    try {
        findRomSources(root);
        expect(false, "A lone QUASI88 sub ROM must block packed fallback");
    } catch (const std::runtime_error& error) {
        expect(std::string_view(error.what()).find("n88.rom") != std::string_view::npos, "Name the missing N88 ROM");
    }
    std::filesystem::remove(root / "n88sub.rom");
    const auto packedSources = findRomSources(root);
    expect(!packedSources.empty() && packedSources[0].layout == RomLayout::P88sr &&
           loadRoms(packedSources[0]).n88->front() == 0x64, "A directory without a split pair can use PC88.rom");

    write(root / "n88.rom", main);
    write(root / "disk.rom", disk);
    write(root / "font.rom", disk);
    write(root / "n88_3.rom", std::vector<std::uint8_t>(0x2000, 0x75));
    write(root / "FA/n88.rom", main);
    write(root / "FA/n88sub.rom", disk);
    write(root / "FA/n88n.rom", main);
    write(root / "MA/n88.rom", main);
    write(root / "MA/disk.rom", std::vector<std::uint8_t>(0x2000, 0x96));
    write(root / "pbios/n88.rom", main);
    write(root / "pbios/disk.rom", disk);
    const auto sources = findRomSources(root);
    expect(sources.size() == 4, "A complete split pair takes precedence over PC88.rom");
    expect(sources[0].layout == RomLayout::Fa && sources[0].path == root &&
           sources[1].layout == RomLayout::Fa && sources[1].path == root / "FA" &&
           sources[2].layout == RomLayout::Fa && sources[2].path == root / "pbios" &&
           sources[3].layout == RomLayout::Ma && sources[3].path == root / "MA",
           "The pbios directory is still a standard split candidate during discovery");
    for (const auto model : {MachineModel::Fa, MachineModel::Ma}) {
        const auto preferred = findRomSources(root, model);
        const auto& expected = sources[model == MachineModel::Ma ? 3 : 1];
        expect(preferred.size() == 1 && preferred.front().path == expected.path &&
               preferred.front().layout == expected.layout,
               "An explicit model prefers its ROM subdirectory");
    }
    const auto fallback = findRomSources(pair, MachineModel::Ma);
    expect(fallback.size() == 1 && fallback.front().layout == RomLayout::Fa &&
           fallback.front().path == pair, "An unavailable preferred ROM set leaves the normal fallback available");
    write(root / "n88sub.rom", std::vector<std::uint8_t>(0x800, 0x96));
    write(root / "n88ext3.rom", std::vector<std::uint8_t>(0x2000, 0x96));
    const auto split = loadRoms(sources[0]);
    expect(split.disk && std::get<ace88::DiskSubsystem::FaRom>(*split.disk).front() == 0x53 &&
           split.font && split.font->front() == 0x53 && split.expansion[3] &&
           split.expansion[3]->front() == 0x75 && !split.n && !split.expansion[0],
           "Traditional names win when both sub ROM names are present");
    write(root / "FA/n80.rom", std::vector<std::uint8_t>(0x8000, 0x96));
    write(root / "FA/n88ext0.rom", disk);
    write(root / "FA/n88_0.rom", std::vector<std::uint8_t>(0x2000, 0x75));
    std::string diagnostics;
    const auto quasi = loadRoms(sources[1], &diagnostics);
    expect(quasi.n && quasi.n->front() == 0x42 && quasi.expansion[0] &&
           quasi.expansion[0]->front() == 0x75 && diagnostics.find("n88ext0.rom") != std::string::npos,
           "QUASI88 names take priority and an invalid optional ROM falls back to its alias");
}

void timing()
{
    HostClock clock(5'000'000);
    for (unsigned i = 0; i < 1000; ++i) {
        const auto start = 5'000'000ULL + 100'001ULL * i;
        expect(!clock.advance(start + 100'001), "Small intervals advance without rebasing");
        expect(clock.tickAt(start - 1) == (start - 5'000'000) * Machine::ticksPerSecond / 1'000'000'000,
               "Stale input is clamped to the interval start");
        expect(clock.tickAt(start + 30'001) == (start - 5'000'000 + 30'001) * Machine::ticksPerSecond / 1'000'000'000,
               "Event tick includes previous fractional carry");
        clock.finish();
    }
    const auto before = clock.endTick();
    expect(clock.advance(8'000'000'000) && clock.endTick() == before + Machine::ticksPerSecond / 10,
           "Catch-up after a long stop is limited to 100 ms");
    clock.finish();
    const auto pausedAt = clock.endTick();
    clock.resume(12'000'000'000);
    expect(clock.endTick() == pausedAt &&
           !clock.advance(12'001'000'000) && clock.endTick() == pausedAt + Machine::ticksPerSecond / 1000,
           "Time spent in a disk dialog does not advance the guest clock");

    const auto fastTick = pausedAt + 15 * Machine::ticksPerSecond;
    HostClock resumed(13'000'000'000, fastTick);
    expect(resumed.endTick() == fastTick &&
           !resumed.advance(13'004'000'000) &&
           resumed.tickAt(13'002'000'000) == fastTick + Machine::ticksPerSecond / 500 &&
           resumed.endTick() == fastTick + Machine::ticksPerSecond / 250,
           "Normal pacing resumes at the guest tick reached during full speed");
}

std::vector<std::uint8_t> iplDisk(bool highDensity = false)
{
    const unsigned sectors = highDensity ? 26 : 16;
    auto data = D88Image::blank(highDensity);
    const auto header = data.size();
    data[0x1A] = 0x10;
    const auto put = [&](unsigned offset, unsigned value, unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            data[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
        }
    };
    for (unsigned side = 0; side < 2; ++side) {
        const bool fm = highDensity && side == 0;
        const unsigned sectorBytes = fm ? 128 : 256;
        const unsigned record = 16 + sectorBytes;
        const auto track = static_cast<unsigned>(data.size());
        data.resize(track + record * sectors);
        put(0x20 + 4 * side, track, 4);
        for (unsigned i = 0; i < sectors; ++i) {
            const auto sector = track + record * i;
            data[sector + 1] = static_cast<std::uint8_t>(side);
            data[sector + 2] = static_cast<std::uint8_t>(i + 1);
            data[sector + 3] = fm ? 0 : 1;
            data[sector + 4] = sectors;
            data[sector + 6] = fm ? 0x40 : 0;
            put(sector + 14, sectorBytes, 2);
        }
    }
    put(0x1C, static_cast<unsigned>(data.size()), 4);
    // LD A,5Ah; LD (9000h),A; JR $. Reaching this marker proves execution.
    const std::uint8_t code[]{0x3E, 0x5A, 0x32, 0, 0x90, 0x18, 0xFE};
    std::ranges::copy(code, data.begin() + header + 16);
    return data;
}

void bootReady()
{
    RomImages roms;
    const std::uint8_t main[]{0x3E,0x91,0xD3,0xFF,0xDB,0xFC,0x32,0,0x90,0xC3,4,0};
    const std::uint8_t sub[]{0x3E,0x91,0xD3,0xFF,0x3E,4,0xD3,0xFB,0xAF,0xD3,0xFB,
                             0xDB,0xFB,0xD3,0xFD,0x76};
    std::ranges::copy(main, roms.n88.emplace().begin());
    std::ranges::copy(sub, std::get<ace88::DiskSubsystem::FaRom>(roms.disk.emplace()).begin());
    const auto media = iplDisk();
    for (const bool diskBoot : {false, true}) {
        Machine machine({.diskBoot = diskBoot}, roms);
        expect(machine.mountD88(0, media), "Mount the 2D fixture");
        machine.runUntil(1000);
        expect(machine.peek(0x9000) == (diskBoot ? 0x78 : 0x58),
               "The sub CPU sees a present drive as Ready only when its motor is on");
    }
}

bool screenContains(const Machine& machine, std::string_view text)
{
    for (unsigned address = 0xF000; address + text.size() <= 0x10000; ++address) {
        unsigned matched = 0;
        while (matched < text.size() && machine.peek(address + matched) == text[matched]) {
            ++matched;
        }
        if (matched == text.size()) {
            return true;
        }
    }
    return false;
}

void typeKey(Machine& machine, unsigned row, unsigned bit)
{
    machine.setKey(machine.now(), row, bit, true);
    machine.runUntil(machine.now() + Machine::ticksPerSecond / 10);
    machine.setKey(machine.now(), row, bit, false);
    machine.runUntil(machine.now() + Machine::ticksPerSecond / 10);
}

void basic(const RomImages& roms, MachineConfig config)
{
    Machine machine(config, roms);
    machine.runUntil(3 * Machine::ticksPerSecond);
    expect(screenContains(machine, "How many files"), "The ROM BASIC prompt appears");
    typeKey(machine, 6, 1);
    typeKey(machine, 1, 7);
    expect(screenContains(machine, "Ok"), "Initial BASIC input reaches Ok");
    for (const auto key : std::array<std::pair<unsigned, unsigned>, 9>{
             {{4,0},{4,2},{3,1},{3,6},{4,4},{9,6},{6,4},{6,2},{1,7}}}) {
        typeKey(machine, key.first, key.second); // PRINT 42, then Return.
    }
    expect(screenContains(machine, " 42 ") &&
           std::ranges::any_of(machine.videoFrame().pixels, [](auto pixel) { return pixel != 0; }),
           "BASIC PRINT output appears in the rendered text session");
}

void diskBoots(const RomImages& roms, const std::filesystem::path& media, BasicMode mode = BasicMode::V2)
{
    Machine machine({.diskBoot = true, .mode = mode}, roms);
    mountDiskFile(machine, 0, media);
    machine.runUntil(4 * Machine::ticksPerSecond);
    expect(machine.peek(0x9000) == 0x5A, "2D boot firmware loads and executes the IPL");
}

void localMaJapanese(RomImages roms, const std::filesystem::path& directory)
{
    roms.disk.reset();
    const std::uint8_t probe[]{
        0x3E, 0x34, 0xD3, 0xEC, 0x3E, 0x12, 0xD3, 0xED, // Word 1234h.
        0xDB, 0xEC, 0x32, 0, 0x90,
        0xDB, 0xED, 0x32, 1, 0x90,
        0xAF, 0xD3, 0xF1,                               // Select dictionary, default bank 0.
        0x3A, 0x34, 0xC2, 0x32, 2, 0x90,
        0x3E, 31, 0xD3, 0xF0,
        0x3A, 0xA0, 0xFE, 0x32, 3, 0x90,
        0x76
    };
    auto& boot = roms.n88.emplace();
    std::ranges::copy(probe, boot.begin());
    const auto machine = std::make_unique<Machine>(MachineConfig{.model = MachineModel::Ma}, roms);
    machine->runUntil(1'000);
    std::ifstream kanji(directory / "kanji2.rom", std::ios::binary);
    std::ifstream dictionary(directory / "jisyo.rom", std::ios::binary);
    expect(machine->halted() &&
           machine->peek(0x9000) == kanji.seekg(0x2469).get() &&
           machine->peek(0x9001) == kanji.seekg(0x2468).get() &&
           machine->peek(0x9002) == dictionary.seekg(0x0234).get() &&
           machine->peek(0x9003) == dictionary.seekg(0x7FEA0).get(),
           "MA guest reads match bytes in the supplied level 2 and dictionary ROMs");
    std::cout << "MA level 2 Kanji and dictionary ROM bytes verified through guest accesses\n";
}

void localMa(const std::filesystem::path& directory, const std::filesystem::path& media)
{
    const auto roms = loadRoms({RomLayout::Ma, directory});
    if (roms.kanji2 && roms.dictionary) {
        localMaJapanese(roms, directory);
    }
    const auto twoD = iplDisk();
    const auto twoHd = iplDisk(true);
    for (const auto clock : {CpuClock::MHz4, CpuClock::MHz8}) {
        for (const auto mode : {BasicMode::V1S, BasicMode::V1H, BasicMode::V2}) {
            auto config = MachineConfig{.clock = clock, .mode = mode, .model = MachineModel::Ma};
            std::cout << "MA " << (clock == CpuClock::MHz4 ? "4" : "8") << " MHz "
                      << (mode == BasicMode::V1S ? "V1S" : mode == BasicMode::V1H ? "V1H" : "V2")
                      << std::endl;
            basic(roms, config);
            config.diskBoot = true;
            for (const auto* disk : {&twoD, &twoHd}) {
                const auto ipl = std::make_unique<Machine>(config, roms);
                expect(ipl->mountD88(0, *disk), "MA mounts the synthetic IPL disk");
                ipl->runUntil(4 * Machine::ticksPerSecond);
                expect(ipl->peek(0x9000) == 0x5A,
                       disk == &twoHd ? "MA executes the 2HD IPL from the FM track" : "MA executes the 2D IPL");
            }
            std::cout << "  ROM BASIC PRINT 42 and 2D/2HD IPL verified\n";
        }
    }
    auto machine = std::make_unique<Machine>(MachineConfig{
        .clock = CpuClock::MHz8, .diskBoot = true, .model = MachineModel::Ma
    }, roms);
    mountDiskFile(*machine, 0, media);
    machine->runUntil(6 * Machine::ticksPerSecond);
    expect(screenContains(*machine, "Disk version") && screenContains(*machine, "How many files"),
           "MA boots the 2HD system disk to Disk BASIC");
    typeKey(*machine, 6, 1);
    typeKey(*machine, 0x0E, 0);
    expect(screenContains(*machine, "Ok"), "Disk BASIC accepts input");
    for (const char key : std::string_view("RUN\"DEMOMA\"")) {
        if (key == '"') {
            machine->setKey(machine->now(), 0x0E, 2, true);
            typeKey(*machine, 6, 2);
            machine->setKey(machine->now(), 0x0E, 2, false);
        } else {
            const unsigned index = key - 'A' + 1;
            typeKey(*machine, 2 + index / 8, index % 8);
        }
    }
    expect(screenContains(*machine, "run\"demoma\""), "Disk BASIC receives the demo command");
    typeKey(*machine, 0x0E, 0);
    const auto enteredAt = machine->now();
    for (unsigned seconds = 1; seconds <= 60; ++seconds) {
        machine->runUntil(enteredAt + seconds * Machine::ticksPerSecond);
        expect(!screenContains(*machine, "RAM(128"), "DEMOMA still rejects the expansion RAM");
        const auto& frame = machine->videoFrame();
        if (std::ranges::count_if(frame.pixels, [](auto pixel) { return pixel != 0; }) > 20'000) {
            std::cout << "MA booted Disk BASIC and rendered DEMOMA graphics after "
                      << seconds << " virtual seconds\n";
            return;
        }
    }
    expect(false, "DEMOMA graphics did not appear within 60 virtual seconds");
}

void local(const std::filesystem::path& faPath, const std::filesystem::path& pbiosPath)
{
    const auto fa = loadRoms({RomLayout::Fa, faPath});
    const auto pbios = loadRoms({RomLayout::Pbios, pbiosPath, faPath/"font.rom"});
    std::filesystem::create_directories("m6-test-fixtures");
    const std::filesystem::path media = "m6-test-fixtures/m6-ipl.d88";
    write(media, iplDisk());
    for (const auto mode : {BasicMode::V1S, BasicMode::V1H, BasicMode::V2}) {
        basic(fa, {.mode = mode});
        diskBoots(fa, media, mode);
        std::cout << "FA 4 MHz " << (mode == BasicMode::V1S ? "V1S" : mode == BasicMode::V1H ? "V1H" : "V2")
                  << ": BASIC PRINT 42 and 2D IPL OK\n";
    }
    basic(fa, {.clock = CpuClock::MHz8});
    diskBoots(pbios, media);

    std::vector<std::uint8_t> packed(0x1C000);
    expect(fa.n88 && fa.n && fa.disk &&
           std::ranges::all_of(fa.expansion, [](const auto& bank) { return bank.has_value(); }),
           "A complete FA set is needed to construct the local P88SR fixture");
    std::ranges::copy(*fa.n88, packed.begin());
    std::ranges::copy(std::span(*fa.n).last(0x2000), packed.begin() + 0x8000);
    std::ranges::copy(std::span(*fa.n).first(0x6000), packed.begin() + 0x16000);
    std::ranges::copy(std::get<ace88::DiskSubsystem::FaRom>(*fa.disk), packed.begin() + 0x14000);
    for (unsigned i = 0; i < fa.expansion.size(); ++i) {
        std::ranges::copy(*fa.expansion[i], packed.begin() + 0xC000 + i*0x2000);
    }
    const std::filesystem::path container = "m6-test-fixtures/local-fa-p88sr.rom";
    write(container, packed);
    const auto combined = loadRoms({RomLayout::P88sr, container, faPath/"font.rom"});
    expect(combined.n88 == fa.n88 && combined.n == fa.n &&
           combined.expansion == fa.expansion && combined.disk == fa.disk &&
           combined.font == fa.font, "Combined and split FA have the same ROM bytes");
    basic(combined, {});
    diskBoots(combined, media);
    std::cout << "FA BASIC 4/8 MHz, FA/pbios IPL and P88SR-format FA BASIC/ IPL verified\n";
}

void bootSwitch()
{
    RomImages roms;
    const std::uint8_t code[]{
        0xDB, 0x40, 0x32, 0, 0x90, // Store the boot and monitor switches.
        0xDB, 0x31, 0x32, 1, 0x90, // Store the BASIC mode switches.
        0xDB, 0x30, 0x32, 2, 0x90, // Store the startup text row switch.
        0x76
    };
    std::ranges::copy(code, roms.n88.emplace().begin());
    for (const bool diskBoot : {false, true}) {
        Machine machine({.monitor=Monitor::kHz15, .diskBoot=diskBoot}, roms);
        machine.runUntil(500);
        expect((machine.peek(0x9000) & 0x0A) == (diskBoot ? 2 : 10),
               "Port 40h exposes active-low disk boot without disturbing monitor selection");
        expect(machine.peek(0x9002) == 0xC3, "Port 30h defaults to 25 text rows");
    }

    roms.disk.emplace();
    const MachineConfig config{.diskBoot = true, .textRows = TextRows::Rows20};
    Machine machine(config, roms);
    machine.runUntil(500);
    expect(machine.peek(0x9002) == 0xCB, "Selecting 20 text rows sets only bit 3 of port 30h");
    const auto media = iplDisk();
    expect(machine.mountD88(1, media), "Mount drive 2 for the empty drive 1 case");
    const auto basic = restartMachine(machine, config, roms, RomLayout::Fa);
    basic->runUntil(500);
    expect((basic->peek(0x9000) & 8) && !basic->diskImage(1).empty(),
           "An empty drive 1 selects ROM BASIC despite the startup flag and mounted drive 2");
    expect(basic->peek(0x9002) == 0xCB, "Reset keeps the selected startup text rows");
    try {
        restartMachine(machine, {}, roms, RomLayout::Pbios);
        expect(false, "pbios must reject reset without a disk in drive 1");
    } catch (const std::runtime_error&) {
    }
    expect(machine.mountD88(0, media), "Mount drive 1 for reset");
    try {
        auto noSubRom = roms;
        noSubRom.disk.reset();
        restartMachine(machine, {}, noSubRom, RomLayout::Fa);
        expect(false, "A mounted drive 1 requires a sub CPU ROM and cannot fall back to ROM boot");
    } catch (const std::runtime_error&) {
    }
    for (const auto layout : {RomLayout::Fa, RomLayout::Pbios, RomLayout::P88sr}) {
        auto disk = restartMachine(machine, {.clock = CpuClock::MHz8, .mode = BasicMode::V1H}, roms, layout);
        disk->runUntil(500);
        expect(!(disk->peek(0x9000) & 8) && (disk->peek(0x9001) & 0xC0) == 0xC0 &&
               disk->cpuTStates() == 500 && std::ranges::equal(disk->diskImage(0), media),
               "Reset uses the mounted disk, chosen BASIC mode and chosen clock");
    }
}

void maRamReset()
{
    RomImages roms;
    roms.disk.emplace().emplace<DiskSubsystem::MaRom>();
    const auto config = MachineConfig{.model = MachineModel::Ma};
    auto& boot = roms.n88.emplace();
    const std::uint8_t ramCode[]{
        0xDB, 0xE2, 0x32, 0, 0x90,       // Save the initial control status.
        0xDB, 0xE3, 0x32, 1, 0x90,       // Save the initial bank.
        0xDB, 0x31, 0x32, 3, 0x90,       // Save the selected BASIC mode.
        0xDB, 0x6E, 0x32, 4, 0x90,       // Save the clock switch.
        0x3E, 3, 0xD3, 0xE3,            // Select bank 3.
        0x3E, 0x11, 0xD3, 0xE2,         // Enable read and write.
        0x3A, 0, 0, 0x32, 2, 0x90,      // Save the previous bank contents.
        0x3E, 0xA5, 0x32, 0, 0,         // Store a marker in bank 3.
        0x76
    };
    const std::uint8_t code[]{
        0x21, 0x20, 0, 0x11, 0, 0x84,
        0x01, sizeof ramCode, 0, 0xED, 0xB0, 0xC3, 0, 0x84
    };
    std::ranges::copy(code, boot.begin());
    std::ranges::copy(ramCode, boot.begin() + 0x20);
    const auto cold = std::make_unique<Machine>(config, roms);
    cold->runUntil(10'000);
    expect(cold->halted() && cold->peek(0x9002) == 0 && cold->peek(0) == 0xA5,
           "Cold MA starts with empty expansion RAM and writes a marker");
    const auto disk = iplDisk(true);
    expect(cold->mountD88(0, disk), "MA accepts 2HD before reset");
    auto switched = config;
    switched.clock = CpuClock::MHz8;
    switched.mode = BasicMode::V1H;
    const auto warm = restartMachine(*cold, switched, roms, RomLayout::Ma);
    warm->runUntil(10'000);
    expect(warm->halted() && warm->peek(0x9000) == 0xFF && warm->peek(0x9001) == 0xF0 &&
           warm->peek(0x9002) == 0xA5, "Warm reset resets the map but keeps expansion RAM bytes");
    expect(warm->peek(0x9003) == 0xF9 && warm->peek(0x9004) == 0x10 &&
           std::ranges::equal(warm->diskImage(0), disk),
           "Mode and clock changes keep the MA 2HD media and reset with the new switches");
}

void diskFiles(bool highDensity = false)
{
    namespace fs = std::filesystem;
    const auto base = fs::path(highDensity ? "ma-disk-files" : "m7-disk-files");
    fs::create_directories(base);
    const auto source = base / "input.d88";
    const auto destination = base / "saved.d88";
    fs::remove(destination);
    auto first = iplDisk();
    auto second = first;
    first[0] = 'A';
    first[0x1A] = 0;
    second[0] = 'B';
    second[0x1A] = 0x80;
    auto container = first;
    container.insert(container.end(), second.begin(), second.end());
    const auto read = [](const fs::path& path) {
        std::ifstream stream(path, std::ios::binary);
        return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    };
    write(source, container);
    const auto single = base / "single.d88";
    write(single, second);
    const auto triple = base / "triple.d88";
    auto third = first;
    third[0] = 'C';
    auto three = container;
    three.insert(three.end(), third.begin(), third.end());
    write(triple, three);
    const auto only = DiskFile::loadSet({single, {}});
    expect(only[0].name() == "B" && !only[1].selected(), "A single D88 defaults to drive 1");
    const auto pair = DiskFile::loadSet({triple, {}});
    expect(pair[0].name() == "A" && pair[1].name() == "B", "The first two of three members mount by default");
    const auto keepSecond = DiskFile::loadSet({triple, {}}, {}, false);
    expect(keepSecond[0].name() == "A" && !keepSecond[1].selected(),
           "The startup picker can keep an explicitly mounted second drive");
    const auto overrides = DiskFile::loadSet({triple, {}}, {2, 3});
    expect(overrides[0].name() == "B" && overrides[1].name() == "C", "Explicit indices override each drive");
    const auto secondOnly = DiskFile::loadSet({triple, {}}, {2, std::nullopt});
    expect(secondOnly[0].selected() == 2 && !secondOnly[1].configured(),
           "The automatic second disk does not duplicate a Drive 1 override");
    const auto other = DiskFile::loadSet({single, triple});
    expect(other[1].path() == triple && other[1].name() == "A", "An explicit second file defaults to member 1");
    const auto otherOverride = DiskFile::loadSet({single, triple}, {1, 3});
    expect(otherOverride[1].name() == "C", "The drive 2 index refers to the explicit second file");
    try {
        DiskFile::loadSet({single, {}}, {1, 2});
        expect(false, "An unavailable explicit index is rejected");
    } catch (const std::runtime_error&) {
    }

    RomImages roms;
    auto& diskRom = roms.disk.emplace();
    std::span<std::uint8_t> sub = highDensity ? std::span<std::uint8_t>(diskRom.emplace<DiskSubsystem::MaRom>()) :
                                             std::span<std::uint8_t>(std::get<DiskSubsystem::FaRom>(diskRom));
    unsigned position = 0;
    for (const std::uint8_t byte : {0x03, 0xDF, 0x01, 0x45, 0, 0, 0, 1, 1, 1, 0x1B, 0xFF}) {
        for (const auto op : std::array<std::uint8_t, 4>{0x3E, byte, 0xD3, 0xFB}) {
            sub[position++] = op;
        }
    }
    std::uint8_t transfer[]{
        0x21, 0, 1,                                     // LD HL,256
        0xDB, 0xFA, 0xE6, 0xC0, 0xFE, 0x80, 0x20, 0xF8, // Wait to send a byte
        0x3E, 0x5A, 0xD3, 0xFB, 0x2B, 0x7C, 0xB5, 0x20, 0xEF, 0x76
    };
    std::ranges::copy(transfer, sub.begin() + position);
    Machine machine({.diskBoot = true}, roms);
    std::array<DiskFile, 2> disks;
    auto& [drive1, drive2] = disks;
    DiskFile::mountSet(machine, disks, DiskFile::loadSet({source, {}}));
    expect(drive1.count() == 2 && drive1.name() == "A" && !drive1.writeProtected() &&
           drive2.name() == "B" && drive2.writeProtected(), "D88 list and per-member write protection");
    try {
        DiskFile::mountSet(machine, disks, DiskFile::loadSet({source, source}, {1, 1}));
        expect(false, "Explicit paths cannot bypass exclusive mounting");
    } catch (const std::runtime_error&) {
        expect(drive1.selected() == 1 && drive2.selected() == 2, "Duplicate mount leaves both drives unchanged");
    }
    machine.runUntil(1'000);
    try {
        drive1.eject(machine, 0);
        expect(false, "Do not eject a drive during a guest sector write");
    } catch (const std::runtime_error&) {
        expect(drive1.selected() == 1 && std::ranges::equal(machine.diskImage(0), first),
               "A failed eject keeps the mounted image");
    }
    try {
        drive1.select(machine, 0, 2, {});
        expect(false, "Do not replace a drive while a guest sector write is in progress");
    } catch (const std::runtime_error&) {
        expect(drive1.selected() == 1, "A failed exchange keeps the previous selection");
    }
    try {
        drive2.select(machine, 1, 1, drive1);
        expect(false, "A D88 member cannot be mounted on both drives");
    } catch (const std::runtime_error&) {
        expect(drive2.selected() == 2, "Failed duplicate mount preserves the current member");
    }
    drive2.eject(machine, 1);
    expect(!drive2.selected() && drive2.path().empty() && !drive2.dirty(machine, 1) &&
           machine.diskImage(1).empty(), "Drive 2 can eject independently during a Drive 1 transfer");
    DiskFile::mountSet(machine, disks, DiskFile::loadSet({fs::path{}, single}));
    machine.runUntil(200'000);
    constexpr unsigned payload = 0x2B0 + 16;
    expect(machine.diskImage(0)[payload] == 0x5A && drive1.dirty(machine, 0) &&
           machine.diskImage(1)[payload] == first[payload] && !drive2.dirty(machine, 1),
           "The guest write changes only the selected drive");
    auto restarted = restartMachine(machine, {}, roms, RomLayout::Fa);
    expect(restarted->now() == 0 && restarted->diskImage(0)[payload] == 0x5A &&
           drive1.dirty(*restarted, 0) && drive2.writeProtected() &&
           std::ranges::equal(restarted->diskImage(1), second),
           "Reset keeps the unsaved sector and protected second drive while resetting time");
    const std::array<std::uint8_t, 1> invalid{};
    expect(!restarted->mountD88({second, invalid}) && restarted->diskImage(0)[payload] == 0x5A &&
           std::ranges::equal(restarted->diskImage(1), second),
           "A malformed second disk cannot replace either mounted disk");
    drive1.select(machine, 0, 2, drive2);
    expect(drive1.writeProtected() && std::ranges::equal(machine.diskImage(0), second),
           "Exchange selects the protected member");
    drive1.select(machine, 0, 1, drive2);
    expect(machine.diskImage(0)[payload] == 0x5A && drive1.dirty(machine, 0),
           "A guest edit survives A to B to A");
    drive1.select(machine, 0, 2, drive2);
    try {
        drive1.saveAs(machine, 0, source, drive2);
        expect(false, "Save As cannot overwrite an existing file");
    } catch (const std::runtime_error&) {
        expect(drive1.dirty(machine, 0) && read(source) == container, "Failed save preserves source and changes");
    }
    drive1.saveAs(machine, 0, destination, drive2);
    auto expected = container;
    std::fill_n(expected.begin() + payload, 256, 0x5A);
    expect(read(destination) == expected && read(source) == container && !drive1.dirty(machine, 0),
           "Save As preserves all other bytes of the concatenated file");
    DiskFile::mountSet(machine, disks, DiskFile::loadSet({fs::path{}, destination}));
    expect(machine.diskImage(1)[payload] == 0x5A, "Saved D88 can be remounted");
    drive2.select(machine, 1, 2, drive1);
    expect(drive2.writeProtected() && std::ranges::equal(machine.diskImage(1), second),
           "Reopened image keeps the other member and write protection");
    drive1.eject(machine, 0);
    expect(!drive1.selected() && drive1.count() == 0 && !drive1.writeProtected() && machine.diskImage(0).empty() &&
           drive2.selected() == 2 && std::ranges::equal(machine.diskImage(1), second),
           "Eject clears only Drive 1 and both layers agree it is empty");
    const std::uint8_t bootProbe[]{0xDB, 0x40, 0x32, 0, 0x90, 0x76};
    std::ranges::copy(bootProbe, roms.n88.emplace().begin());
    auto basic = restartMachine(machine, {.diskBoot = true}, roms, RomLayout::Fa);
    basic->runUntil(500);
    expect((basic->peek(0x9000) & 0x08) && basic->diskImage(0).empty() &&
           std::ranges::equal(basic->diskImage(1), second), "Reset selects ROM boot after ejecting Drive 1");

    const auto formatSource = base / "unformatted-pair.d88";
    const auto formatSaved = base / "formatted-pair.d88";
    const auto createdPath = base / "created.d88";
    fs::remove(formatSaved);
    fs::remove(createdPath);
    const auto blank = D88Image::blank(highDensity);
    auto unformatted = blank;
    unformatted.insert(unformatted.end(), second.begin(), second.end());
    write(formatSource, unformatted);
    std::ranges::fill(sub, 0);
    position = 0;
    const std::uint8_t formatCommand = highDensity ? 0x0D : 0x4D;
    const std::uint8_t writeCommand = highDensity ? 0x05 : 0x45;
    const std::uint8_t formatSize = highDensity ? 0 : 1;
    const std::uint8_t dataLength = highDensity ? 128 : 0xFF;
    if (highDensity) {
        for (const std::uint8_t op : {0x3E, 0x21, 0xD3, 0xF4}) { // Select 2HD on Drive 1.
            sub[position++] = op;
        }
        transfer[1] = 128;
        transfer[2] = 0;
    }
    for (const auto byte : std::array<std::uint8_t, 9>{0x03, 0xDF, 1, formatCommand, 0, formatSize, 1, 0x20, 0xE5}) {
        for (const auto op : std::array<std::uint8_t, 4>{0x3E, byte, 0xD3, 0xFB}) {
            sub[position++] = op;
        }
    }
    for (const auto byte : std::array<std::uint8_t, 4>{0, 0, 1, formatSize}) {
        for (const auto op : std::array<std::uint8_t, 10>{0xDB, 0xFA, 0xE6, 0x80, 0x28, 0xFA, 0x3E, byte, 0xD3, 0xFB}) {
            sub[position++] = op;
        }
    }
    for (const std::uint8_t op : {0xDB, 0xFA, 0xE6, 0xC0, 0xFE, 0xC0, 0x20, 0xF8}) {
        sub[position++] = op;
    }
    for (unsigned i = 0; i < 7; ++i) {
        sub[position++] = 0xDB;
        sub[position++] = 0xFB;
    }
    for (const auto byte : std::array<std::uint8_t, 9>{writeCommand, 0, 0, 0, 1, formatSize, 1, 0x1B, dataLength}) {
        for (const auto op : std::array<std::uint8_t, 4>{0x3E, byte, 0xD3, 0xFB}) {
            sub[position++] = op;
        }
    }
    std::ranges::copy(transfer, sub.begin() + position);
    const MachineConfig config{.diskBoot = true, .model = highDensity ? MachineModel::Ma : MachineModel::Fa};
    auto formatted = std::make_unique<Machine>(config, roms);
    disks = {};
    DiskFile::mountSet(*formatted, disks, DiskFile::loadSet({formatSource, formatSource}, {1, 2}));
    expect(drive1.shares(drive2), "Explicitly opening the same file shares the working copy");
    formatted->runUntil(200'000);
    expect(formatted->diskImage(0).size() > blank.size(), "The synthetic guest formats a new track");
    drive2.saveAs(*formatted, 1, formatSaved, drive1);
    const auto reopened = read(formatSaved);
    const auto entries = D88Image::members(reopened);
    const auto savedDisk = D88Image::parse(reopened, 1);
    expect(entries && entries->size() == 2 && savedDisk && savedDisk->highDensity() == highDensity &&
           savedDisk->track(0, 0).size() == 1 &&
           std::ranges::all_of(savedDisk->payload(savedDisk->track(0, 0).front()),
                               [](auto value) { return value == 0x5A; }) &&
           std::ranges::equal(std::span(reopened).first((*entries)[0].size), formatted->diskImage(0)) &&
           std::ranges::equal(std::span(reopened).subspan((*entries)[1].offset), second) &&
           read(formatSource) == unformatted, "Saving via the other drive includes the grown member and preserves the tail");
    drive1.deselect(*formatted, 0);
    expect(drive1.configured() && !drive1.selected() && formatted->diskImage(0).empty(),
           "Deselect keeps the shared file assigned");
    auto afterReset = restartMachine(*formatted, config, roms, RomLayout::Fa);
    expect(afterReset->diskImage(0).empty() && drive1.configured(), "Reset keeps an assigned drive unselected");
    drive1.select(*afterReset, 0, 1, drive2);
    expect(std::ranges::equal(afterReset->diskImage(0), std::span(reopened).first((*entries)[0].size)),
           "Reselect restores the formatted disk from the working copy");

    disks = {};
    auto newDiskMachine = std::make_unique<Machine>(config, roms);
    DiskFile::mountSet(*newDiskMachine, disks, {DiskFile::create(createdPath, highDensity), {}});
    expect(read(createdPath) == blank, "Creation writes a mountable unformatted file");
    newDiskMachine->runUntil(200'000);
    drive1.deselect(*newDiskMachine, 0);
    expect(drive1.dirty(*newDiskMachine, 0), "Unselecting a formatted blank keeps its changes dirty");
    drive1.save(*newDiskMachine, 0, drive2);
    auto created = D88Image::parse(read(createdPath), 1);
    expect(created && created->highDensity() == highDensity && created->track(0, 0).size() == 1 &&
           std::ranges::all_of(created->payload(created->track(0, 0).front()),
                               [](auto value) { return value == 0x5A; }),
           "Save writes guest data in the new track back to the original blank path");
    try {
        DiskFile::create(createdPath);
        expect(false, "Creating a blank disk must not overwrite an existing file");
    } catch (const std::runtime_error&) {
        expect(std::ranges::equal(read(createdPath), created->bytes()), "Creation failure leaves the existing file intact");
    }
}

} // namespace

int main(int argc, char** argv)
{
    const std::string_view command = argc > 1 ? argv[1] : "";
    if (command == "disk-files") {
        diskFiles();
    } else if (command == "ma-disk-files") {
        diskFiles(true);
    } else if (command == "roms") {
        roms();
    } else if (command == "rom-discovery") {
        romDiscovery();
    } else if (command == "clock") {
        timing();
    } else if (command == "audio-resampling") {
        audioResampling();
    } else if (command == "switch") {
        bootSwitch();
        bootReady();
    } else if (command == "ma-ram-reset") {
        maRamReset();
    } else if (command == "local" && argc == 4) {
        local(argv[2], argv[3]);
    } else if (command == "local-ma" && argc == 4) {
        localMa(argv[2], argv[3]);
    } else {
        return 2;
    }
}

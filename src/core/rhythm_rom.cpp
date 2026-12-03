#include "rhythm_rom.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>

namespace ace88 {
namespace {

struct Slot {
    const char* name;
    unsigned start;
    unsigned clocksPerSample;
};

// YM2608 fixed ADPCM-A addresses and default prescale, as used by the pinned ymfm.
constexpr std::array slots{Slot{"BD", 0x0000, 432}, Slot{"SD", 0x01C0, 432},
    Slot{"TOP", 0x0440, 432}, Slot{"HH", 0x1B80, 432},
    Slot{"TOM", 0x1D00, 864}, Slot{"RIM", 0x1F80, 864}};

std::uint16_t le16(std::span<const std::uint8_t> data, std::size_t pos)
{
    return data[pos] | (std::uint16_t(data[pos + 1]) << 8);
}

std::uint32_t le32(std::span<const std::uint8_t> data, std::size_t pos)
{
    return le16(data, pos) | (std::uint32_t(le16(data, pos + 2)) << 16);
}

std::string_view fourcc(std::span<const std::uint8_t> data, std::size_t pos)
{
    return {reinterpret_cast<const char*>(data.data() + pos), 4};
}

struct Wave {
    std::span<const std::uint8_t> data;
    unsigned rate;
    unsigned channels;

    std::size_t frames() const { return data.size() / (2 * channels); }
    double sample(std::size_t frame) const
    {
        const auto offset = frame * 2 * channels;
        const auto left = std::bit_cast<std::int16_t>(le16(data, offset));
        if (channels == 1) {
            return left;
        }
        const auto right = std::bit_cast<std::int16_t>(le16(data, offset + 2));
        return (int(left) + right) / 2.0;
    }
};

Wave parseWave(std::span<const std::uint8_t> file)
{
    if (file.size() < 12 || fourcc(file, 0) != "RIFF" || fourcc(file, 8) != "WAVE" ||
        le32(file, 4) != file.size() - 8) {
        throw std::runtime_error("invalid RIFF/WAVE header or size");
    }

    std::span<const std::uint8_t> format, data;
    for (std::size_t pos = 12; pos < file.size();) {
        if (file.size() - pos < 8) {
            throw std::runtime_error("truncated WAVE chunk header");
        }
        const auto id = fourcc(file, pos);
        const std::size_t size = le32(file, pos + 4);
        pos += 8;
        if (size > file.size() - pos || ((size & 1) && size == file.size() - pos)) {
            throw std::runtime_error("truncated WAVE chunk or padding");
        }
        if (id == "fmt ") {
            if (size < 16 || !format.empty()) {
                throw std::runtime_error("invalid or repeated WAVE format");
            }
            format = file.subspan(pos, size);
        } else if (id == "data") {
            if (size == 0 || !data.empty()) {
                throw std::runtime_error("empty or repeated WAVE data");
            }
            data = file.subspan(pos, size);
        }
        pos += size + (size & 1);
    }

    if (format.empty() || le16(format, 0) != 1 || le16(format, 14) != 16) {
        throw std::runtime_error("expected signed 16-bit PCM WAVE");
    }
    const auto channels = le16(format, 2);
    const auto rate = le32(format, 4);
    if ((channels != 1 && channels != 2) || rate == 0 || rate > 384'000) {
        throw std::runtime_error("expected mono or stereo PCM at 1-384000 Hz");
    }
    const auto align = 2u * channels;
    if (data.empty() || le16(format, 12) != align || le32(format, 8) != rate * align ||
        data.size() % align != 0) {
        throw std::runtime_error("invalid WAVE frame or byte rate");
    }
    return {data, rate, channels};
}

double sinc(double x)
{
    if (x == 0) {
        return 1;
    }
    const auto angle = std::numbers::pi * x;
    return std::sin(angle) / angle;
}

// A scaled Lanczos kernel limits bandwidth before reducing the sample rate.
double resample(const Wave& wave, double position, double cutoff, int radius)
{
    const auto center = static_cast<std::int64_t>(position);
    const auto last = static_cast<std::int64_t>(wave.frames() - 1);
    double sum = 0, weights = 0;
    for (auto frame = center - radius + 1; frame <= center + radius; ++frame) {
        const auto x = (position - frame) * cutoff;
        if (std::abs(x) < 12) {
            const auto weight = sinc(x) * sinc(x / 12);
            const auto index = static_cast<std::size_t>(std::clamp(frame, std::int64_t{0}, last));
            sum += weight * wave.sample(index);
            weights += weight;
        }
    }
    return sum / weights;
}

class AdpcmAEncoder {
public:
    unsigned encode(int target)
    {
        // From the pinned ymfm ADPCM-A decoder. Copyright (c) 2021, Aaron Giles.
        // BSD-3-Clause, see third_party/ymfm/LICENSE.
        static constexpr std::array steps{
            16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
            107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449,
            494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552};
        static constexpr std::array adjust{-1, -1, -1, -1, 2, 5, 7, 9};
        unsigned best = 0;
        int bestDistance = std::numeric_limits<int>::max();
        int bestValue = 0;
        for (unsigned code = 0; code < 16; ++code) {
            const int delta = (2 * int(code & 7) + 1) * steps[index_] / 8;
            const int next = ((value_ + ((code & 8) ? -delta : delta) + 2048) & 0xFFF) - 2048;
            const int distance = std::abs(target - next);
            if (distance < bestDistance) {
                best = code;
                bestDistance = distance;
                bestValue = next;
            }
        }
        value_ = bestValue;
        index_ = std::clamp(index_ + adjust[best & 7], 0, 48);
        return best;
    }

private:
    int value_ = 0;
    int index_ = 0;
};

void encodeSlot(const Wave& wave, unsigned clocks, std::span<std::uint8_t> destination)
{
    const auto capacity = destination.size() * 2;
    const std::uint64_t denominator = std::uint64_t(wave.rate) * clocks;
    const auto count = (wave.frames() * std::uint64_t(opnaClockHz) + denominator - 1) / denominator;
    const auto outputRate = double(opnaClockHz) / clocks;
    const auto step = double(denominator) / opnaClockHz;
    const auto cutoff = step > 1 ? 0.94 / step : 1.0;
    const auto radius = static_cast<int>(std::ceil(12 / cutoff));
    const auto fade = static_cast<std::size_t>(outputRate * 0.005); // About 5 ms.
    AdpcmAEncoder encoder;
    for (std::size_t i = 0; i < capacity; ++i) {
        double value = 0;
        if (i < count) {
            value = resample(wave, i * step, cutoff, radius);
            if (count > capacity && capacity - i <= fade) {
                value *= double(capacity - i - 1) / (fade - 1);
            }
        }
        const auto target = std::clamp(std::lround(value / 16), -2048L, 2047L);
        const auto nibble = encoder.encode(static_cast<int>(target));
        if (i % 2 == 0) {
            destination[i / 2] = static_cast<std::uint8_t>(nibble << 4);
        } else {
            destination[i / 2] |= static_cast<std::uint8_t>(nibble);
        }
    }
}

} // namespace

RhythmRom loadRhythmRom(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open rhythm ROM");
    }
    RhythmRom rom;
    if (!file.read(reinterpret_cast<char*>(rom.data()), rom.size()) ||
        file.peek() != std::char_traits<char>::eof() || file.bad()) {
        throw std::runtime_error("rhythm ROM must contain exactly 8192 bytes");
    }
    return rom;
}

RhythmRom encodeRhythmRom(const RhythmWaves& waves)
{
    RhythmRom rom;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto& slot = slots[i];
        const auto end = i + 1 == slots.size() ? rom.size() : slots[i + 1].start;
        Wave wave{};
        try {
            wave = parseWave(waves[i]);
        } catch (const std::runtime_error& error) {
            throw std::runtime_error(std::string(slot.name) + ": " + error.what());
        }
        encodeSlot(wave, slot.clocksPerSample, std::span(rom).subspan(slot.start, end - slot.start));
    }
    return rom;
}

} // namespace ace88

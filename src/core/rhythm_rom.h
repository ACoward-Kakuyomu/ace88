#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>

namespace ace88 {

inline constexpr std::uint32_t opnaClockHz = 7'987'200;
using RhythmRom = std::array<std::uint8_t, 8192>;
using RhythmWaves = std::array<std::span<const std::uint8_t>, 6>;

// File and format errors throw std::runtime_error. Source order is BD, SD, TOP, HH, TOM, RIM.
RhythmRom loadRhythmRom(const std::filesystem::path& path);
RhythmRom encodeRhythmRom(const RhythmWaves& waves);

} // namespace ace88

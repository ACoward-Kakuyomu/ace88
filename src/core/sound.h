#pragma once

#include "rhythm_rom.h"

#include <cstdint>
#include <memory>

namespace ace88 {

enum class SoundConfig { Opn, Opna, OpnOpna, OpnaOpna };

struct StereoSample {
    std::int16_t left;
    std::int16_t right;
    bool operator==(const StereoSample&) const = default;
};

class Sound {
public:
    using Tick = std::uint64_t;
    static constexpr Tick ticksPerSample = 48;

    Sound(SoundConfig config, const RhythmRom* rhythm);
    ~Sound();

    std::uint8_t read(Tick now, std::uint8_t port);
    void write(Tick now, std::uint8_t port, std::uint8_t value);
    Tick nextEvent() const { return nextEvent_; }
    // Called at nextEvent(); returns true when a PCM frame is due.
    bool step(Tick now, StereoSample& sample);
    bool interruptPending() const { return interruptPending_; }
    void acknowledge();

private:
    void updateNextEvent();

    bool interruptPending_ = false;
    struct State;
    std::unique_ptr<State> state_;
    Tick nextEvent_ = ticksPerSample;
};

} // namespace ace88

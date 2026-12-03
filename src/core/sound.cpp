#include "sound.h"

#include <ymfm_opn.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <vector>

namespace ace88 {
namespace {

using Tick = Sound::Tick;
constexpr auto noEvent = std::numeric_limits<Tick>::max();
constexpr std::uint8_t beepEnable = 0x20;
constexpr std::uint8_t directBeep = 0x80;
constexpr Tick beepHalfPeriod = opnaClockHz / (2 * 2400);
constexpr std::int32_t beepLevel = 4096;

class Chip : public ymfm::ymfm_interface {
public:
    Chip(bool opna, const RhythmRom* rhythm, bool& pending)
        : ticksPerClock_(opna ? 1 : 2),
          rhythm_(rhythm),
          pending_(pending)
    {
        if (opna) {
            sampleRam_.resize(256 * 1024);
            opna_.emplace(*this);
            opna_->set_fidelity(ymfm::OPN_FIDELITY_MIN);
            opna_->reset();
        } else {
            opn_.emplace(*this);
            opn_->set_fidelity(ymfm::OPN_FIDELITY_MIN);
            opn_->reset();
        }
    }

    std::uint8_t read(Tick now, unsigned offset)
    {
        now_ = now;
        if (opna_) {
            return opna_->read(offset);
        }
        return offset < 2 ? opn_->read(offset) : 0xFF;
    }

    void write(Tick now, unsigned offset, std::uint8_t data)
    {
        now_ = now;
        if (opna_) {
            if (!rhythm_) {
                // Preserve the chip's shared bank/address latch and BUSY on rhythm writes.
                if (offset == 0 || offset == 2) {
                    rhythmKeySelected_ = offset == 0 && data == 0x10;
                } else if (offset == 1 && rhythmKeySelected_ && !(data & 0x80)) {
                    data &= 0xC0; // Key-on with no channels selected.
                }
            }
            opna_->write(offset, data);
        } else if (offset < 2) {
            opn_->write(offset, data);
        }
    }

    Tick nextTimer() const { return std::min(timers_[0], timers_[1]); }

    void expireTimers(Tick now)
    {
        now_ = now;
        for (unsigned timer = 0; timer < timers_.size(); ++timer) {
            if (timers_[timer] == now) {
                timers_[timer] = noEvent;
                m_engine->engine_timer_expired(timer);
            }
        }
    }

    void mix(std::int32_t& left, std::int32_t& right)
    {
        if (opna_) {
            ymfm::ym2608::output_data output;
            opna_->generate(&output);
            left += output.data[0] + output.data[2];
            right += output.data[1] + output.data[2];
        } else {
            ymfm::ym2203::output_data output;
            opn_->generate(&output);
            const auto mono = output.data[0] + output.data[1] + output.data[2] + output.data[3];
            left += mono;
            right += mono;
        }
    }

    void setMasked(bool masked)
    {
        if (masked_ && !masked && irq_) {
            pending_ = true;
        }
        masked_ = masked;
    }

    bool pending = false;

private:
    void ymfm_set_timer(std::uint32_t timer, std::int32_t clocks) override
    {
        timers_[timer] = clocks < 0 ? noEvent : now_ + Tick(clocks) * ticksPerClock_;
    }

    void ymfm_set_busy_end(std::uint32_t clocks) override
    {
        busyUntil_ = now_ + Tick(clocks) * ticksPerClock_;
    }

    bool ymfm_is_busy() override { return now_ < busyUntil_; }

    void ymfm_update_irq(bool asserted) override
    {
        if (asserted && !irq_ && !masked_) {
            pending_ = true;
        }
        irq_ = asserted;
    }

    std::uint8_t ymfm_external_read(ymfm::access_class type, std::uint32_t address) override
    {
        if (type == ymfm::ACCESS_ADPCM_A && rhythm_ && address < rhythm_->size()) {
            return (*rhythm_)[address];
        }
        if (type == ymfm::ACCESS_ADPCM_B && address < sampleRam_.size()) {
            return sampleRam_[address];
        }
        return 0xFF;
    }

    void ymfm_external_write(ymfm::access_class type, std::uint32_t address, std::uint8_t data) override
    {
        if (type == ymfm::ACCESS_ADPCM_B && address < sampleRam_.size()) {
            sampleRam_[address] = data;
        }
    }

    const Tick ticksPerClock_;
    const RhythmRom* const rhythm_;
    bool& pending_;
    std::vector<std::uint8_t> sampleRam_;
    Tick now_ = 0;
    Tick busyUntil_ = 0;
    std::array<Tick, 2> timers_{noEvent, noEvent};
    bool masked_ = true;
    bool irq_ = false;
    bool rhythmKeySelected_ = false;
    std::optional<ymfm::ym2203> opn_;
    std::optional<ymfm::ym2608> opna_;
};

} // namespace

struct Sound::State {
    State(SoundConfig config, const RhythmRom* rhythm, bool& pending)
        : main(config == SoundConfig::Opna || config == SoundConfig::OpnaOpna, rhythm, pending)
    {
        if (config == SoundConfig::OpnOpna || config == SoundConfig::OpnaOpna) {
            expansion.emplace(true, rhythm, pending);
        }
    }

    struct Port {
        Chip* chip = nullptr;
        unsigned offset = 0;
    };

    Port decode(std::uint8_t port)
    {
        if (port >= 0x44 && port <= 0x47) {
            return {&main, unsigned(port - 0x44)};
        }
        if (expansion) {
            if (port == 0xA8 || port == 0xA9) {
                return {&*expansion, unsigned(port - 0xA8)};
            }
            if (port == 0xAC || port == 0xAD) {
                return {&*expansion, unsigned(port - 0xAA)};
            }
        }
        return {};
    }

    Chip main;
    std::optional<Chip> expansion;
    Tick nextSample = ticksPerSample;
    Tick beepStart = 0;
    std::uint8_t beepControl = 0;
};

Sound::Sound(SoundConfig config, const RhythmRom* rhythm)
    : state_(std::make_unique<State>(config, rhythm, interruptPending_))
{
    updateNextEvent();
}

Sound::~Sound() = default;

std::uint8_t Sound::read(Tick now, std::uint8_t port)
{
    const auto [chip, offset] = state_->decode(port);
    if (!chip) {
        return 0xFF;
    }
    const auto value = chip->read(now, offset);
    updateNextEvent();
    return value;
}

void Sound::write(Tick now, std::uint8_t port, std::uint8_t value)
{
    if (port == 0x32) {
        state_->main.setMasked((value & 0x80) != 0);
    } else if (port == 0x40) {
        if ((value & beepEnable) && !(state_->beepControl & beepEnable)) {
            state_->beepStart = now;
        }
        state_->beepControl = value & (beepEnable | directBeep);
    } else if (port == 0xAA && state_->expansion) {
        state_->expansion->setMasked((value & 0x80) != 0);
    } else if (const auto [chip, offset] = state_->decode(port); chip) {
        chip->write(now, offset, value);
        updateNextEvent();
    }
}

void Sound::updateNextEvent()
{
    const auto next = std::min(state_->nextSample, state_->main.nextTimer());
    nextEvent_ = state_->expansion ? std::min(next, state_->expansion->nextTimer()) : next;
}

bool Sound::step(Tick now, StereoSample& sample)
{
    state_->main.expireTimers(now);
    if (state_->expansion) {
        state_->expansion->expireTimers(now);
    }
    if (now != state_->nextSample) {
        updateNextEvent();
        return false;
    }

    const bool beepHigh = (state_->beepControl & directBeep) ||
        ((state_->beepControl & beepEnable) && (now - state_->beepStart) / beepHalfPeriod % 2 == 0);
    std::int32_t left = beepHigh ? beepLevel : 0;
    std::int32_t right = left;
    state_->main.mix(left, right);
    if (state_->expansion) {
        state_->expansion->mix(left, right);
    }
    sample = {static_cast<std::int16_t>(std::clamp(left, -32768, 32767)),
              static_cast<std::int16_t>(std::clamp(right, -32768, 32767))};
    state_->nextSample += ticksPerSample;
    updateNextEvent();
    return true;
}

void Sound::acknowledge()
{
    interruptPending_ = false;
}

} // namespace ace88

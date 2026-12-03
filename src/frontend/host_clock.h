#pragma once

#include "machine.h"

#include <algorithm>

namespace ace88::frontend {

class HostClock {
public:
    using Nanoseconds = std::uint64_t;

    explicit HostClock(Nanoseconds now, Machine::Tick tick = 0)
        : now_(now), start_(now), tick_(tick) {}

    void resume(Nanoseconds now) { now_ = start_ = now; }

    bool advance(Nanoseconds now)
    {
        start_ = now_;
        now_ = now;
        if (now_ - start_ > maxInterval) {
            start_ = now_ - maxInterval;
            remainder_ = 0;
            return true;
        }
        return false;
    }

    Machine::Tick tickAt(Nanoseconds timestamp) const
    {
        return tick_ + scaledElapsed(timestamp) / nsPerSecond;
    }
    Machine::Tick endTick() const { return tickAt(now_); }

    void finish()
    {
        tick_ = endTick();
        remainder_ = scaledElapsed(now_) % nsPerSecond;
        start_ = now_;
    }

private:
    std::uint64_t scaledElapsed(Nanoseconds timestamp) const
    {
        return (std::clamp(timestamp, start_, now_) - start_) * Machine::ticksPerSecond + remainder_;
    }

    static constexpr auto nsPerSecond = 1'000'000'000ULL;
    static constexpr auto maxInterval = nsPerSecond / 10;
    Nanoseconds now_;
    Nanoseconds start_;
    Machine::Tick tick_;
    std::uint64_t remainder_ = 0;
};

} // namespace ace88::frontend

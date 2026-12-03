#pragma once

#include "sound.h"

#include <limits>
#include <span>
#include <vector>

namespace ace88::frontend {

class AudioResampler {
public:
    explicit AudioResampler(int outputRate);
    void convert(std::span<const StereoSample> input, std::vector<StereoSample>& output,
                 std::size_t frameLimit = std::numeric_limits<std::size_t>::max());
    void reset();
    int outputRate() const { return outputRate_; }

private:
    static constexpr unsigned phaseCount = 256;
    int outputRate_;
    std::size_t radius_ = 0;
    std::uint64_t position_ = 0; // In units of 1 / outputRate_ input frames.
    std::vector<float> kernels_;
    std::vector<StereoSample> pending_;
};

} // namespace ace88::frontend

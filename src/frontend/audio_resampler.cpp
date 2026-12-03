#include "audio_resampler.h"

#include "machine.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace ace88::frontend {
namespace {

constexpr int inputRate = Machine::audioSampleRate;

} // namespace

AudioResampler::AudioResampler(int outputRate) : outputRate_(outputRate)
{
    if (outputRate_ <= 0) {
        throw std::invalid_argument("Invalid playback sample rate");
    }
    if (outputRate_ == inputRate) {
        return;
    }
    const double scale = std::min(1.0, double(outputRate_) / inputRate);
    const double cutoff = 0.9 * scale; // Relative to the input Nyquist frequency.
    radius_ = static_cast<std::size_t>(std::ceil(32 / scale));
    const auto taps = 2 * radius_ + 1;
    kernels_.resize(phaseCount * taps);
    for (unsigned phase = 0; phase < phaseCount; ++phase) {
        auto kernel = std::span(kernels_).subspan(phase * taps, taps);
        double sum = 0;
        for (std::size_t i = 0; i < taps; ++i) {
            const double distance = double(i) - double(radius_) - double(phase) / phaseCount;
            const double angle = std::numbers::pi * distance * cutoff;
            const double sinc = angle == 0 ? 1 : std::sin(angle) / angle;
            const double windowAngle = std::numbers::pi * distance / double(radius_);
            const double window = std::abs(distance) <= double(radius_) ?
                0.42 + 0.5 * std::cos(windowAngle) + 0.08 * std::cos(2 * windowAngle) : 0;
            kernel[i] = static_cast<float>(sinc * window);
            sum += kernel[i];
        }
        // Give every phase unity DC gain, including on constant BEEP output.
        for (auto& weight : kernel) {
            weight = static_cast<float>(weight / sum);
        }
    }
    reset();
}

void AudioResampler::convert(std::span<const StereoSample> input, std::vector<StereoSample>& output,
                             std::size_t frameLimit)
{
    if (outputRate_ == inputRate) {
        input = input.first(std::min(input.size(), frameLimit));
        output.assign(input.begin(), input.end());
        return;
    }
    output.clear();
    pending_.insert(pending_.end(), input.begin(), input.end());
    const auto rate = static_cast<std::uint64_t>(outputRate_);
    const auto taps = 2 * radius_ + 1;
    auto center = static_cast<std::size_t>(position_ / rate);
    const auto sample = [](float value) {
        return static_cast<std::int16_t>(std::lround(std::clamp(value, -32768.0f, 32767.0f)));
    };
    while (center + radius_ < pending_.size() && output.size() < frameLimit) {
        const auto phase = (position_ % rate) * phaseCount / rate;
        const auto* weights = kernels_.data() + phase * taps;
        const auto* frames = pending_.data() + center - radius_;
        float left = 0, right = 0;
        for (std::size_t i = 0; i < taps; ++i) {
            left += weights[i] * frames[i].left;
            right += weights[i] * frames[i].right;
        }
        output.push_back({sample(left), sample(right)});
        position_ += inputRate;
        center = static_cast<std::size_t>(position_ / rate);
    }
    if (center + radius_ < pending_.size()) {
        // Advance past all discarded output positions, preserving the exact phase.
        const auto end = (pending_.size() - radius_) * rate;
        const auto remaining = 1 + (end - position_ - 1) / inputRate;
        position_ += remaining * inputRate;
        center = static_cast<std::size_t>(position_ / rate);
    }
    // Keep the overlap needed to filter the next chunk.
    const auto consumed = center - radius_;
    pending_.erase(pending_.begin(), pending_.begin() + consumed);
    position_ -= consumed * rate;
}

void AudioResampler::reset()
{
    pending_.assign(radius_, StereoSample{});
    position_ = std::uint64_t(radius_) * outputRate_;
}

} // namespace ace88::frontend

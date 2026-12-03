#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ace88 {

class TextDisplay;

struct VideoFrame {
    unsigned width = 0;
    unsigned height = 0;
    std::vector<std::uint32_t> pixels; // 0x00RRGGBB, row-major.
};

class GraphicsDisplay {
    static constexpr unsigned planeRows = 200;
    static constexpr std::uint8_t graphicsEnabled = 0x08;
    static constexpr std::uint8_t colorGraphics = 0x10;
    static constexpr std::uint8_t mono200 = 0x01;

public:
    static constexpr std::size_t planeSize = 0x4000;
    static constexpr unsigned planeCount = 3;
    static constexpr std::uint8_t displayControlMask = graphicsEnabled | colorGraphics | mono200;

    using Planes = std::span<const std::uint8_t, planeCount * planeSize>;

    GraphicsDisplay();

    const VideoFrame& frame() const;
    void setPlaneMask(std::uint8_t data) { hiddenPlanes_ = (data >> 1) & 7; }
    void setDigitalBackground(std::uint8_t data);
    void writePalette(unsigned index, std::uint8_t data, bool analog);
    void latchBeforeRaster(unsigned nextRaster, std::uint8_t control);
    void restartRaster() { unlatchedRaster_ = 0; }
    void captureFrame(Planes planes, TextDisplay& display, std::uint8_t control, bool analog);

private:
    void composeFrame() const;

    struct FrameSource {
        std::vector<std::uint8_t> planes;
        std::vector<std::uint8_t> dots;
        std::array<std::uint8_t, 2 * planeRows> rasterControls{};
        std::array<std::uint32_t, 8> palette{};
        unsigned height = 0;
        unsigned textWidth = 0;
        unsigned textHeight = 0;
        std::uint32_t monoBackground = 0;
        std::uint8_t hiddenPlanes = 0;
        bool analog = false;
        bool showGlyphs = false;
    } source_;
    mutable VideoFrame frame_;
    mutable bool framePending_ = false;
    std::array<std::uint32_t, 8> palette_{};
    std::uint32_t digitalBackground_ = 0;
    std::uint32_t analogBackground_ = 0;
    std::uint8_t hiddenPlanes_ = 0;
    std::array<std::uint8_t, 2 * planeRows> rasterControls_{};
    unsigned unlatchedRaster_ = 0;
};

} // namespace ace88

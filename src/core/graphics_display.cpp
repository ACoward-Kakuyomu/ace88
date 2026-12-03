#include "graphics_display.h"

#include "text_display.h"

#include <algorithm>

namespace ace88 {
namespace {

constexpr unsigned width = 640;
constexpr unsigned bytesPerRow = width / 8;

constexpr std::uint32_t digitalColor(unsigned brg)
{
    const auto blue = (brg & 1) ? 0x0000FFu : 0u;
    const auto red = (brg & 2) ? 0xFF0000u : 0u;
    const auto green = (brg & 4) ? 0x00FF00u : 0u;
    return red | green | blue;
}

constexpr std::uint32_t expandLevel(unsigned level)
{
    return level * 255 / 7;
}

} // namespace

GraphicsDisplay::GraphicsDisplay()
{
    for (unsigned index = 0; index < palette_.size(); ++index) {
        palette_[index] = digitalColor(index);
    }
}

void GraphicsDisplay::setDigitalBackground(std::uint8_t data)
{
    digitalBackground_ = digitalColor(data >> 4);
}

void GraphicsDisplay::writePalette(unsigned index, std::uint8_t data, bool analog)
{
    if (!analog) {
        palette_[index] = digitalColor(data);
        return;
    }
    auto& entry = (data & 0x80) ? analogBackground_ : palette_[index];
    if (data & 0x40) {
        entry = (entry & 0xFF00FF) | (expandLevel(data & 7) << 8);
    } else {
        entry = (entry & 0x00FF00) | (expandLevel((data >> 3) & 7) << 16) |
                expandLevel(data & 7);
    }
}

void GraphicsDisplay::latchBeforeRaster(unsigned nextRaster, std::uint8_t control)
{
    const auto end = std::min(nextRaster, static_cast<unsigned>(rasterControls_.size()));
    std::fill(rasterControls_.begin() + unlatchedRaster_, rasterControls_.begin() + end, control);
    unlatchedRaster_ = end;
}

void GraphicsDisplay::captureFrame(Planes planes, TextDisplay& display, std::uint8_t control,
                                   bool analog)
{
    latchBeforeRaster(static_cast<unsigned>(rasterControls_.size()), control);
    source_.rasterControls = rasterControls_;
    restartRaster();

    source_.planes.assign(planes.begin(), planes.end());
    display.takeCompletedDots(source_.dots);
    source_.textWidth = display.frame().width;
    source_.textHeight = display.frame().height;
    source_.height = display.highResolution() ? 2 * planeRows : planeRows;
    source_.palette = palette_;
    source_.monoBackground = analog ? analogBackground_ : digitalBackground_;
    source_.hiddenPlanes = hiddenPlanes_;
    source_.analog = analog;
    source_.showGlyphs = display.glyphsVisible();
    framePending_ = true;
}

const VideoFrame& GraphicsDisplay::frame() const
{
    if (framePending_) {
        composeFrame();
        framePending_ = false;
    }
    return frame_;
}

void GraphicsDisplay::composeFrame() const
{
    const bool highResolution = source_.height == 2 * planeRows;
    const bool analog = source_.analog;
    const auto& palette = source_.palette;
    const auto& planes = source_.planes;
    const auto dots = std::span<const std::uint8_t>(source_.dots);
    frame_.width = width;
    frame_.height = source_.height;
    frame_.pixels.resize(width * frame_.height);

    for (unsigned y = 0; y < frame_.height; ++y) {
        const auto rasterControl = source_.rasterControls[y];
        const bool colorMode = (rasterControl & colorGraphics) != 0;
        const bool draw200Raster = !highResolution || (y & 1u) == 0;
        const bool drawColor = colorMode && (rasterControl & graphicsEnabled) && draw200Raster;
        const bool mono400 = !(rasterControl & mono200);
        const bool drawMono = !colorMode && (rasterControl & graphicsEnabled) &&
                              (!mono400 || highResolution);
        const unsigned visiblePlanes = (~source_.hiddenPlanes) & (mono400 ? 3u : 7u);
        const auto background = colorMode ? 0 : source_.monoBackground;
        const auto textRow = !dots.empty() && y < source_.textHeight
            ? dots.subspan(y * source_.textWidth, source_.textWidth) : std::span<const std::uint8_t>{};
        const auto colorRow = (highResolution ? y / 2 : y) * bytesPerRow;
        const unsigned monoPlane = y / planeRows; // Blue above red.
        const auto monoRow = monoPlane * planeSize + (y % planeRows) * bytesPerRow;
        const bool fetchMono = drawMono && (mono400 || draw200Raster);
        std::uint8_t monoBits = 0;

        for (unsigned x = 0; x < width; ++x) {
            if (fetchMono && x % 8 == 0) {
                if (mono400) {
                    monoBits = (visiblePlanes & (1u << monoPlane)) ? planes[monoRow + x / 8] : 0;
                } else {
                    monoBits = 0;
                    for (unsigned plane = 0; plane < planeCount; ++plane) {
                        if (visiblePlanes & (1u << plane)) {
                            monoBits |= planes[plane * planeSize + colorRow + x / 8];
                        }
                    }
                }
            }
            const auto dot = x < textRow.size() ? textRow[x] : TextDisplay::noDot;
            const bool hasAttribute = dot != TextDisplay::noDot;
            const bool reverse = source_.showGlyphs && hasAttribute && (dot & TextDisplay::inverted);
            const bool glyph = source_.showGlyphs && hasAttribute && (dot & TextDisplay::ink);
            const unsigned textColor = hasAttribute ? dot & 7 : (analog ? 0u : 7u);
            const auto mask = 0x80u >> (x % 8);
            auto pixel = background;
            if (drawMono) {
                const auto foreground = analog ? palette[textColor] : digitalColor(textColor);
                if (glyph) {
                    pixel = reverse ? 0 : foreground;
                } else if (visiblePlanes && (((monoBits & mask) != 0) != reverse)) {
                    pixel = foreground;
                }
            } else if (glyph != reverse) {
                pixel = !colorMode && analog ? palette[textColor] : digitalColor(textColor);
            } else if (drawColor) {
                const auto offset = colorRow + x / 8;
                unsigned index = 0;
                for (unsigned plane = 0; plane < planeCount; ++plane) {
                    if (planes[plane * planeSize + offset] & mask) {
                        index |= 1u << plane;
                    }
                }
                pixel = palette[index];
            }
            frame_.pixels[y * width + x] = pixel;
        }
    }
}

} // namespace ace88

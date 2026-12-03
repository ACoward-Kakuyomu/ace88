#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace ace88 {

enum class Monitor { kHz15, kHz24 };
using CharacterRom = std::array<std::uint8_t, 256 * 8>;

struct TextFrame {
    unsigned width = 0;
    unsigned height = 0;
    std::vector<std::uint8_t> pixels; // B/R/G in bits 0/1/2, row-major.
};

class TextDisplay {
public:
    explicit TextDisplay(Monitor monitor);

    bool highResolution() const { return monitor_ == Monitor::kHz24; }
    unsigned pixelClock() const;
    unsigned rasterClocks() const { return (columns_ + blankColumns_) * dotsPerCharacter; }
    unsigned rasterAtRowEnd() const { return (scanRow_ + 1) * rasters_; }
    unsigned rowClocks() const;
    bool inVrtc() const { return scanRow_ >= rows_; }
    const TextFrame& frame() const { return frame_; }

    // Each dot carries its cell color, glyph ink before inversion, and reverse signal.
    static constexpr std::uint8_t ink = 0x08;
    static constexpr std::uint8_t inverted = 0x10;
    static constexpr std::uint8_t noDot = 0xFF; // No DMA attribute for this dot.
    bool glyphsVisible() const { return !hidden_; }
    // At VRTC, retain the completed dots and reuse the old buffer on the next raster restart.
    void takeCompletedDots(std::vector<std::uint8_t>& completed)
    {
        dots_.swap(completed);
        if (!displayEnabled_) {
            completed.clear();
        }
    }

    // Returns true when the raster timing restarts.
    bool writeCrtc(std::uint8_t port, std::uint8_t value);
    std::uint8_t readStatus();
    std::uint8_t readDma(unsigned reg);
    void writeDma(unsigned reg, std::uint8_t value);
    void setWide(bool wide) { wide_ = wide; }
    void setHidden(bool hidden) { hidden_ = hidden; }

    struct RowResult {
        unsigned transferredBytes = 0;
        bool vrtcStarted = false;
    };

    RowResult stepRow(std::span<const std::uint8_t, 0x10000> ram,
                      std::span<const std::uint8_t, 0x1000> textRam,
                      const CharacterRom* font);

private:
    enum class Parameters { None, Format, Cursor };

    void applyFormat();
    void restartRaster();
    unsigned transferRow(std::span<std::uint8_t> row, std::span<const std::uint8_t, 0x10000> ram,
                         std::span<const std::uint8_t, 0x1000> textRam);
    void drawRow(std::span<const std::uint8_t> row, const CharacterRom* font);

    static constexpr unsigned maxColumns = 80;
    static constexpr unsigned maxAttributes = 20;
    static constexpr unsigned dotsPerCharacter = 8;

    Monitor monitor_;
    std::array<std::uint8_t, 5> format_;
    Parameters parameters_ = Parameters::None;
    unsigned parameterIndex_ = 0;
    unsigned columns_;
    unsigned rows_;
    unsigned rasters_;
    unsigned blankColumns_;
    unsigned blankRows_;
    unsigned attributePairs_;
    unsigned blinkFrames_;
    unsigned cursorX_ = 0;
    unsigned cursorY_ = 0;
    unsigned cursorStyle_;
    unsigned scanRow_ = 0;
    unsigned blinkFrame_ = 0;
    std::uint8_t color_ = 7;
    std::uint8_t decoration_ = 0;
    std::uint8_t status_ = 0;
    bool colorAttributes_;
    bool displayEnabled_ = false;
    bool cursorEnabled_ = false;
    bool endInterruptMasked_ = false;
    bool reverse_ = false;
    bool wide_ = false;
    bool hidden_ = false;
    TextFrame frame_;
    TextFrame drawing_;
    std::vector<std::uint8_t> dots_;

    std::array<std::uint16_t, 8> dmaRegisters_{};
    std::uint8_t dmaMode_ = 0;
    bool dmaHighByte_ = false;
    bool terminalCount_ = false;
    bool reloadPending_ = false;
};

} // namespace ace88

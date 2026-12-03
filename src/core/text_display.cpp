#include "text_display.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace ace88 {
namespace {

constexpr std::uint8_t displayStatus = 0x10;
constexpr std::uint8_t underrun = 0x08;
constexpr std::uint8_t displayEnd = 0x02;
constexpr std::uint8_t channel2 = 0x04;
constexpr std::uint8_t autoLoad = 0x80;
constexpr std::uint8_t stopAtCount = 0x40;
constexpr std::uint16_t countMask = 0x3FFF;
constexpr std::uint16_t readMode = 0x8000;
constexpr unsigned channel2Address = 4;
constexpr unsigned channel2Count = 5;
constexpr unsigned channel3Address = 6;
constexpr unsigned channel3Count = 7;
constexpr std::uint16_t textRamBase = 0xF000;

// Each mask holds eight output bytes in the host's byte order.
template<unsigned pixelsPerBit>
constexpr auto glyphMasks = [] {
    constexpr unsigned bits = sizeof(std::uint64_t) / pixelsPerBit;
    std::array<std::uint64_t, 1u << bits> masks{};
    for (unsigned pattern = 0; pattern < masks.size(); ++pattern) {
        std::array<std::uint8_t, sizeof(std::uint64_t)> pixels{};
        for (unsigned x = 0; x < pixels.size(); ++x) {
            const auto bit = 1u << (bits - 1 - x / pixelsPerBit);
            pixels[x] = (pattern & bit) ? 0xFF : 0;
        }
        masks[pattern] = std::bit_cast<std::uint64_t>(pixels);
    }
    return masks;
}();

constexpr std::uint64_t eachByte = 0x0101010101010101ull;

} // namespace

TextDisplay::TextDisplay(Monitor monitor)
    : monitor_(monitor),
      format_{0xCE, 0x98, static_cast<std::uint8_t>(monitor == Monitor::kHz24 ? 0x6F : 0x67),
              static_cast<std::uint8_t>(monitor == Monitor::kHz24 ? 0x58 : 0xDE), 0x53}
{
    applyFormat();
}

unsigned TextDisplay::pixelClock() const
{
    return highResolution() ? 21'052'600 : 14'318'181;
}

unsigned TextDisplay::rowClocks() const
{
    return rasterClocks() * rasters_;
}

void TextDisplay::applyFormat()
{
    columns_ = std::min((format_[0] & 0x7Fu) + 2, maxColumns);
    rows_ = (format_[1] & 0x3Fu) + 1;
    blinkFrames_ = ((format_[1] >> 6) + 1) * 16;
    blinkFrame_ = 0;
    rasters_ = (format_[2] & 0x1Fu) + 1;
    cursorStyle_ = (format_[2] >> 5) & 3;
    blankRows_ = (format_[3] >> 5) + 1;
    blankColumns_ = (format_[3] & 0x1Fu) + 2;
    const auto attributeMode = format_[4] >> 5;
    colorAttributes_ = attributeMode == 2;
    attributePairs_ = (attributeMode == 0 || colorAttributes_)
        ? std::min((format_[4] & 0x1Fu) + 1, maxAttributes) : 0;
    restartRaster();
}

void TextDisplay::restartRaster()
{
    scanRow_ = 0;
    color_ = 7;
    decoration_ = 0;
    drawing_.width = columns_ * dotsPerCharacter;
    drawing_.height = rows_ * rasters_;
    drawing_.pixels.assign(drawing_.width * drawing_.height, 0);
    dots_.assign(drawing_.pixels.size(), noDot);
}

bool TextDisplay::writeCrtc(std::uint8_t port, std::uint8_t value)
{
    if (port == 0x51) {
        parameters_ = Parameters::None;
        parameterIndex_ = 0;
        switch (value & 0xE0) {
        case 0x00:
            displayEnabled_ = false;
            status_ = 0;
            parameters_ = Parameters::Format;
            break;
        case 0x20:
            displayEnabled_ = true;
            reverse_ = (value & 1) != 0;
            status_ = 0;
            restartRaster();
            return true;
        case 0x40:
            endInterruptMasked_ = (value & 1) != 0;
            break;
        case 0x80:
            cursorEnabled_ = (value & 1) != 0;
            parameters_ = Parameters::Cursor;
            break;
        case 0xA0:
            status_ &= ~displayEnd;
            break;
        case 0xC0:
            status_ &= ~displayEnd;
            restartRaster();
            return true;
        }
    } else if (parameters_ == Parameters::Format) {
        format_[parameterIndex_++] = value;
        if (parameterIndex_ == format_.size()) {
            parameters_ = Parameters::None;
            applyFormat();
            return true;
        }
    } else if (parameters_ == Parameters::Cursor) {
        if (parameterIndex_++ == 0) {
            cursorX_ = value & 0x7F;
        } else {
            cursorY_ = value & 0x3F;
            parameters_ = Parameters::None;
        }
    }
    return false;
}

std::uint8_t TextDisplay::readStatus()
{
    const auto result = static_cast<std::uint8_t>(status_ | (displayEnabled_ ? displayStatus : 0));
    status_ = 0;
    return result;
}

std::uint8_t TextDisplay::readDma(unsigned reg)
{
    if (reg == 8) {
        const auto status = static_cast<std::uint8_t>((terminalCount_ ? channel2 : 0) |
                                                      (reloadPending_ ? 0x10 : 0));
        terminalCount_ = false;
        return status;
    }
    const auto data = static_cast<std::uint8_t>(dmaRegisters_[reg] >> (dmaHighByte_ ? 8 : 0));
    dmaHighByte_ = !dmaHighByte_;
    return data;
}

void TextDisplay::writeDma(unsigned reg, std::uint8_t value)
{
    if (reg == 8) {
        dmaMode_ = value;
        dmaHighByte_ = false;
        if (!(value & autoLoad)) {
            reloadPending_ = false;
        }
        return;
    }

    const unsigned shift = dmaHighByte_ ? 8 : 0;
    const auto mask = 0xFFu << shift;
    const auto shifted = static_cast<unsigned>(value) << shift;
    dmaRegisters_[reg] = static_cast<std::uint16_t>((dmaRegisters_[reg] & ~mask) | shifted);
    if ((dmaMode_ & autoLoad) && (reg == channel2Address || reg == channel2Count)) {
        auto& reload = dmaRegisters_[reg + (channel3Address - channel2Address)];
        reload = static_cast<std::uint16_t>((reload & ~mask) | shifted);
    }
    dmaHighByte_ = !dmaHighByte_;
}

unsigned TextDisplay::transferRow(std::span<std::uint8_t> row,
                                  std::span<const std::uint8_t, 0x10000> ram,
                                  std::span<const std::uint8_t, 0x1000> textRam)
{
    auto& address = dmaRegisters_[channel2Address];
    auto& count = dmaRegisters_[channel2Count];
    unsigned transferred = 0;
    for (auto& byte : row) {
        if (!(dmaMode_ & channel2)) {
            break;
        }
        if (reloadPending_) {
            address = dmaRegisters_[channel3Address];
            count = dmaRegisters_[channel3Count];
            reloadPending_ = false;
        }
        if ((count & ~countMask) != readMode) {
            break;
        }
        byte = address < textRamBase ? ram[address] : textRam[address - textRamBase];
        ++address;
        ++transferred;
        const auto remaining = count & countMask;
        count = static_cast<std::uint16_t>(readMode | ((remaining - 1u) & countMask));
        if (remaining == 0) {
            terminalCount_ = true;
            if (dmaMode_ & autoLoad) {
                reloadPending_ = true;
            } else if (dmaMode_ & stopAtCount) {
                dmaMode_ &= ~channel2;
            }
        }
    }
    return transferred;
}

void TextDisplay::drawRow(std::span<const std::uint8_t> row, const CharacterRom* font)
{
    const unsigned scaleY = highResolution() ? 2 : 1;
    const bool blinkOn = blinkFrame_ < blinkFrames_;
    // Each marked column clocks the FIFO once. Attribute values stay in DMA order.
    std::array<bool, 0x80> attributeReads{};
    for (unsigned pair = columns_; pair < row.size(); pair += 2) {
        attributeReads[row[pair] & 0x7F] = true;
    }
    unsigned attributeOffset = columns_ + 1;
    for (unsigned column = 0; column < columns_; ++column) {
        if (attributeReads[column]) {
            const auto attribute = row[attributeOffset];
            attributeOffset += 2;
            if (colorAttributes_ && (attribute & 0x08)) {
                color_ = attribute >> 5;
            } else {
                decoration_ = attribute;
            }
        }
        if (wide_ && column % 2 != 0) {
            continue;
        }

        const bool cursor = cursorEnabled_ && column == cursorX_ && scanRow_ == cursorY_ &&
            (!(cursorStyle_ & 1) || blinkOn);
        const bool secret = (decoration_ & 0x01) || ((decoration_ & 0x02) && !blinkOn);
        const bool reverse = (reverse_ != ((decoration_ & 0x04) != 0)) !=
                             (cursor && (cursorStyle_ & 2));
        const auto glyph = row[column] * dotsPerCharacter;
        const auto left = column * dotsPerCharacter;
        const auto pixelColor = eachByte * color_;
        const auto dotColor = eachByte * (color_ | (reverse ? inverted : 0));
        const auto writeDots = [&](unsigned offset, std::uint64_t mask) {
            const auto pixels = (reverse ? ~mask : mask) & pixelColor;
            const auto dots = dotColor | (mask & (eachByte * ink));
            std::memcpy(drawing_.pixels.data() + offset, &pixels, sizeof(pixels));
            std::memcpy(dots_.data() + offset, &dots, sizeof(dots));
        };
        for (unsigned raster = 0; raster < rasters_; ++raster) {
            const auto glyphRow = raster / scaleY;
            auto pattern = !secret && font && glyphRow < dotsPerCharacter ? (*font)[glyph + glyphRow] : 0;
            const bool underline = raster + scaleY >= rasters_;
            if (((decoration_ & 0x10) && raster < scaleY) || ((decoration_ & 0x20) && underline)) {
                pattern = 0xFF;
            }
            if (cursor && !(cursorStyle_ & 2) && underline) {
                pattern ^= 0xFF;
            }
            const auto offset = (scanRow_ * rasters_ + raster) * drawing_.width + left;
            if (wide_) {
                writeDots(offset, glyphMasks<2>[pattern >> 4]);
                if (column + 1 < columns_) {
                    writeDots(offset + dotsPerCharacter, glyphMasks<2>[pattern & 0x0F]);
                }
            } else {
                writeDots(offset, glyphMasks<1>[pattern]);
            }
        }
    }
}

TextDisplay::RowResult TextDisplay::stepRow(std::span<const std::uint8_t, 0x10000> ram,
                                            std::span<const std::uint8_t, 0x1000> textRam,
                                            const CharacterRom* font)
{
    RowResult result;
    if (!inVrtc()) {
        if (displayEnabled_) {
            std::array<std::uint8_t, maxColumns + 2 * maxAttributes> buffer;
            const auto row = std::span(buffer).first(columns_ + attributePairs_ * 2);
            result.transferredBytes = transferRow(row, ram, textRam);
            if (result.transferredBytes == row.size()) {
                drawRow(row, font);
            } else {
                status_ |= underrun;
            }
        }
        ++scanRow_;
        if (inVrtc()) {
            if (displayEnabled_ && !endInterruptMasked_) {
                status_ |= displayEnd;
            }
            if (!displayEnabled_ || hidden_) {
                std::ranges::fill(drawing_.pixels, 0);
            }
            std::swap(frame_, drawing_);
            blinkFrame_ = (blinkFrame_ + 1) % (blinkFrames_ * 2);
            result.vrtcStarted = true;
        }
    } else if (++scanRow_ == rows_ + blankRows_) {
        restartRaster();
    }
    return result;
}

} // namespace ace88

#include "machine.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <string_view>
#include <vector>

namespace {

using ace88::CpuClock;
using ace88::BasicMode;
using ace88::Machine;
using ace88::RomImages;

void expect(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

struct Program {
    std::vector<std::uint8_t> code;

    void bytes(std::initializer_list<std::uint8_t> data)
    {
        code.insert(code.end(), data);
    }

    void at(std::uint8_t opcode, std::uint16_t address)
    {
        bytes({opcode, static_cast<std::uint8_t>(address),
               static_cast<std::uint8_t>(address >> 8)});
    }

    void out(std::uint8_t port, std::uint8_t data) { bytes({0x3E, data, 0xD3, port}); }

    void wordOut(std::uint8_t port, std::uint16_t data)
    {
        out(port, static_cast<std::uint8_t>(data));
        out(port, static_cast<std::uint8_t>(data >> 8));
    }

    void store(std::uint16_t address, std::uint8_t data)
    {
        bytes({0x3E, data});
        at(0x32, address); // LD (nn),A
    }

    void sample(std::uint8_t port, std::uint16_t address)
    {
        bytes({0xDB, port}); // IN A,(n)
        at(0x32, address);
    }

    void waitForVrtc(bool active = true)
    {
        const auto branch = static_cast<std::uint8_t>(active ? 0x28 : 0x20); // JR Z / JR NZ
        bytes({0xDB, 0x40, 0xE6, 0x20, branch, 0xFA});
    }

    void load(RomImages& roms, std::uint16_t address = 0) const
    {
        if (!roms.n88) {
            roms.n88.emplace();
        }
        std::ranges::copy(code, roms.n88->begin() + address);
    }
};

void format(Program& program, bool rows25, std::uint8_t attributes = 0x53)
{
    program.out(0x51, 0x00);
    program.out(0x50, 0xCE); // 80 columns, character DMA
    program.out(0x50, rows25 ? 0x98 : 0x93);
    program.out(0x50, rows25 ? 0x4F : 0x53); // 16/20 rasters, steady block cursor
    program.out(0x50, 0x58); // 26 blank character clocks, three blank rows
    program.out(0x50, attributes); // 53h: transparent color, 20 attribute pairs
}

void glyphExpansion()
{
    constexpr unsigned columns = 33, rows = 2, width = columns * 8;
    std::array<std::uint8_t, 0x10000> ram{};
    std::array<std::uint8_t, 0x1000> textRam{};
    ace88::CharacterRom font{};
    for (unsigned index = 0; index < font.size(); ++index) {
        font[index] = static_cast<std::uint8_t>(index);
    }
    for (const auto monitor : {ace88::Monitor::kHz15, ace88::Monitor::kHz24}) {
        const unsigned scaleY = monitor == ace88::Monitor::kHz24 ? 2 : 1;
        const unsigned rasters = 8 * scaleY;
        for (const bool wide : {false, true}) {
            const unsigned scaleX = wide ? 2 : 1;
            for (unsigned index = 0; index < columns * rows; ++index) {
                ram[index] = static_cast<std::uint8_t>(index / scaleX);
            }
            for (const bool reverse : {false, true}) {
                ace88::TextDisplay display(monitor);
                display.setWide(wide);
                display.writeCrtc(0x51, 0);
                for (auto value : std::array<std::uint8_t, 5>{
                         columns - 2, rows - 1, static_cast<std::uint8_t>(rasters - 1), 0, 0x20}) {
                    display.writeCrtc(0x50, value);
                }
                display.writeDma(8, 0x44);
                display.writeDma(5, columns * rows - 1);
                display.writeDma(5, 0x80);
                display.writeCrtc(0x51, reverse ? 0x21 : 0x20);
                for (unsigned row = 0; row < rows; ++row) {
                    const auto result = display.stepRow(ram, textRam, &font);
                    expect(result.transferredBytes == columns && result.vrtcStarted == (row + 1 == rows),
                           "Glyph expansion preserves DMA transfers and the VRTC edge");
                }
                const auto& frame = display.frame();
                std::vector<std::uint8_t> dots;
                display.takeCompletedDots(dots);
                expect(frame.width == width && frame.height == rows * rasters &&
                       frame.pixels.size() == width * rows * rasters && dots.size() == frame.pixels.size(),
                       "Pixel and dot buffers have room for the clipped final cell");
                for (unsigned y = 0; y < frame.height; ++y) {
                    for (unsigned x = 0; x < width; ++x) {
                        const auto column = x / (8 * scaleX) * scaleX;
                        const auto code = ram[(y / rasters) * columns + column];
                        const auto pattern = font[code * 8 + y % rasters / scaleY];
                        const bool ink = (pattern & (0x80 >> (x / scaleX % 8))) != 0;
                        const auto offset = y * width + x;
                        expect(frame.pixels[offset] == ((ink != reverse) ? 7 : 0) &&
                               dots[offset] == (7 | (ink ? ace88::TextDisplay::ink : 0) |
                                               (reverse ? ace88::TextDisplay::inverted : 0)),
                               "Glyph order, doubling, clipping and reverse match each output dot");
                    }
                }
            }
        }
    }
}

void displayDma()
{
    constexpr unsigned width = 640;
    Program program;
    program.store(0xF000, 'A');
    program.store(0xF001, 'B');
    program.store(0xF002, 'A');
    program.store(0xF003, 'A');
    program.store(0xF050, 0);
    program.store(0xF051, 0x48); // red from column 0
    program.store(0xF052, 1);
    program.store(0xF053, 0x88); // green from column 1
    program.store(0xF054, 2);
    program.store(0xF055, 0x04); // reverse from column 2
    program.store(0xF056, 3);
    program.store(0xF057, 0x01); // secret from column 3
    program.store(0xF058, 4);
    program.store(0xF059, 0x00); // clear decorations at column 4
    program.store(0xF078, 'B'); // first character in second row
    program.store(0x9000, 'B'); // different source for the next frame
    program.out(0x32, 0x10);   // CPU selects main RAM instead of text RAM
    program.out(0x5C, 0x00);   // CPU selects blue GVRAM instead of RAM
    program.out(0x30, 0x01);
    format(program, true);
    program.out(0x51, 0x81);
    program.out(0x50, 4);
    program.out(0x50, 0);
    program.out(0x68, 0x80); // set AUTOLOAD and reset byte selector
    program.out(0x64, 0x00);
    program.out(0x60, 0xA5); // next access uses high byte, even on another register
    program.out(0x60, 0x5A);
    program.out(0x64, 0xF0);
    program.sample(0x60, 0x9804);
    program.sample(0x60, 0x9805);
    program.out(0x65, 0xB7);
    program.out(0x65, 0x8B); // read mode, 3000 bytes
    program.wordOut(0x66, 0x9000);
    program.wordOut(0x67, 0x8BB7);
    program.out(0x68, 0x84);
    program.out(0x51, 0x20);
    program.waitForVrtc();
    program.sample(0x68, 0x9800);
    program.sample(0x68, 0x9801);
    program.sample(0x51, 0x9802);
    program.sample(0x40, 0x9803);
    program.waitForVrtc(false);
    program.waitForVrtc();
    program.sample(0x68, 0x9806); // Clear the second frame's TC.
    program.out(0x53, 1);
    program.waitForVrtc(false);
    program.waitForVrtc();
    program.sample(0x68, 0x9807);
    program.out(0x53, 0);
    program.waitForVrtc(false);
    program.waitForVrtc();
    program.bytes({0x76}); // HALT

    RomImages roms;
    program.load(roms);
    auto& font = roms.font.emplace();
    font['A' * 8] = 0x80;
    font['B' * 8] = 0x40;
    Machine machine({}, roms);
    machine.runUntil(140'000);
    expect(machine.peek(0x9804) == 0x5A && machine.peek(0x9805) == 0xA5,
           "DMA low/high byte toggle must be shared between channels");
    expect(machine.peek(0x9800) == 0x14 && machine.peek(0x9801) == 0x10,
           "DMA TC must clear on read while update remains pending");
    expect((machine.peek(0x9802) & 0x18) == 0x10 && (machine.peek(0x9803) & 0x22) == 0x20,
           "Guest must see display enabled and VRTC asserted in 24 kHz mode");
    const auto& first = machine.textFrame();
    expect(first.width == width && first.height == 400 && first.pixels.size() == width * 400,
           "80x25 CRTC format: expected 640x400 output");
    expect(first.pixels[0] == 2 && first.pixels[1] == 0 && first.pixels[9] == 4,
           "TVRAM glyphs and independent column colors");
    expect(first.pixels[16] == 0 && first.pixels[17] == 4 && first.pixels[24] == 0 &&
           first.pixels[32] == 4, "Reverse, secret, and steady cursor");
    expect(first.pixels[width * 16 + 1] == 4, "Second row starts after 120 DMA bytes");
    machine.runUntil(290'000);
    const auto& second = machine.textFrame();
    expect(second.pixels[0] == 0 && second.pixels[1] == 7,
           "The second frame must come from channel 3's RAM address");
    machine.runUntil(430'000);
    expect((machine.peek(0x9806) & 4) && (machine.peek(0x9807) & 4) &&
           std::ranges::all_of(machine.textFrame().pixels, [](auto pixel) { return pixel == 0; }),
           "53h hides the third frame while DMA continues");
    machine.runUntil(575'000);
    expect(machine.halted() && machine.textFrame().pixels[1] == 7,
           "Clearing 53h restores the next text frame");
}

void attributeFifo()
{
    Program program;
    program.store(0xF005, 'A');
    program.store(0xF008, 'A');
    // Visible read positions are 0, 5 and 8. FIFO values are normal, reverse, normal.
    program.store(0xF050, 5);
    program.store(0xF051, 0x00);
    program.store(0xF052, 8);
    program.store(0xF053, 0x04);
    program.store(0xF054, 0x80);
    program.store(0xF055, 0x00);
    program.store(0xF056, 0x50); // Outside the visible row.
    program.store(0xF057, 0x04);
    for (std::uint16_t address = 0xF058; address < 0xF078; address += 2) {
        program.store(address, 0x80); // Duplicate zero-column read flag.
        program.store(address + 1, 0x04);
    }
    program.out(0x30, 1);
    format(program, true, 0x13); // Transparent monochrome, as used by ROM BASIC.
    program.wordOut(0x64, 0xF000);
    program.wordOut(0x65, 0x8BB7);
    program.out(0x68, 4);
    program.out(0x51, 0x20);
    program.bytes({0x76});

    RomImages roms;
    program.load(roms);
    roms.font.emplace()['A' * 8] = 0x80;
    Machine machine({}, roms);
    machine.runUntil(145'000);
    const auto& frame = machine.videoFrame();
    expect(frame.width == 640 && frame.height == 400, "Attribute FIFO publishes a video frame");
    const auto& pixels = frame.pixels;
    expect(pixels[39] == 0 && pixels[40] == 0 && pixels[41] == 0xFFFFFF &&
           pixels[48] == 0xFFFFFF && pixels[63] == 0xFFFFFF &&
           pixels[64] == 0xFFFFFF && pixels[65] == 0 && pixels[639] == 0,
           "Attribute values leave the FIFO once at each marked visible column in scan order");
}

void rasterGeometry()
{
    for (const auto monitor : {ace88::Monitor::kHz15, ace88::Monitor::kHz24}) {
        const bool high = monitor == ace88::Monitor::kHz24;
        const unsigned scale = high ? 2 : 1;
        for (const bool rows25 : {false, true}) {
            const unsigned rasters = (rows25 ? 8 : 10) * scale;
            const auto lastRow = static_cast<std::uint16_t>(0xF000 + (rows25 ? 24 : 19) * 120);
            Program program;
            program.store(0xF000, 'A');
            program.store(0xF001, 'A');
            program.store(0xF052, 1);
            program.store(0xF053, 0x31); // Secret with upper and lower lines.
            program.store(0xF054, 2);
            program.store(0xF055, 0x00);
            program.store(lastRow, 'A');
            program.store(lastRow + 0x51, 0x04); // Reverse at column 0.
            program.store(lastRow + 0x52, 1);
            program.store(lastRow + 0x53, 0x00); // Normal from column 1.
            program.out(0x30, 1);
            program.out(0x51, 0);
            program.out(0x50, 0xCE);
            program.out(0x50, rows25 ? 0x98 : 0x93);
            program.out(0x50, static_cast<std::uint8_t>(rasters - 1));
            program.out(0x50, high ? (rows25 ? 0x58 : 0x38) : (rows25 ? 0xDE : 0xBE));
            program.out(0x50, 0x53);
            program.out(0x51, 0x81); // Steady underline cursor on a blank cell.
            program.out(0x50, 2);
            program.out(0x50, 0);
            program.wordOut(0x64, 0xF000);
            program.wordOut(0x65, rows25 ? 0x8BB7 : 0x895F);
            program.out(0x68, 4);
            program.out(0x51, 0x20);
            program.bytes({0x76});
            RomImages roms;
            program.load(roms);
            auto& font = roms.font.emplace();
            for (unsigned y = 0; y < 8; ++y) {
                font['A' * 8 + y] = static_cast<std::uint8_t>(0x80u >> y);
            }
            Machine machine({.monitor = monitor}, roms);
            machine.runUntil(145'000);
            const auto& frame = machine.videoFrame();
            expect(frame.width == 640 && frame.height == scale * 200, "Native scanout geometry");
            const unsigned lastRowStart = (frame.height - rasters) * frame.width;
            for (unsigned y = 0; y < rasters; ++y) {
                const bool underline = y >= rasters - scale;
                for (unsigned x = 0; x < 8; ++x) {
                    const bool ink = x == y / scale;
                    expect(frame.pixels[y * 640 + x] == (ink ? 0xFFFFFF : 0),
                           "Glyph ROM rows and padding follow the monitor's raster scale");
                    expect(frame.pixels[y * 640 + 8 + x] ==
                               (y < scale || underline ? 0xFFFFFF : 0),
                           "Secret leaves upper and lower lines visible");
                    expect(frame.pixels[y * 640 + 16 + x] == (underline ? 0xFFFFFF : 0),
                           "Underline cursor appears at the end of the cell");
                    const auto offset = lastRowStart + y * frame.width + x;
                    expect(frame.pixels[offset] == (ink ? 0 : 0xFFFFFF),
                           "The final text row inverts the glyph and its padding at the programmed raster");
                    expect(frame.pixels[offset + 8] == 0, "Reverse does not affect the next cell");
                }
            }
            for (unsigned x = 0; x < 8; ++x) {
                expect(frame.pixels[lastRowStart - frame.width + x] == 0,
                       "The final text row does not cover the preceding raster");
            }
        }
    }
}

void modeDma(ace88::MachineModel model)
{
    Program program;
    program.out(0x32, 0);
    program.store(0xF000, 'A');
    program.out(0x32, 0x10);
    program.store(0xF000, 'B');
    program.out(0x5C, 0);
    program.store(0xF000, 'C');
    program.out(0x30, 1);
    format(program, true);
    program.wordOut(0x64, 0xF000);
    program.wordOut(0x65, 0x8BB7);
    program.out(0x68, 4);
    program.out(0x51, 0x20);
    if (model == ace88::MachineModel::Ma) {
        program.out(0x5F, 0);
        program.out(0xF1, 0);
    }
    program.bytes({0x76});
    RomImages roms;
    program.load(roms);
    auto& font = roms.font.emplace();
    font['A' * 8] = 0x80;
    font['B' * 8] = 0x40;
    font['C' * 8] = 0x20;
    if (model == ace88::MachineModel::Ma) {
        auto dictionary = std::make_shared<RomImages::Dictionary>();
        (*dictionary)[0x3000] = 'D';
        roms.dictionary = dictionary;
    }
    for (const auto mode : {BasicMode::V1S, BasicMode::V1H, BasicMode::V2}) {
        Machine machine({.mode = mode, .model = model}, roms);
        machine.runUntil(145'000);
        const auto& frame = machine.textFrame();
        const unsigned glyphDot = mode == BasicMode::V1S ? 1 : 0;
        expect(frame.width == 640 && frame.pixels[glyphDot] == 7 &&
               frame.pixels[1 - glyphDot] == 0 && frame.pixels[2] == 0,
               "Text DMA uses main RAM in V1S and physical text RAM in V1H/V2");
        if (model == ace88::MachineModel::Ma) {
            expect(machine.peek(0xF000) == 'D', "CPU reads dictionary ROM while DMA uses text RAM");
        }
    }
}

void dmaWait()
{
    constexpr std::uint8_t leaveCrtcRunning = 0x40;
    constexpr std::uint8_t stopCrtc = 0x00;
    constexpr std::uint8_t dmaEnabled = 0x44, dmaDisabled = 0x40; // Stop at terminal count.
    const auto haltTime = [](ace88::MachineConfig config, std::uint8_t textMask, std::uint8_t crtcCommand,
                             std::uint8_t dmaMode, unsigned byteCount = 3000) {
        Program program;
        program.store(0xF000, 'A');
        program.out(0x30, 1);
        format(program, true);
        program.wordOut(0x64, 0xF000);
        program.wordOut(0x65, static_cast<std::uint16_t>(0x8000 | (byteCount - 1)));
        program.out(0x68, dmaEnabled);
        program.out(0x51, 0x20); // Start the same raster in every case.
        program.out(0x53, textMask);
        program.out(0x51, crtcCommand);
        program.out(0x68, dmaMode);
        program.at(0x01, 6000); // LD BC,6000
        program.bytes({0x0B,0x78,0xB1,0x20,0xFB}); // DEC BC / LD A,B / OR C / JR NZ
        program.sample(0x68, 0x9000);
        program.bytes({0x76});
        RomImages roms;
        program.load(roms);
        roms.font.emplace()['A' * 8] = 0x80;
        Machine machine(config, roms);
        machine.runUntil(145'000);
        const bool transfers = crtcCommand == leaveCrtcRunning && dmaMode == dmaEnabled;
        const auto& pixels = machine.textFrame().pixels;
        expect(!pixels.empty() && pixels[0] == (textMask == 0 && transfers && byteCount == 3000 ? 7 : 0),
               "The first frame reflects the text mask and transfer state");
        while (!machine.halted() && machine.now() < 500'000) {
            machine.runUntil(machine.now() + (config.clock == CpuClock::MHz4 ? 2 : 1));
        }
        expect(machine.halted(), "The fixed instruction loop reaches HALT");
        expect(((machine.peek(0x9000) & 4) != 0) == transfers,
               "Terminal count is reached even while the glyphs are masked");
        return machine.now();
    };

    for (const auto config : {ace88::MachineConfig{.mode = BasicMode::V1S},
                              ace88::MachineConfig{.memoryWait = true, .mode = BasicMode::V1S},
                              ace88::MachineConfig{.mode = BasicMode::V1H},
                              ace88::MachineConfig{.mode = BasicMode::V2},
                              ace88::MachineConfig{.clock = CpuClock::MHz8, .mode = BasicMode::V1S}}) {
        const auto visible = haltTime(config, 0, leaveCrtcRunning, dmaEnabled);
        const auto hidden = haltTime(config, 1, leaveCrtcRunning, dmaEnabled);
        const auto noDma = haltTime(config, 0, leaveCrtcRunning, dmaDisabled);
        const auto noCrtc = haltTime(config, 0, stopCrtc, dmaEnabled);
        const auto partial = haltTime(config, 0, leaveCrtcRunning, dmaEnabled, 4);
        const bool stealsBus = config.clock == CpuClock::MHz4 && config.mode == BasicMode::V1S;
        expect(visible == hidden && noDma == noCrtc &&
                   visible == noDma + (stealsBus ? 3000 * 6 * 2 : 0) &&
                   partial == noDma + (stealsBus ? 4 * 6 * 2 : 0),
               "Only V1S at 4 MHz stalls for exactly the bytes transferred, including masked text");
    }
}

void displayModes()
{
    Program program;
    program.store(0xF000, 'A');
    program.store(0xF001, 'A'); // skipped in 40-column output
    program.store(0xF002, 'B');
    program.out(0x30, 0x00);
    format(program, false);
    program.wordOut(0x64, 0xF000);
    program.wordOut(0x65, 0x895F); // 2400 bytes
    program.out(0x68, 0x44);     // stop at TC
    program.out(0x51, 0x20);
    program.waitForVrtc();
    program.out(0x51, 0x00);
    program.sample(0x51, 0x9800);
    program.wordOut(0x64, 0xF000);
    program.wordOut(0x65, 0x8000); // one byte, then stop
    program.out(0x68, 0x44);
    program.out(0x51, 0x20);
    program.waitForVrtc();
    program.sample(0x51, 0x9801);
    program.sample(0x51, 0x9802);
    program.sample(0x68, 0x9803);
    program.bytes({0x76});

    RomImages roms;
    program.load(roms);
    auto& font = roms.font.emplace();
    font['A' * 8] = 0x80;
    font['B' * 8] = 0x40;
    Machine machine({}, roms);
    machine.runUntil(140'000);
    const auto& frame = machine.textFrame();
    expect(frame.width == 640 && frame.height == 400 && frame.pixels[0] == 7 &&
           frame.pixels[1] == 7 && frame.pixels[16] == 0 && frame.pixels[18] == 7 &&
           frame.pixels[19] == 7, "40-column output doubles even character positions");
    expect((machine.peek(0x9800) & 0x10) == 0, "CRTC reset must stop display");
    machine.runUntil(290'000);
    expect(machine.halted() && (machine.peek(0x9801) & 0x18) == 0x18 &&
           (machine.peek(0x9802) & 0x18) == 0x10 && (machine.peek(0x9803) & 4) == 4,
           "Restarted short DMA must underrun, stop at TC and clear CRTC flags on read");
    expect(std::ranges::all_of(machine.textFrame().pixels, [](auto pixel) { return pixel == 0; }),
           "An incomplete row must be blank");
}

void displayBlink()
{
    Program program;
    program.store(0xF000, 'A');
    program.store(0xF002, 0);
    program.store(0xF003, 2); // Blink from column zero.
    program.sample(0x40, 0x9800);
    program.out(0x51, 0x00);
    for (const auto parameter : std::array<std::uint8_t, 5>{0x80, 0, 0x67, 4, 0x40}) {
        program.out(0x50, parameter); // 2x1, 8 rasters, 1 attribute pair.
    }
    program.out(0x51, 0x81);
    program.out(0x50, 1);
    program.out(0x50, 0);
    program.out(0x68, 0x80); // Reload with the same four bytes.
    program.wordOut(0x64, 0xF000);
    program.wordOut(0x65, 0x8003);
    program.out(0x68, 0x84);
    program.out(0x51, 0x20);
    program.bytes({0x76});

    RomImages roms;
    program.load(roms);
    roms.font.emplace()['A' * 8] = 0x80;
    Machine machine({CpuClock::MHz4, false, ace88::Monitor::kHz15}, roms);
    machine.runUntil(2'500);
    const auto& frame = machine.textFrame();
    expect((machine.peek(0x9800) & 2) == 2 && frame.width == 16 && frame.height == 8 &&
           frame.pixels[0] == 7 && frame.pixels[8] == 7, "15 kHz output and visible blink phase");
    machine.runUntil(12'000);
    expect(frame.pixels[0] == 0 && frame.pixels[8] == 0,
           "Blinking glyph and cursor become hidden after virtual frames");
    machine.runUntil(21'000);
    expect(frame.pixels[0] == 7 && frame.pixels[8] == 7, "Blink phase repeats in virtual time");
}

void keyboard()
{
    Program program;
    program.sample(0x02, 0x9000);
    program.sample(0x08, 0x9001);
    program.sample(0x09, 0x9002);
    program.sample(0x0C, 0x9003);
    program.sample(0x01, 0x9004);
    program.sample(0x0F, 0x9005);
    program.at(0xC3, 0); // repeat IN instructions
    RomImages roms;
    program.load(roms);
    Machine machine({}, roms);
    expect(machine.setKey(400, 2, 1, true) && machine.peek(0x9000) == 0xFF,
           "Key press is applied after reaching its deadline");
    expect(machine.setKey(400, 2, 2, true) && machine.setKey(400, 8, 6, true) &&
           machine.setKey(400, 12, 0, true), "Press A+B, SHIFT, and F6");
    expect(machine.setKey(400, 14, 0, true) && machine.setKey(400, 14, 1, true),
           "Press both RETURN keys");
    machine.runUntil(800);
    expect(machine.peek(0x9000) == 0xF9 && machine.peek(0x9001) == 0xBF &&
           machine.peek(0x9002) == 0xFD && machine.peek(0x9003) == 0xFE &&
           machine.peek(0x9004) == 0x7F && machine.peek(0x9005) == 0xFF,
           "Active-low matrix and F6/RETURN aliases");
    expect(machine.setKey(800, 8, 6, false) && machine.setKey(800, 14, 0, false),
           "Release the physical SHIFT and the main RETURN");
    machine.runUntil(1200);
    expect(machine.peek(0x9001) == 0xBF && machine.peek(0x9004) == 0x7F,
           "Shared bits stay held after releasing one source");
    expect(machine.setKey(1200, 12, 0, false) && machine.setKey(1200, 14, 1, false) &&
           machine.setKey(1200, 2, 1, false) && !machine.setKey(1199, 2, 2, false) &&
           !machine.setKey(1600, 15, 0, true), "Release keys and reject stale/invalid events");
    machine.runUntil(1600);
    expect(machine.peek(0x9000) == 0xFB && machine.peek(0x9001) == 0xFF &&
           machine.peek(0x9004) == 0xFF, "Independent releases and timestamp ordering");
}

RomImages irqRom(std::uint8_t mask, std::uint8_t threshold, bool waitVrtc, bool rearm)
{
    Program main;
    main.bytes({0xF3, 0x31, 0x00, 0xBF, 0x3E, 0x20, 0xED, 0x47, 0xED, 0x5E});
    // DI; LD SP,BF00h; LD A,20h; LD I,A; IM 2
    main.out(0xE6, mask);
    main.out(0xE4, threshold);
    if (waitVrtc) {
        main.waitForVrtc();
        main.out(0xE6, 0x03);
    }
    main.bytes({0xFB}); // EI
    const auto halt = static_cast<std::uint16_t>(main.code.size());
    main.bytes({0x76});
    main.at(0xC3, halt);

    RomImages roms;
    main.load(roms);
    Program vectors;
    vectors.bytes({0x00, 0x03, 0x20, 0x03});
    vectors.load(roms, 0x2002);
    Program video;
    video.store(0x9000, 0x02);
    if (rearm) {
        video.out(0xE4, threshold);
    }
    video.bytes({0xFB, 0xED, 0x4D}); // EI; RETI
    video.load(roms, 0x0300);
    Program timer;
    timer.at(0x3A, 0x9000); // Record which IRQ had run when the timer was acknowledged.
    timer.at(0x32, 0x9001);
    timer.store(0x9002, 0x04);
    timer.bytes({0xFB, 0xED, 0x4D});
    timer.load(roms, 0x0320);
    return roms;
}

void timerDeadline(CpuClock clock)
{
    Machine machine({clock, true}, irqRom(1, 3, false, false));
    machine.runUntil(13'311);
    expect(machine.halted() && machine.peek(0x9002) == 0, "Timer must not fire early");
    machine.runUntil(13'650);
    expect(machine.peek(0x9002) == 4 && machine.peek(0x9000) == 0,
           "600 Hz IM 2 timer vector under either CPU clock");
}

void priority(CpuClock clock, bool rearm, std::uint8_t level = 0x03)
{
    Machine machine({clock}, irqRom(3, level, true, rearm));
    machine.runUntil(127'000);
    expect(machine.peek(0x9000) == 0, "VRTC not due before the first visible interval ends");
    machine.runUntil(132'000);
    expect(machine.peek(0x9000) == 2 &&
           machine.peek(0x9002) == (rearm ? 4 : 0) &&
           machine.peek(0x9001) == (rearm ? 2 : 0),
           "VRTC wins over pending timer; timer waits for E4h rearm");
}

void timerMask(bool threshold)
{
    Machine machine({}, irqRom(threshold ? 1 : 0, threshold ? 2 : 3, !threshold, true));
    if (threshold) {
        machine.runUntil(40'000);
        expect(machine.peek(0x9002) == 0, "E4h=2 excludes the timer");
    } else {
        machine.runUntil(132'000);
        expect(machine.peek(0x9000) == 0 && machine.peek(0x9002) == 0,
               "Enabling E6h must not revive a masked request");
        machine.runUntil(135'000);
        expect(machine.peek(0x9002) == 4, "New timer request after enabling E6h");
    }
}

void interrupts()
{
    timerDeadline(CpuClock::MHz4);
    timerDeadline(CpuClock::MHz8);
    priority(CpuClock::MHz4, false);
    priority(CpuClock::MHz4, true);
    priority(CpuClock::MHz8, true);
    priority(CpuClock::MHz4, false, 0x08);
    priority(CpuClock::MHz4, true, 0x08);
    timerMask(true);
    timerMask(false);
}

void calendar()
{
    Program program;
    const auto command = [&](std::uint8_t value) {
        program.out(0x10, value);
        program.out(0x40, 2);
        program.out(0x40, 0);
    };
    const auto shift = [&] {
        program.out(0x40, 4);
        program.out(0x40, 0);
    };
    const auto serialCommand = [&](std::uint8_t value) {
        for (unsigned bit = 0; bit < 4; ++bit) {
            program.out(0x10, (value & (1u << bit)) ? 8 : 0);
            shift();
        }
        command(7);
    };
    const auto read = [&](std::uint16_t address, unsigned bits) {
        for (unsigned bit = 0; bit < bits; ++bit) {
            program.sample(0x40, static_cast<std::uint16_t>(address + bit));
            shift();
        }
    };
    command(3);
    program.bytes({0xDB, 0x00, 0xE6, 0x01, 0x20, 0xFA}); // Wait for key row 0, active low.
    command(1);
    read(0x9000, 40);
    command(3);
    command(1);
    read(0x9028, 40);
    serialCommand(3);
    serialCommand(1);
    read(0x9050, 48);
    constexpr std::uint64_t endOfDay = 0x891601235958;
    for (unsigned bit = 0; bit < 48; ++bit) {
        program.out(0x10, ((endOfDay >> bit) & 1) ? 8 : 0);
        shift();
    }
    serialCommand(2);
    program.bytes({0xDB, 0x00, 0xE6, 0x02, 0x20, 0xFA});
    serialCommand(3);
    serialCommand(1);
    read(0x9080, 48);
    program.bytes({0xDB, 0x00, 0xE6, 0x04, 0x20, 0xFA});
    serialCommand(3);
    serialCommand(1);
    read(0x90B0, 48);
    program.bytes({0x76});
    RomImages roms;
    program.load(roms);

    Machine machine({}, roms);
    machine.setKey(Machine::ticksPerSecond, 0, 0, true);
    machine.setKey(2 * Machine::ticksPerSecond, 0, 1, true);
    machine.setKey(4 * Machine::ticksPerSecond + 20'000, 0, 2, true);
    machine.runUntil(4 * Machine::ticksPerSecond + 40'000);
    const auto check = [&](std::uint16_t address, std::uint64_t expected, unsigned bits) {
        for (unsigned bit = 0; bit < bits; ++bit) {
            expect((machine.peek(static_cast<std::uint16_t>(address + bit)) & 0x10) ==
                       (((expected >> bit) & 1) << 4),
                   "Serial calendar reports the latched date and BCD time, least-significant bit first");
        }
    };
    check(0x9000, 0x1601000000, 40); // January 1, Saturday, 00:00:00, preserved across the second boundary.
    check(0x9028, 0x1601000001, 40); // A new snapshot sees 00:00:01.
    check(0x9050, 0x001601000001, 48); // Serial commands also expose the year byte.
    check(0x9080, endOfDay, 48); // The counter is held between Time Set and the next command.
    check(0x90B0, 0x891002000000, 48); // Midnight advances the date and weekday.
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string_view suite = argc > 1 ? argv[1] : "";
    if (suite == "text") {
        glyphExpansion();
        displayDma();
        attributeFifo();
        rasterGeometry();
        displayModes();
        displayBlink();
    } else if (suite == "keyboard") {
        keyboard();
    } else if (suite == "mode-dma") {
        modeDma(ace88::MachineModel::Fa);
        modeDma(ace88::MachineModel::Ma);
    } else if (suite == "dma-wait") {
        dmaWait();
    } else if (suite == "interrupts") {
        interrupts();
    } else if (suite == "calendar") {
        calendar();
    } else {
        return 2;
    }
}

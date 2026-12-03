#include "machine.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

namespace {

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

    void store(std::uint16_t address, std::uint8_t data)
    {
        bytes({0x3E, data});
        at(0x32, address); // LD (nn),A
    }

    void readTo(std::uint16_t address, std::uint16_t destination)
    {
        at(0x3A, address); // LD A,(nn)
        at(0x32, destination);
    }

    void sample(std::uint8_t port, std::uint16_t destination)
    {
        bytes({0xDB, port}); // IN A,(n)
        at(0x32, destination);
    }

    void waitForVrtc(bool active = true)
    {
        const auto branch = static_cast<std::uint8_t>(active ? 0x28 : 0x20);
        bytes({0xDB, 0x40, 0xE6, 0x20, branch, 0xFA});
    }

    void startTextDma()
    {
        out(0x68, 0x80); // AUTOLOAD and reset the byte selector.
        out(0x64, 0x00);
        out(0x64, 0xF0); // Source F000h.
        out(0x65, 0xB7);
        out(0x65, 0x8B); // Read 3000 bytes.
        out(0x68, 0x84);
        out(0x51, 0x20);
    }

    RomImages roms() const
    {
        RomImages images;
        std::ranges::copy(code, images.n88.emplace().begin());
        return images;
    }
};

void alu()
{
    Program p;
    p.store(0xC000, 0x99); // Main RAM.
    p.store(0xF000, 0x66); // Fast text RAM.
    p.store(0xBFFF, 0x5A);
    p.out(0x35, 0x80); // GAM alone cannot enable the ALU.
    for (unsigned plane = 0; plane < 3; ++plane) {
        p.out(static_cast<std::uint8_t>(0x5C + plane), 0);
        p.store(0xC000, std::array{0x55, 0x33, 0x0F}[plane]);
        p.store(0xC020, std::array{0xFF, 0xC9, 0xFF}[plane]); // RET for compare color 7.
        p.store(0xC100, std::array{0xA5, 0x81, 0x3C}[plane]);
        p.store(0xC103, 0xA6);
        p.store(0xC104, 0xB7);
    }
    p.out(0x32, 0x40);
    p.out(0x5E, 0xFF);
    p.sample(0x5C, 0x9020);
    p.out(0x35, 0);
    p.readTo(0xC000, 0x9021);
    p.readTo(0xF000, 0x9022);
    p.out(0x53, 0x0F);
    p.out(0x35, 0x80);
    p.readTo(0xBFFF, 0x9023);
    p.sample(0x34, 0x9024);
    p.sample(0x35, 0x9025);
    p.out(0x34, 0x42); // Clear blue, set red, invert green.
    p.store(0xC100, 0x0F);
    p.out(0x34, 0x77); // Preserve all planes.
    p.store(0xC100, 0xFF);
    for (unsigned color = 0; color < 8; ++color) {
        p.out(0x35, static_cast<std::uint8_t>(0x80 | color));
        p.readTo(0xC000, static_cast<std::uint16_t>(0x9000 + color));
    }
    p.waitForVrtc(); // The host peeks at another ALU address before the frame and copies.
    p.out(0x32, 0x00);
    p.out(0x32, 0x40);
    p.out(0x35, 0x90);
    p.store(0xC101, 0xE1);
    p.store(0xC102, 0x00);
    p.out(0x35, 0xA3);
    p.store(0xC103, 0x00);
    p.out(0x35, 0xB4);
    p.store(0xC104, 0xFF);
    p.out(0x35, 0x87);
    p.at(0x31, 0xBFFF); // LD SP,BFFFh
    p.at(0xCD, 0xC020); // CALL C020h, fetching RET through the ALU.
    p.out(0x35, 0x90);
    p.store(0xFFFF, 0x00);
    p.out(0x32, 0);
    p.readTo(0xC000, 0x9026);
    p.readTo(0xF000, 0x9027);
    for (unsigned plane = 0; plane < 3; ++plane) {
        p.out(static_cast<std::uint8_t>(0x5C + plane), 0);
        const auto result = static_cast<std::uint16_t>(0x9030 + 8 * plane);
        for (unsigned byte = 0; byte < 5; ++byte) {
            p.readTo(static_cast<std::uint16_t>(0xC100 + byte),
                     static_cast<std::uint16_t>(result + byte));
        }
        p.readTo(0xFFFF, result + 5);
        p.readTo(0xC000, result + 6);
    }
    p.bytes({0x76}); // HALT

    Machine machine({}, p.roms());
    machine.runUntil(10'000);
    for (unsigned color = 0; color < 8; ++color) {
        expect(machine.peek(static_cast<std::uint16_t>(0x9000 + color)) == (0x80 >> color),
               "ALU comparison returns the matching pixel mask for each color");
    }
    expect(machine.peek(0xC020) == 0xC9, "ALU peek observes the current comparison");
    machine.runUntil(140'000);
    expect(machine.halted(), "CPU instruction fetch through the ALU returns RET");
    expect(machine.peek(0x9020) == 0xF8 && machine.peek(0x9021) == 0x99 &&
           machine.peek(0x9022) == 0x66 && machine.peek(0x9023) == 0x5A &&
           machine.peek(0x9024) == 0xFF && machine.peek(0x9025) == 0xFF &&
           machine.peek(0x9026) == 0x99 && machine.peek(0x9027) == 0x66,
           "Overlay selection, write-only ports, and memory outside the overlay");
    constexpr std::array expected{
        std::array{0xA0, 0x55, 0x55, 0x33, 0xB7, 0xFF, 0x55},
        std::array{0x8F, 0x33, 0x33, 0xA6, 0x55, 0xC9, 0x33},
        std::array{0x33, 0x0F, 0x0F, 0xA6, 0xB7, 0xFF, 0x0F},
    };
    for (unsigned plane = 0; plane < expected.size(); ++plane) {
        for (unsigned byte = 0; byte < expected[plane].size(); ++byte) {
            const auto address = static_cast<std::uint16_t>(0x9030 + 8 * plane + byte);
            expect(machine.peek(address) == expected[plane][byte],
                   "ALU writes, latch retention across peek, VRTC and GVAM, and fetch side effect");
        }
    }
}

std::uint32_t pixel(const Machine& machine, unsigned x, unsigned y)
{
    const auto& frame = machine.videoFrame();
    return frame.pixels.at(y * frame.width + x);
}

void color()
{
    Program p;
    p.out(0x31, 0x19);
    p.out(0x53, 0x0E); // Plane masks have no effect in color mode.
    p.store(0xF002, 'A');
    p.store(0xF050, 2);
    p.store(0xF051, 0xA8); // Cyan text from column 2.
    p.out(0x5C, 0);
    p.store(0xC000, 0x55);
    p.store(0xC001, 0x80);
    p.store(0xC002, 0xC0);
    p.store(0xFE7F, 0x01);
    p.store(0xFE80, 0xFF); // Offscreen.
    p.out(0x5D, 0);
    p.store(0xC000, 0x33);
    p.out(0x5E, 0);
    p.store(0xC000, 0x0F);
    p.startTextDma();
    p.waitForVrtc();
    p.out(0x5C, 0);
    p.store(0xC003, 0x80); // Visible starting with the next completed frame.
    p.out(0x5F, 0);
    p.store(0xF004, 'A');
    p.out(0x52, 0x20);
    p.out(0x54, 0x04); // Black pixels now resolve to green, even with a red background register.
    p.out(0x32, 0x20);
    p.out(0x59, 0x11); // Entry 5, red 2 and blue 1. Keep green at 7.
    p.waitForVrtc(false);
    p.waitForVrtc();
    p.out(0x59, 0x45); // Entry 5, green 5. Keep red and blue.
    p.waitForVrtc(false);
    p.waitForVrtc();
    p.out(0x32, 0x00); // Changing PMODE alone preserves the entry.
    p.waitForVrtc(false);
    p.waitForVrtc();
    p.out(0x31, 0x11); // GRAPH off.
    p.waitForVrtc(false);
    p.waitForVrtc();
    p.bytes({0x76});

    auto roms = p.roms();
    roms.font.emplace()['A' * 8] = 0x80;
    Machine machine({}, roms);
    expect(machine.videoFrame().pixels.empty(), "No video frame before the first VRTC");
    machine.runUntil(175'000); // The next frame has already begun scanning the changed text.
    const auto& frame = machine.videoFrame();
    expect(frame.width == 640 && frame.height == 400 && frame.pixels.size() == 640 * 400,
           "Color mode produces 640x400 scanout on the 24 kHz monitor");
    constexpr std::array<std::uint32_t, 8> colors{
        0x000000, 0x0000FF, 0xFF0000, 0xFF00FF, 0x00FF00, 0x00FFFF, 0xFFFF00, 0xFFFFFF,
    };
    for (unsigned x = 0; x < colors.size(); ++x) {
        expect(pixel(machine, x, 0) == colors[x] && pixel(machine, x, 1) == 0,
               "All BRG plane combinations, MSB first on alternate rasters");
    }
    expect(pixel(machine, 8, 0) == 0x0000FF && pixel(machine, 9, 0) == 0 &&
           pixel(machine, 24, 0) == 0 && pixel(machine, 32, 0) == 0 &&
           pixel(machine, 639, 398) == 0x0000FF && pixel(machine, 638, 398) == 0 &&
           pixel(machine, 639, 399) == 0,
           "Color stride, frame-time GVRAM and text, and last visible byte");
    machine.runUntil(290'000);
    expect(frame.pixels[0] == 0 && frame.pixels[24] == 0,
           "Advancing the guest alone leaves the last requested RGB frame intact");
    expect(pixel(machine, 0, 0) == 0x00FF00 && pixel(machine, 5, 0) == 0x48FF24 &&
           pixel(machine, 0, 1) == 0 && pixel(machine, 24, 0) == 0x0000FF &&
           pixel(machine, 32, 0) == 0x00FFFF,
           "The next requested frame uses the completed palette, GVRAM and text");
    machine.runUntil(430'000);
    expect(pixel(machine, 5, 0) == 0x48B624, "Green-only analog write");
    expect(pixel(machine, 16, 0) == 0x00FFFF && pixel(machine, 17, 0) == 0x0000FF &&
           pixel(machine, 16, 1) == 0x00FFFF && pixel(machine, 17, 1) == 0,
           "Text overlays color graphics and keeps its basic color after a palette change");
    machine.runUntil(575'000);
    expect(pixel(machine, 5, 0) == 0x48B624, "PMODE switch preserves palette components");
    machine.runUntil(720'000);
    expect(machine.halted() && pixel(machine, 5, 0) == 0, "GRAPH disables color scanout");

    Machine lowResolution({.monitor = ace88::Monitor::kHz15}, roms);
    lowResolution.runUntil(115'000);
    expect(lowResolution.videoFrame().height == 200 &&
           pixel(lowResolution, 639, 199) == 0x0000FF,
           "15 kHz color retains all 200 graphics lines");
}

void mono()
{
    Program p;
    p.out(0x31, 0x08);
    p.out(0x52, 0x10); // Blue digital background.
    p.out(0x56, 0x04); // Graph palette must not affect digital red attribute 2.
    p.store(0xF001, 'A');
    p.store(0xF002, 'A');
    p.store(0xF050, 0);
    p.store(0xF051, 0x48); // Red attribute from column 0.
    p.store(0xF052, 1);
    p.store(0xF053, 0xC8); // Yellow glyph in column 1.
    p.store(0xF054, 2);
    p.store(0xF055, 0x08); // Black glyph in column 2.
    p.store(0xF056, 3);
    p.store(0xF057, 0xE8); // White for the rest of the frame.
    p.out(0x5C, 0);
    p.store(0xC000, 0x80);
    p.store(0xC001, 0x80);
    p.store(0xFE7F, 0x01);
    p.store(0xFE80, 0x80);
    p.out(0x5D, 0);
    p.store(0xC000, 0x40);
    p.store(0xFE7F, 0x01);
    p.out(0x5E, 0);
    p.store(0xC000, 0x20);
    p.startTextDma();
    p.waitForVrtc();
    p.out(0x53, 0x03); // Text hidden, upper plane hidden.
    p.out(0x52, 0x20); // Red digital background.
    p.waitForVrtc(false);
    p.waitForVrtc();
    p.out(0x53, 0x05); // Text hidden, lower plane hidden.
    p.out(0x32, 0x20);
    p.out(0x5B, 0x90); // Analog background: red 2, blue 0.
    p.out(0x54, 0xC3); // Analog background: green 3.
    p.waitForVrtc(false);
    p.waitForVrtc();
    p.out(0x51, 0x00); // Stop the CRTC.
    p.out(0x54, 0x07); // Analog palette 0 is blue, separate from background.
    p.waitForVrtc(false);
    p.waitForVrtc();
    p.bytes({0x76});

    auto roms = p.roms();
    roms.font.emplace()['A' * 8] = 0x80;
    Machine machine({}, roms);
    machine.runUntil(140'000);
    expect(machine.videoFrame().width == 640 && machine.videoFrame().height == 400,
           "Native 640x400 monochrome scanout");
    expect(pixel(machine, 0, 0) == 0xFF0000 && pixel(machine, 0, 1) == 0x0000FF &&
           pixel(machine, 2, 0) == 0x0000FF, "Attribute on a blank cell, independent rasters and unused green plane");
    expect(pixel(machine, 8, 0) == 0xFFFF00 && pixel(machine, 16, 0) == 0 &&
           pixel(machine, 17, 0) == 0x0000FF, "Text overlay distinguishes black ink from a blank dot");
    expect(pixel(machine, 639, 199) == 0xFFFFFF && pixel(machine, 0, 200) == 0x0000FF &&
           pixel(machine, 1, 200) == 0xFFFFFF && pixel(machine, 639, 399) == 0xFFFFFF,
           "400-line split uses the red plane from its start and ignores blue padding");
    machine.runUntil(290'000);
    expect(pixel(machine, 0, 0) == 0xFF0000 && pixel(machine, 8, 0) == 0xFF0000 &&
           pixel(machine, 1, 200) == 0xFFFFFF, "Upper plane and text hide independently of the lower plane");
    machine.runUntil(430'000);
    expect(pixel(machine, 0, 0) == 0x00FF00 && pixel(machine, 639, 199) == 0xFFFFFF &&
           pixel(machine, 1, 200) == 0x486D00 &&
           pixel(machine, 17, 0) == 0x486D00, "Lower mask, separate analog background, and hidden text attributes");
    machine.runUntil(575'000);
    expect(machine.halted() && pixel(machine, 0, 0) == 0x0000FF &&
           pixel(machine, 1, 0) == 0x486D00,
           "CRTC stop selects analog palette zero for lit pixels and preserves the background");
}

void monochromePlanes()
{
    for (const auto monitor : {ace88::Monitor::kHz15, ace88::Monitor::kHz24}) {
        for (const auto mask : {0u, 2u, 4u, 8u, 0x0Eu}) {
            Program p;
            p.out(0x31, 0x19);
            p.out(0x53, static_cast<std::uint8_t>(mask | 1)); // Store mask in color mode.
            p.out(0x31, 0x09);
            p.out(0x52, 0x10);
            p.out(0x56, 0x04);
            p.store(0xF051, 0x48); // Red on the text row, even with glyphs hidden.
            for (unsigned plane = 0; plane < 3; ++plane) {
                p.out(static_cast<std::uint8_t>(0x5C + plane), 0);
                p.store(0xC000, static_cast<std::uint8_t>((0x80 >> plane) | 0x10));
                p.readTo(0xC000, static_cast<std::uint16_t>(0x9100 + plane));
            }
            p.out(0x5C, 0);
            p.store(0xC050, 0x08); // A different dot on the next graphics line.
            p.startTextDma();
            p.bytes({0x76});
            Machine machine({.monitor = monitor}, p.roms());
            machine.runUntil(200'000);
            for (unsigned plane = 0; plane < 3; ++plane) {
                expect(pixel(machine, plane, 0) == ((mask & (2u << plane)) ? 0x0000FF : 0xFF0000),
                       "Each unmasked plane contributes to 200-line monochrome");
                expect(machine.peek(static_cast<std::uint16_t>(0x9100 + plane)) ==
                           ((0x80 >> plane) | 0x10), "Display masks preserve the VRAM bits");
            }
            expect(pixel(machine, 3, 0) == (mask == 0x0E ? 0x0000FF : 0xFF0000) &&
                   pixel(machine, 4, 0) == 0x0000FF, "Overlapping planes combine with OR");
            const unsigned second = monitor == ace88::Monitor::kHz24 ? 2 : 1;
            expect(pixel(machine, 4, second) == ((mask & 2) ? 0x0000FF : 0xFF0000),
                   "The second graphics line is on raster one at 15 kHz and raster two at 24 kHz");
            if (second == 2) {
                expect(pixel(machine, 3, 1) == 0x0000FF && pixel(machine, 4, 3) == 0x0000FF,
                       "Unlit 200-line monochrome rasters retain the background color");
            }
        }
    }
}

void monochromeReverse()
{
    for (const auto control : {0x08u, 0x09u}) {
        Program p;
        p.out(0x31, static_cast<std::uint8_t>(control));
        p.out(0x52, 0x10);
        p.store(0xF000, 'A');
        p.store(0xF051, 0x48);
        p.store(0xF052, 1);
        p.store(0xF053, 0x04);
        p.store(0xF001, 'A');
        p.out(0x5C, 0);
        p.store(0xC000, 0xC0);
        p.store(0xC001, 0xC0);
        p.store(0xC050, 0xC0);
        p.store(0xC051, 0xC0);
        p.startTextDma();
        p.waitForVrtc();
        p.out(0x53, 1);
        p.bytes({0x76});
        auto images = p.roms();
        images.font.emplace()['A' * 8] = 0xA0;
        Machine machine({}, images);
        machine.runUntil(140'000);
        expect(pixel(machine, 0, 0) == 0xFF0000 && pixel(machine, 1, 0) == 0xFF0000 &&
               pixel(machine, 2, 0) == 0xFF0000 && pixel(machine, 3, 0) == 0x0000FF,
               "Normal monochrome mixes text and graphics");
        expect(pixel(machine, 8, 0) == 0 && pixel(machine, 9, 0) == 0x0000FF &&
               pixel(machine, 10, 0) == 0 && pixel(machine, 11, 0) == 0xFF0000,
               "Reverse affects each text and graphics on/off combination");
        expect(pixel(machine, 2, 1) == 0xFF0000 && pixel(machine, 8, 1) == 0 &&
               pixel(machine, 9, 1) == (control == 0x09 ? 0xFF0000 : 0x0000FF),
               "Text and mono reverse still apply on the alternate raster");
        machine.runUntil(290'000);
        expect(pixel(machine, 8, 0) == 0xFF0000 && pixel(machine, 11, 0) == 0x0000FF,
               "Hiding glyphs retains monochrome color and suppresses reverse");
    }
}

void rasterSwitch()
{
    for (const auto delay : {410u, 640u}) {
        Program p;
        for (unsigned plane = 0; plane < 2; ++plane) {
            p.out(static_cast<std::uint8_t>(0x5C + plane), 0);
            p.store(0xC000, static_cast<std::uint8_t>(0x80u >> plane));
            // Repeat the byte through the visible address range of this plane.
            p.bytes({0x21, 0x00, 0xC0, 0x11, 0x01, 0xC0, 0x01, 0x7F, 0x3E, 0xED, 0xB0});
        }
        const auto wait = [&](unsigned loops) {
            p.at(0x01, static_cast<std::uint16_t>(loops));
            p.bytes({0x0B, 0x78, 0xB1, 0x20, 0xFB}); // DEC BC; LD A,B; OR C; JR NZ
        };
        p.out(0x53, 1);
        p.out(0x31, 0x19);
        p.out(0x51, 0x20);
        p.waitForVrtc();
        p.waitForVrtc(false); // Start of the active part of the next frame.
        wait(delay);
        p.out(0x31, 0x08); // 200-line color to 400-line monochrome.
        wait(1436 - delay);
        p.out(0x31, 0x00); // Turn graphics off later in the same frame.
        p.waitForVrtc();
        p.store(0x9000, 1);
        p.waitForVrtc(false);
        p.waitForVrtc(); // No writes. GRAPH remains off in the next frame.
        p.store(0x9000, 2);
        p.waitForVrtc(false);
        wait(delay);
        p.out(0x31, 0x19); // Enable graphics again partway through the next frame.
        p.waitForVrtc();
        p.bytes({0x76});
        const auto images = p.roms();
        Machine machine({}, images);
        for (Machine::Tick tick = 1'300'000; tick < 2'000'000 && !machine.peek(0x9000); tick += 100) {
            machine.runUntil(tick);
        }
        expect(machine.peek(0x9000) == 1, "Guest reaches the VRTC after the mid-frame switches");
        const unsigned modeLine = delay == 410 ? 67 : 104;
        const unsigned lastColorRaster = (modeLine - 1) & ~1u;
        expect(pixel(machine, 0, 0) == 0x0000FF && pixel(machine, 1, 0) == 0xFF0000 &&
               pixel(machine, 0, lastColorRaster) == 0x0000FF &&
               pixel(machine, 0, modeLine - 1) == ((modeLine & 1) ? 0x0000FF : 0) &&
               pixel(machine, 0, modeLine) == 0xFFFFFF && pixel(machine, 1, modeLine) == 0,
               "Color and mono coexist in one frame, with the switch at the next raster");
        expect(pixel(machine, 0, 199) == 0xFFFFFF && pixel(machine, 1, 199) == 0 &&
               pixel(machine, 0, 200) == 0 && pixel(machine, 1, 200) == 0xFFFFFF &&
               pixel(machine, 1, 232) == 0xFFFFFF && pixel(machine, 1, 233) == 0,
               "400-line plane split and the later GRAPH-off boundary both apply");
        machine.runUntil(machine.now() + 145'000);
        expect(machine.peek(0x9000) == 2 && pixel(machine, 0, 0) == 0 && pixel(machine, 1, 215) == 0,
               "Final GRAPH setting carries to the whole following frame");
        machine.runUntil(machine.now() + 145'000);
        const unsigned firstColorRaster = (modeLine + 1) & ~1u;
        expect(machine.halted() && pixel(machine, 0, modeLine - 1) == 0 &&
               pixel(machine, 0, modeLine) == ((modeLine & 1) ? 0 : 0x0000FF) &&
               pixel(machine, 0, firstColorRaster) == 0x0000FF &&
               pixel(machine, 1, 398) == 0xFF0000 && pixel(machine, 1, 399) == 0,
               "GRAPH can turn on mid-frame, maintaining the 200-line raster phase");
        const auto skipped = std::make_unique<Machine>(ace88::MachineConfig{}, images);
        skipped->runUntil(machine.now());
        expect(skipped->halted() && skipped->cpuTStates() == machine.cpuTStates() &&
               skipped->peek(0x9000) == 2 && skipped->videoFrame().pixels == machine.videoFrame().pixels,
               "Requesting only the last frame preserves guest progress and the raster boundaries");
    }
}

void kanji()
{
    Program p;
    p.sample(0xE8, 0x9000);
    p.sample(0xE9, 0x9001);
    p.out(0xE9, 0x12);
    p.out(0xE8, 0x34);
    p.sample(0xEC, 0x9005);
    p.sample(0xED, 0x9006);
    p.out(0xEC, 0xFF);
    p.out(0xED, 0xFF);
    p.sample(0xEC, 0x9007);
    p.sample(0xED, 0x9008);
    p.sample(0xEC, 0x9009);
    p.out(0x5C, 0); // Blue GVRAM.
    p.sample(0xE8, 0xC000);
    p.sample(0xE9, 0xC050);
    p.sample(0xE8, 0x9002);
    p.out(0xE8, 0xFF);
    p.out(0xE9, 0xFF);
    p.sample(0xE9, 0x9003);
    p.sample(0xE8, 0x9004);
    p.out(0x31, 0x19); // 640x200 color with graphics enabled.
    p.out(0x51, 0x20); // Start the frame after enabling graphics.
    p.bytes({0x76});
    auto images = p.roms();
    auto rom = std::make_shared<RomImages::Kanji>();
    (*rom)[0] = 0x12;
    (*rom)[1] = 0x34;
    (*rom)[0x2468] = 0x5A;
    (*rom)[0x2469] = 0xA5;
    (*rom)[0x1FFFE] = 0x17;
    (*rom)[0x1FFFF] = 0x81;
    auto rom2 = std::make_shared<RomImages::Kanji>();
    (*rom2)[0] = 0x26;
    (*rom2)[1] = 0x43;
    (*rom2)[0x1FFFE] = 0x6D;
    (*rom2)[0x1FFFF] = 0xC1;

    for (auto present : {true, false}) {
        images.kanji1 = present ? rom : nullptr;
        images.kanji2 = present ? rom2 : nullptr;
        Machine machine({}, images);
        machine.runUntil(175'000);
        if (present) {
            expect(machine.peek(0x9000) == 0x34 && machine.peek(0x9001) == 0x12,
                   "Kanji ROM starts at word zero, with reversed byte lanes on E8h/E9h");
            expect(machine.peek(0xC000) == 0xA5 && machine.peek(0xC050) == 0x5A &&
                   machine.peek(0x9002) == 0xA5,
                   "A guest can draw Kanji ROM bytes into GVRAM; reads do not advance the latch");
            expect(machine.peek(0x9003) == 0x17 && machine.peek(0x9004) == 0x81,
                   "The last word keeps both byte lanes within the ROM");
            expect(machine.peek(0x9005) == 0x43 && machine.peek(0x9006) == 0x26 &&
                   machine.peek(0x9007) == 0xC1 && machine.peek(0x9008) == 0x6D &&
                   machine.peek(0x9009) == 0xC1,
                   "Level 2 has its own address latch and reads both ends without incrementing");
            for (unsigned x = 0; x < 8; ++x) {
                const auto mask = 0x80u >> x;
                expect(pixel(machine, x, 0) == ((0xA5 & mask) ? 0x0000FFu : 0) &&
                       pixel(machine, x, 2) == ((0x5A & mask) ? 0x0000FFu : 0),
                       "GVRAM shows the individual glyph dots");
            }
        } else {
            expect(machine.peek(0x9000) == 0xFF && machine.peek(0x9001) == 0xFF &&
                   machine.peek(0x9003) == 0xFF && machine.peek(0x9004) == 0xFF &&
                   machine.peek(0x9005) == 0xFF && machine.peek(0x9008) == 0xFF,
                   "Unpopulated Kanji ROM ports read FFh");
        }
    }
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string_view suite = argc > 1 ? argv[1] : "";
    if (suite == "alu") {
        alu();
    } else if (suite == "color") {
        color();
    } else if (suite == "mono") {
        monochromePlanes();
        monochromeReverse();
        mono();
    } else if (suite == "raster") {
        rasterSwitch();
    } else if (suite == "kanji") {
        kanji();
    } else {
        return 2;
    }
}

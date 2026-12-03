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
using ace88::FloppyController;
using ace88::Machine;
using ace88::RomImages;

void expect(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
        std::exit(1);
    }
}

constexpr std::uint16_t receiveByte = 0x0600;
constexpr std::uint16_t sendByte = 0x0620;
constexpr std::uint16_t readFdcByte = 0x0650;
constexpr std::uint16_t writeFdcByte = 0x0670;
constexpr std::uint16_t unitAddress = 0x4001;

struct Program {
    std::vector<std::uint8_t> code;

    void bytes(std::initializer_list<std::uint8_t> values)
    {
        code.insert(code.end(), values);
    }

    void at(std::uint8_t opcode, std::uint16_t address)
    {
        bytes({opcode, static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(address >> 8)});
    }

    void out(std::uint8_t port, std::uint8_t data) { bytes({0x3E, data, 0xD3, port}); }
    void call(std::uint16_t address) { at(0xCD, address); }

    void store(std::uint16_t address, std::uint8_t data)
    {
        bytes({0x3E, data});
        at(0x32, address);
    }

    void waitPort(std::uint8_t port, std::uint8_t mask, std::uint8_t value)
    {
        bytes({0xDB, port, 0xE6, mask, 0xFE, value, 0x20, 0xF8});
    }

    void loop(std::size_t start)
    {
        const auto distance = code.size() + 2 - start;
        expect(distance <= 128, "DJNZ test loop must fit in one byte");
        bytes({0x10, static_cast<std::uint8_t>(0 - distance)});
    }

    void copyTo(std::span<std::uint8_t> rom, std::uint16_t address = 0) const
    {
        expect(address + code.size() <= rom.size(), "Synthetic program fits in its ROM");
        std::ranges::copy(code, rom.begin() + address);
    }

    void fdc(std::initializer_list<std::uint8_t> command, bool selectUnit = false)
    {
        unsigned index = 0;
        for (const auto value : command) {
            if (selectUnit && index == 1) {
                at(0x3A, unitAddress);
                bytes({0xF6, value}); // OR head-select or other flags into the unit byte.
            } else {
                bytes({0x3E, value});
            }
            call(writeFdcByte);
            ++index;
        }
    }

    void collect(unsigned count)
    {
        bytes({0x06, static_cast<std::uint8_t>(count)}); // LD B,count
        const auto start = code.size();
        call(readFdcByte);
        bytes({0x77, 0x23}); // LD (HL),A; INC HL
        loop(start);
    }
};

void mainRequest(RomImages& roms, std::uint8_t request, std::uint8_t length)
{
    Program p;
    p.at(0x31, 0xBFFF); // LD SP
    p.out(0xFF, 0x91);
    p.out(0xFD, request);
    p.out(0xFF, 0x0F); // BSR sets ATN.
    p.waitPort(0xFE, 2, 2); // RFD
    p.out(0xFF, 0x09); // BSR sets DAV.
    p.waitPort(0xFE, 4, 4); // DAC
    p.out(0xFE, 0x20); // Clear ATN and DAV, assert RFD for the response.
    p.at(0x21, 0x9000); // LD HL
    p.bytes({0x06, length});
    const auto start = p.code.size();
    p.call(receiveByte);
    p.bytes({0x77, 0x23});
    p.loop(start);
    p.bytes({0x76});
    auto& main = roms.n88.emplace();
    p.copyTo(main);

    Program receive;
    receive.waitPort(0xFE, 1, 1);
    receive.bytes({0xDB, 0xFC, 0x57}); // IN A,(FC); LD D,A
    receive.out(0xFE, 0x60);
    receive.waitPort(0xFE, 1, 0);
    receive.out(0xFE, 0x20);
    receive.bytes({0x7A, 0xC9});
    receive.copyTo(main, receiveByte);
}

void subReceive(Program& p)
{
    p.bytes({0xF3}); // DI
    p.at(0x31, 0x7FF0);
    p.out(0xFF, 0x91);
    p.waitPort(0xFE, 8, 8);
    p.out(0xFE, 0x20);
    p.waitPort(0xFE, 1, 1);
    p.bytes({0xDB, 0xFC});
    p.at(0x32, unitAddress);
    p.out(0xFE, 0x40);
    p.waitPort(0xFE, 1, 0);
    p.out(0xFE, 0);
}

void subReply(Program& p, std::uint16_t origin, std::uint8_t length)
{
    p.at(0x21, origin);
    p.bytes({0x06, length});
    const auto start = p.code.size();
    p.bytes({0x7E, 0x23}); // LD A,(HL); INC HL
    p.call(sendByte);
    p.loop(start);
    p.bytes({0x76});
}

void installSubRoutines(std::span<std::uint8_t> rom)
{
    Program send;
    send.bytes({0x57});
    send.waitPort(0xFE, 2, 2);
    send.bytes({0x7A, 0xD3, 0xFD});
    send.out(0xFF, 0x09); // Set DAV.
    send.waitPort(0xFE, 4, 4);
    send.out(0xFF, 0x08); // Clear DAV.
    send.waitPort(0xFE, 4, 0);
    send.bytes({0xC9});
    expect(sendByte + send.code.size() <= readFdcByte, "Synthetic send routine fits its slot");
    send.copyTo(rom, sendByte);

    Program read;
    read.waitPort(0xFA, 0xC0, 0xC0);
    read.bytes({0xDB, 0xFB, 0xC9});
    expect(readFdcByte + read.code.size() <= writeFdcByte, "Synthetic FDC read routine fits its slot");
    read.copyTo(rom, readFdcByte);

    Program write;
    write.bytes({0x57});
    write.waitPort(0xFA, 0xC0, 0x80);
    write.bytes({0x7A, 0xD3, 0xFB, 0xC9});
    write.copyTo(rom, writeFdcByte);
}

void pio()
{
    constexpr std::array<std::uint8_t, 8> expected{0xA6, 0xF3, 0x55, 0x77, 0xFF, 0xFF, 0xFF, 0xFF};
    RomImages roms;
    mainRequest(roms, expected[0], static_cast<std::uint8_t>(expected.size()));
    Program p;
    subReceive(p);
    p.store(0, 0x00);
    p.store(0x4000, 0x55);
    p.store(0x7FFF, 0x77);
    p.store(0xFFFF, 0x11); // Must neither write nor mirror RAM.
    p.at(0x21, 0x4100);
    for (const std::uint16_t address : {0x4001, 0, 0x4000, 0x7FFF, 0x0800, 0x8000, 0xFFFF}) {
        p.at(0x3A, address);
        p.bytes({0x77, 0x23});
    }
    p.bytes({0xDB, 0xFF, 0x77});
    subReply(p, 0x4100, static_cast<std::uint8_t>(expected.size()));
    auto& sub = std::get<ace88::DiskSubsystem::FaRom>(roms.disk.emplace());
    p.copyTo(sub);
    installSubRoutines(sub);

    for (const auto clock : {CpuClock::MHz4, CpuClock::MHz8}) {
        Machine machine({clock}, roms);
        Machine split({clock}, roms);
        machine.runUntil(40'000);
        for (Machine::Tick tick = 1000; tick <= 40'000; tick += 1000) {
            split.runUntil(tick);
        }
        expect(machine.halted() && split.halted(), "Both CPUs complete the PIO handshake");
        for (unsigned index = 0; index < expected.size(); ++index) {
            const auto address = static_cast<std::uint16_t>(0x9000 + index);
            expect(machine.peek(address) == expected[index] && split.peek(address) == expected[index],
                   "PIO reply preserves data and the sub CPU memory map");
        }
    }

    auto& overdump = roms.disk->emplace<ace88::DiskSubsystem::MaRom>();
    p.copyTo(overdump);
    installSubRoutines(overdump);
    overdump[0x0800] = 0xA5;
    for (const auto model : {ace88::MachineModel::Fa, ace88::MachineModel::Ma}) {
        Machine machine({.model = model}, roms);
        machine.runUntil(40'000);
        expect(machine.halted() && machine.peek(0x9004) == (model == ace88::MachineModel::Fa ? 0xFF : 0xA5),
               "The selected model controls the sub CPU ROM window for the same 8 KiB dump");
    }
}

void littleEndian(std::vector<std::uint8_t>& data, unsigned at, std::uint32_t value, unsigned width)
{
    for (unsigned byte = 0; byte < width; ++byte) {
        data.at(at + byte) = static_cast<std::uint8_t>(value >> (8 * byte));
    }
}

constexpr unsigned diskHeader = 0x2B0;
constexpr unsigned sectorSize = 256;
constexpr unsigned sectorRecord = sectorSize + 16;
constexpr unsigned sectorOneData = diskHeader + sectorRecord + 16;
constexpr unsigned sideOneData = diskHeader + 2 * sectorRecord + 16;

std::vector<std::uint8_t> image(std::uint8_t fill, bool protect = false,
                                unsigned header = diskHeader, std::uint8_t cylinder = 1)
{
    std::vector<std::uint8_t> bytes(header + 3 * sectorRecord);
    bytes[0x1A] = protect ? 0x10 : 0;
    littleEndian(bytes, 0x1C, static_cast<std::uint32_t>(bytes.size()), 4);
    const unsigned track = 0x20 + 8u * cylinder;
    littleEndian(bytes, track, header, 4);
    littleEndian(bytes, track + 4, header + 2 * sectorRecord, 4);
    for (unsigned index = 0; index < 3; ++index) {
        const auto start = header + index * sectorRecord;
        const bool otherSide = index == 2;
        bytes[start] = cylinder; // C
        bytes[start + 1] = otherSide ? 1 : 0; // H
        bytes[start + 2] = otherSide || index == 1 ? 1 : 2; // R (out of order on side 0)
        bytes[start + 3] = 1; // N
        littleEndian(bytes, start + 4, otherSide ? 1 : 2, 2);
        littleEndian(bytes, start + 14, sectorSize, 2);
        std::fill_n(bytes.begin() + start + 16, sectorSize,
                    otherSide ? 0xB3 : index == 0 ? static_cast<std::uint8_t>(fill ^ 0xFF) : fill);
    }
    return bytes;
}

void d88()
{
    Machine machine;
    const auto valid = image(0x23);
    expect(machine.mountD88(0, valid) && std::ranges::equal(machine.diskImage(0), valid),
           "Mount and export a standard little-endian 2D D88");
    expect(!machine.mountD88(2, valid) && machine.diskImage(2).empty(),
           "The internal controller has exactly two drives");
    auto bad = valid;
    bad.pop_back();
    expect(!machine.mountD88(0, bad), "Reject declared length past end of D88");
    littleEndian(bad, 0x1C, static_cast<std::uint32_t>(bad.size()), 4);
    expect(!machine.mountD88(0, bad), "Reject sector payload past end of track");
    bad = valid;
    littleEndian(bad, 0x2C, diskHeader, 4);
    expect(!machine.mountD88(0, bad), "Reject overlapping physical track offsets");
    bad = valid;
    littleEndian(bad, 0x28, 0xFFFFFFF0, 4);
    expect(!machine.mountD88(0, bad), "Reject out-of-range track offset");
    bad = valid;
    bad[diskHeader + sectorRecord + 4] = 3;
    expect(!machine.mountD88(0, bad), "Reject inconsistent track sector count");
    bad = valid;
    bad[0x1B] = 0x20;
    expect(!machine.mountD88(0, bad), "Reject a 2HD media type");
    expect(std::ranges::equal(machine.diskImage(0), valid), "Invalid mount preserves current media");
    const auto legacy = image(0x72, true, 0x2A0, 41);
    expect(machine.mountD88(1, legacy) && std::ranges::equal(machine.diskImage(1), legacy),
           "Mount and preserve a 42-cylinder image with a legacy header");
    expect(machine.mountD88(1, image(0x72, false, diskHeader, 41)),
           "The standard header also supports 42 cylinders");
    expect(!machine.mountD88(1, image(0x72, false, diskHeader, 42)),
           "Reject recorded tracks past cylinder 41");

    auto highDensity = image(0x89, true, diskHeader, 79);
    highDensity[0x1B] = 0x20;
    auto mixed = valid;
    mixed.insert(mixed.end(), highDensity.begin(), highDensity.end());
    const auto parsed = ace88::D88Image::parse(mixed, 2);
    expect(parsed && parsed->writeProtected() && parsed->track(79, 1).size() == 1 &&
           parsed->track(79, 1).front().id.cylinder == 79 &&
           std::ranges::equal(parsed->bytes(), highDensity),
           "A 2HD member can retain track 79 and write protection");
    highDensity = image(0x89, false, diskHeader, 80);
    highDensity[0x1B] = 0x20;
    expect(!ace88::D88Image::parse(highDensity, 1), "Reject 2HD tracks past cylinder 79");

    auto legacyWithTail = image(0x47, false, 0x2A0);
    const auto legacyLength = static_cast<std::uint32_t>(legacyWithTail.size());
    littleEndian(legacyWithTail, 0x30, legacyLength, 4);
    littleEndian(legacyWithTail, 0x34, legacyLength + sectorRecord, 4);
    littleEndian(legacyWithTail, 0x29C, legacyLength + 2 * sectorRecord, 4);
    auto legacyContainer = legacyWithTail;
    legacyContainer.insert(legacyContainer.end(), valid.begin(), valid.end());
    expect(machine.mountD88(0, legacyContainer) &&
           std::ranges::equal(machine.diskImage(0), legacyWithTail) &&
           machine.mountD88(1, legacyContainer, 2) &&
           std::ranges::equal(machine.diskImage(1), valid),
           "Ignore legacy unused track offsets at and beyond the selected image end");
    bad = legacyWithTail;
    littleEndian(bad, 0x24, legacyLength, 4);
    expect(!machine.mountD88(0, bad), "Reject a legacy end offset before a recorded track");
    bad = valid;
    littleEndian(bad, 0x30, static_cast<std::uint32_t>(bad.size()), 4);
    expect(!machine.mountD88(0, bad), "Reject a standard track offset at the image end");

    auto concatenated = valid;
    concatenated.insert(concatenated.end(), legacy.begin(), legacy.end());
    expect(machine.mountD88(0, concatenated) && machine.mountD88(1, concatenated, 2) &&
           std::ranges::equal(machine.diskImage(0), valid) && std::ranges::equal(machine.diskImage(1), legacy),
           "Select the first image by default and the second by number, using per-image track offsets");
    expect(!machine.mountD88(1, concatenated, 0) && !machine.mountD88(1, concatenated, 3),
           "Reject image numbers outside the container");
    bad = concatenated;
    littleEndian(bad, static_cast<unsigned>(valid.size()) + 0x1C, 0, 4);
    expect(!machine.mountD88(1, bad), "Reject an invalid member length even after the selected image");
    bad = concatenated;
    bad.pop_back();
    expect(!machine.mountD88(1, bad, 2), "Reject a truncated final member");
    bad = concatenated;
    bad.push_back(0);
    expect(!machine.mountD88(1, bad), "Reject a truncated header after valid members");
    expect(std::ranges::equal(machine.diskImage(1), legacy), "Failed selection preserves the mounted image");
}

void disk()
{
    constexpr std::uint16_t reply = 0x4100;
    constexpr std::uint8_t replySize = 51;
    for (std::uint8_t unit : {0, 1}) {
        const std::uint8_t cylinder = unit ? 41 : 1;
        const auto readOne = {std::uint8_t{0x46}, std::uint8_t{0}, cylinder, std::uint8_t{0},
            std::uint8_t{1}, std::uint8_t{1}, std::uint8_t{1}, std::uint8_t{0x1B}, std::uint8_t{0xFF}};
        RomImages roms;
        mainRequest(roms, unit, replySize);
        auto& sub = std::get<ace88::DiskSubsystem::FaRom>(roms.disk.emplace());
        Program start;
        start.at(0xC3, 0x0100); // Leave the IM 1 vector free.
        start.copyTo(sub);
        Program irq;
        irq.at(0x21, 0x4002);
        irq.bytes({0x34, 0xED, 0x4D}); // INC (HL); RETI
        irq.copyTo(sub, 0x0038);

        Program p;
        subReceive(p);
        p.bytes({0xED, 0x56}); // IM 1
        p.at(0x21, reply);
        p.out(0xF8, 3);
        p.out(0xFB, 0x03); // Specify, poll the parameter phase.
        p.bytes({0xDB, 0xFA, 0x77, 0x23});
        p.fdc({0xF0, 0x01}); // Fastest seek, non-DMA.
        p.fdc({0x0F, 0, cylinder}, true);
        p.bytes({0xDB, 0xFA, 0x77, 0x23});
        p.bytes({0xE5, 0xFB, 0x76, 0xE1}); // Save HL, EI; HALT until FDC seek IRQ; restore HL.
        p.fdc({0x08});
        p.collect(2);
        p.fdc({0x08});
        p.collect(1);
        p.fdc({0x04, 0}, true);
        p.collect(1);
        p.fdc({0x4A, 0}, true);
        p.collect(7);

        p.fdc(readOne, true);
        p.waitPort(0xFA, 0xC0, 0xC0);
        p.bytes({0xDB, 0xFA, 0x77, 0x23}); // EXM is set while sending bytes.
        p.bytes({0xDB, 0xFB, 0x77, 0x23}); // Consume the ready byte without polling again.
        p.bytes({0x06, 0xFF});
        auto loop = p.code.size();
        p.call(readFdcByte);
        p.loop(loop);
        p.bytes({0xDB, 0xF8, 0x77, 0x23}); // IN F8 triggers TC.
        p.collect(7);

        p.fdc({0x45, 0, cylinder, 0, 1, 1, 1, 0x1B, 0xFF}, true);
        const auto waitWrite = static_cast<std::uint16_t>(0x0100 + p.code.size());
        p.bytes({0xDB, 0xFA, 0xB7}); // IN A,(FAh); OR A preserves the ready status.
        p.at(0xF2, waitWrite); // JP P while RQM is clear.
        p.bytes({0x77, 0x23, 0xE6, 0x40, 0x20, 0}); // DIO=1 skips data on WP.
        const auto afterBranch = p.code.size();
        p.out(0xFB, 0xA5); // Transfer the first byte within its existing RQM window.
        p.bytes({0x06, 0xFF});
        loop = p.code.size();
        p.bytes({0x78, 0xEE, 0xA5}); // A = B XOR A5h, known differing bytes.
        p.call(writeFdcByte);
        p.loop(loop);
        p.bytes({0xDB, 0xF8});
        // The guest branches around the write loop when FDC has already entered result phase.
        p.code.at(afterBranch - 1) = static_cast<std::uint8_t>(p.code.size() - afterBranch);
        p.collect(7);

        p.fdc(readOne, true);
        p.collect(1);
        p.bytes({0x06, 0xFF});
        loop = p.code.size();
        p.call(readFdcByte);
        p.loop(loop);
        p.bytes({0x77, 0x23}); // Last data byte. Let the command reach EOT without TC.
        p.collect(7);
        p.fdc({0x46, 0, cylinder, 0, 3, 1, 3, 0x1B, 0xFF}, true);
        p.collect(7);
        p.fdc({0x07, 0}, true);
        p.bytes({0xE5, 0xFB, 0x76, 0xE1});
        p.fdc({0x08});
        p.collect(2);
        p.at(0x3A, 0x4002);
        p.bytes({0x77, 0x23});
        p.out(0xF8, 0);
        p.fdc({0x04, 0}, true);
        p.collect(1);
        subReply(p, reply, replySize);
        p.copyTo(sub, 0x0100);
        installSubRoutines(sub);

        Machine machine({}, roms);
        const auto writable = image(0x31);
        const auto protectedDisk = image(0x72, true, 0x2A0, 41);
        auto container = writable;
        container.insert(container.end(), protectedDisk.begin(), protectedDisk.end());
        expect(machine.mountD88(0, container) && machine.mountD88(1, container, 2),
               "Mount distinct writable and protected disks");
        machine.runUntil(2'000'000);
        expect(machine.halted(), "Main CPU completes FDC round trip via PIO");
        const auto byte = [&](unsigned offset) {
            return machine.peek(static_cast<std::uint16_t>(0x9000 + offset));
        };
        expect(byte(0) == 0x90 && byte(1) == (0x80 | (1u << unit)) &&
               byte(2) == (0x20 | unit) && byte(3) == cylinder && byte(4) == 0x80,
               "FDC command phase, seek busy bit, IM 1 interrupt and Sense Interrupt Status");
        expect(byte(5) == (0x28 | unit | (unit ? 0x40 : 0)) &&
               byte(6) == unit && byte(9) == cylinder && byte(11) == 2 && byte(12) == 1,
               "Sense Drive Status and the first recorded Read ID");
        expect(byte(13) == 0xF0 && byte(14) == (unit ? 0x72 : 0x31) && byte(15) == 0xFF &&
               byte(16) == unit && byte(17) == 0 && byte(19) == cylinder + 1 && byte(21) == 1,
               "Read by sector ID and terminate normally through F8h TC");
        expect(byte(23) == (unit ? 0xD0 : 0xB0) &&
               byte(24) == (unit ? 0x41 : 0x00) && byte(25) == (unit ? 2 : 0),
               "Write enters execution for writable media and returns NW for protected media");
        expect(byte(31) == (unit ? 0x72 : 0xA5) && byte(32) == (unit ? 0x72 : 0xA4) &&
               byte(33) == (0x40 | unit) && byte(34) == 0x80 && byte(38) == 1,
               "Reread reflects writes and reports EOT without TC");
        expect(byte(40) == (0x40 | unit) && byte(41) == 4 && byte(47) == (0x20 | unit) &&
               byte(48) == 0 && byte(49) == 2,
               "Missing ID and Recalibrate interrupt");
        expect(byte(50) == (0x18 | unit | (unit ? 0x40 : 0)), "Motor off clears drive Ready");
        expect(std::ranges::equal(machine.diskImage(1), protectedDisk),
               "Write-protected D88 remains byte-for-byte unchanged");
        auto updated = writable;
        if (unit == 0) {
            for (unsigned index = 0; index < sectorSize; ++index) {
                updated[sectorOneData + index] = static_cast<std::uint8_t>((0 - index) ^ 0xA5);
            }
        }
        expect(std::ranges::equal(machine.diskImage(0), updated),
               "Only the selected writable sector changes in the exported image");
    }
}

void fdc()
{
    {
        FloppyController concurrent;
        const auto send = [&](std::initializer_list<std::uint8_t> bytes) {
            for (auto byte : bytes) concurrent.writeData(byte);
        };
        const auto advance = [&](unsigned cycles) {
            for (unsigned i = 0; i < cycles; ++i) concurrent.tick();
        };
        send({0x03, 0xF0, 1});
        send({0x0F, 0, 1}); // Earliest deadline is replaced before completion.
        send({0x0F, 1, 2});
        send({0x0F, 0, 3});
        advance(8000);
        expect(concurrent.status() == 0x83 && !concurrent.irq(), "Replaced seek must not complete at the old deadline");
        advance(7999);
        expect(!concurrent.irq(), "Concurrent seek IRQ is not early");
        advance(1);
        expect(concurrent.status() == 0x81 && concurrent.irq(), "The other seek completes on time");
        advance(8000);
        send({0x08});
        expect(concurrent.readData() == 0x20 && concurrent.readData() == 3 && concurrent.irq(),
               "Sense Interrupt selects unit 0 first and preserves the pending unit 1 IRQ");
        send({0x08});
        expect(concurrent.readData() == 0x21 && concurrent.readData() == 2 && !concurrent.irq(),
               "Sense Interrupt returns the second position and clears the final seek IRQ");
        send({0x0F, 0, 4});
        send({0x0F, 1, 3});
        advance(8000);
        expect(concurrent.irq() && concurrent.status() == 0x80, "Both seeks complete in the same T-state");
        send({0x0F, 0, 5});
        send({0x08});
        expect(concurrent.readData() == 0x21 && concurrent.readData() == 3 && !concurrent.irq(),
               "A new seek clears only the previous completion for that unit");
        advance(8000);
        expect(concurrent.irq(), "A new seek still wakes at the expected time");
        send({0x08});
        expect(concurrent.readData() == 0x20 && concurrent.readData() == 5 && !concurrent.irq(),
               "The last completion clears after Sense Interrupt");
    }
    FloppyController controller;
    const auto media = image(0x27);
    expect(controller.mount(0, media, 1), "Mount a two-sided 2D image");
    controller.setMotors(3);
    const auto clocks = [&](unsigned cycles) {
        for (unsigned i = 0; i < cycles; ++i) {
            controller.tick();
        }
    };
    const auto command = [&](std::initializer_list<std::uint8_t> bytes) {
        for (const auto byte : bytes) {
            expect((controller.status() & 0xC0) == 0x80, "FDC is ready for a command byte");
            controller.writeData(byte);
        }
        if (controller.status() & 0x20) {
            expect((controller.status() & 0x80) == 0 && !controller.irq(),
                   "The command enters execution before it requests the first data byte");
            clocks(127);
            expect((controller.status() & 0x80) == 0 && !controller.irq(),
                   "The first request is still one T-state away");
            clocks(1);
            expect((controller.status() & 0x80) != 0 && controller.irq(),
                   "The first data request opens after one 128 T-state slot");
        }
    };
    const auto result = [&](std::initializer_list<std::uint8_t> bytes) {
        for (const auto byte : bytes) {
            expect(controller.status() == 0xD0 && controller.readData() == byte,
                   "FDC result bytes and direction");
        }
        expect(controller.status() == 0x80 && !controller.irq(),
               "Reading all result bytes returns the FDC to idle");
    };

    command({0x03, 0xF0, 1});
    command({0x0F, 0, 1});
    clocks(7999);
    expect(controller.status() == 0x81 && !controller.irq(), "Seek IRQ is not early");
    clocks(1);
    expect(controller.irq(), "Seek completion raises IRQ at its deadline");
    command({0x08});
    result({0x20, 1});

    command({0x46, 0, 1, 0, 1, 1, 2, 0x1B, 0xFF});
    clocks(103);
    expect(controller.status() == 0xF0 && controller.irq() && controller.readData() == 0x27,
           "The final T-state before the RQM deadline still accepts the byte");
    clocks(24);
    expect(controller.status() == 0x70 && !controller.irq(), "The next slot is still one T-state away");
    clocks(1);
    expect(controller.status() == 0xF0 && controller.irq(),
           "A late response does not delay the next 128 T-state byte slot");
    clocks(103);
    controller.terminalCount();
    result({0, 0, 0, 1, 0, 2, 1});

    command({0x46, 0, 1, 0, 1, 1, 2, 0x1B, 0xFF});
    clocks(103);
    expect(controller.status() == 0xF0 && controller.irq(), "RQM remains set until its deadline");
    controller.writeData(0xFF); // Wrong direction does not service the byte.
    clocks(1);
    expect(controller.status() == 0xD0 && controller.irq(), "A missed data byte raises the result IRQ");
    controller.terminalCount(); // The bus delivers TC after the FDC has processed the deadline.
    result({0x40, 0x10, 0, 1, 0, 1, 1});

    for (const std::uint8_t opcode : {0x46, 0x45, 0x51}) {
        command({opcode, 0, 1, 0, 1, 1, 2, 0x1B, opcode == 0x51 ? std::uint8_t{1} : std::uint8_t{0xFF}});
        for (unsigned byte = 0; byte < sectorSize - 1; ++byte) {
            if (opcode == 0x46) {
                expect(controller.status() == 0xF0 && controller.readData() == 0x27,
                       "Read services each byte before the last one");
            } else {
                expect(controller.status() == 0xB0, "Write and Scan request each byte before the last one");
                controller.writeData(0x27);
            }
            clocks(128);
        }
        clocks(104);
        controller.terminalCount();
        result({0x40, opcode == 0x51 ? std::uint8_t{0x10} : std::uint8_t{0}, 0, 1, 0, 1, 1});
    }

    command({0x45, 0, 1, 0, 1, 1, 2, 0x1B, 0xFF});
    controller.writeData(0xEA);
    clocks(128 + 104);
    controller.terminalCount();
    result({0x40, 0x10, 0, 1, 0, 1, 1});
    expect(std::ranges::equal(controller.image(0), media), "A timed-out write leaves the incomplete sector intact");

    command({0x4D, 0, 1, 2, 0x20, 0xE5});
    clocks(104);
    result({0x40, 0x10, 0, 1, 0, 0, 1});
    expect(std::ranges::equal(controller.image(0), media), "A timed-out format leaves the track intact");

    command({0x42, 0, 1, 0, 1, 1, 2, 0x0E, 0xFF});
    expect(!controller.eject(0), "Read Diagnostic prevents removal during its data phase");
    for (const auto fill : {0xD8, 0x27}) {
        for (unsigned byte = 0; byte < sectorSize; ++byte) {
            expect(controller.status() == 0xF0 && controller.irq() && controller.readData() == fill,
                   "Read Diagnostic sends physical track order even when the IDs do not match");
            expect(controller.status() == 0x70 && controller.readData() == 0xFF,
                   "Read Diagnostic uses non-DMA byte pacing");
            if (fill != 0x27 || byte + 1 != sectorSize) {
                clocks(128);
            }
        }
    }
    controller.terminalCount();
    result({0, 4, 0, 2, 0, 1, 1});

    command({0x42, 0, 1, 0, 2, 2, 2, 0x0E, 0xFF});
    const auto diagnosticByte = [&] {
        expect(controller.status() == 0xF0, "Oversized Read Diagnostic still asserts RQM");
        const auto byte = controller.readData();
        clocks(128);
        return byte;
    };
    for (unsigned i = 0; i < sectorSize; ++i) {
        expect(diagnosticByte() == 0xD8, "Oversized Read Diagnostic begins with the first payload");
    }
    expect(diagnosticByte() == 0x5E && diagnosticByte() == 0xD0,
           "Read Diagnostic exposes the MFM data CRC in disk byte order");
    for (unsigned i = 0; i < 54; ++i) {
        expect(diagnosticByte() == 0x4E, "The MFM sector gap follows the data CRC");
    }
    for (unsigned i = 0; i < 12; ++i) {
        expect(diagnosticByte() == 0, "The next ID field begins with MFM sync bytes");
    }
    for (const auto byte : {0xA1, 0xA1, 0xA1, 0xFE, 1, 0, 1, 1}) {
        expect(diagnosticByte() == byte, "Read Diagnostic exposes the next physical sector's ID");
    }
    controller.terminalCount();
    result({0, 0x24, 0x20, 2, 0, 1, 2});
    command({0x42, 0, 1, 0, 2, 1, 2, 0x0E, 0xFF});
    for (unsigned byte = 0; byte < sectorSize; ++byte) {
        expect(diagnosticByte() == 0xD8, "An EOT-limited diagnostic transfers exactly one field");
    }
    result({0x40, 0x80, 0, 1, 0, 2, 1});
    expect(std::ranges::equal(controller.image(0), media), "Read Diagnostic never modifies the medium");

    command({0xC6, 0, 1, 0, 1, 1, 2, 0x1B, 0xFF}); // MT read from side 0.
    expect(!controller.mount(0, media, 1), "Mounting cannot replace an in-flight sector");
    for (const auto fill : std::array{0x27, 0xD8, 0xB3}) {
        for (unsigned byte = 0; byte < sectorSize; ++byte) {
            expect(controller.irq() && controller.status() == 0xF0, "Non-DMA byte raises RQM and IRQ");
            controller.writeData(0xEE); // Wrong direction must not consume the pending byte.
            expect(controller.readData() == fill, "Read proceeds by ID and crosses to the other side");
            expect(!controller.irq() && controller.readData() == 0xFF,
                   "An access before the next RQM leaves the byte pending");
            if (fill != 0xB3 || byte + 1 != sectorSize) {
                clocks(128);
            }
        }
    }
    controller.terminalCount();
    expect(controller.irq() && controller.readData() == 0x04 && !controller.irq(),
           "The result IRQ clears when reading its first byte");
    result({0, 0, 1, 1, 2, 1});

    command({0x45, 4, 1, 1, 1, 1, 1, 0x1B, 0xFF});
    controller.writeData(0xEA);
    controller.terminalCount();
    result({0x04, 0, 0, 2, 1, 1, 1});
    expect(controller.image(0)[sideOneData] == 0xEA &&
           std::ranges::all_of(controller.image(0).subspan(sideOneData + 1, sectorSize - 1),
                               [](auto value) { return value == 0; }),
           "TC before the write deadline completes the data field with zeros");
    expect(controller.mount(0, media, 1), "Restore the two-sided test medium after the TC write");

    command({0x4A, 1});
    result({0x49, 0, 0, 0, 0, 0, 0});
    command({0xFF});
    result({0x80});

    const auto secondDisk = image(0x72, false, 0x2A0, 41);
    expect(controller.mount(1, secondDisk, 1), "Mount an independent legacy 2D image");
    command({0x0F, 1, 41});
    clocks(41 * 8000);
    command({0x08});
    result({0x21, 41});

    const auto readSector = [&](std::initializer_list<std::uint8_t> request, std::uint8_t fill) {
        command(request);
        for (unsigned byte = 0; byte < sectorSize; ++byte) {
            expect(controller.status() == 0xF0 && controller.readData() == fill,
                   "Consecutive Read Data commands use the selected unit and head");
            if (byte + 1 != sectorSize) {
                clocks(128);
            }
        }
        controller.terminalCount();
    };
    readSector({0x46, 1, 41, 0, 1, 1, 2, 0x1B, 0xFF}, 0x72);
    result({0x01, 0, 0, 41, 0, 2, 1});
    // Unit 0 still has its earlier seek position after a read from unit 1.
    readSector({0x46, 4, 1, 1, 1, 1, 1, 0x1B, 0xFF}, 0xB3);
    result({0x04, 0, 0, 2, 1, 1, 1});

    const auto blank = ace88::D88Image::blank();
    expect(controller.mount(0, blank, 1), "Mount an unformatted D88");
    command({0x4D, 0, 1, 2, 0x20, 0xE5});
    expect(controller.status() == 0xB0 && controller.irq(), "Format Track requests sector ID bytes");
    controller.writeData(1);
    controller.terminalCount();
    result({0x40, 0x10, 0, 1, 0, 0, 1});
    expect(std::ranges::equal(controller.image(0), blank), "Early TC leaves the blank track intact");
    command({0x4D, 0, 1, 2, 0x20, 0xE5});
    for (const std::uint8_t byte : {1, 0, 2, 1, 1, 0, 1, 1}) {
        expect(controller.status() == 0xB0, "Format Track receives each CHRN byte at RQM");
        controller.writeData(byte);
        clocks(128);
    }
    result({0, 0, 0, 1, 0, 2, 1});
    expect(controller.image(0).size() > blank.size(), "The formatted track grows the D88 member");
    command({0x4A, 0});
    result({0, 0, 0, 1, 0, 2, 1});
    readSector({0x46, 0, 1, 0, 1, 1, 2, 0x1B, 0xFF}, 0xE5);
    result({0, 0, 0, 1, 0, 2, 1});
    expect(controller.mount(1, image(0x72, true), 1), "Mount a protected image for format test");
    command({0x4D, 1, 1, 2, 0x20, 0xE5});
    result({0x41, 2, 0, 41, 0, 0, 1});

    auto marked = media;
    marked[sectorOneData - 9] = 0x10;
    expect(controller.mount(0, marked, 1), "Mount a deleted first sector");
    readSector({0x4C, 0, 1, 0, 1, 1, 2, 0x1B, 0xFF}, 0x27);
    result({0, 0, 0, 1, 0, 2, 1});
    readSector({0x46, 0, 1, 0, 1, 1, 2, 0x1B, 0xFF}, 0x27);
    result({0x40, 0, 0x40, 1, 0, 1, 1});
    command({0x6C, 0, 1, 0, 2, 1, 2, 0x1B, 0xFF});
    result({0x40, 0x80, 0, 1, 0, 2, 1});
    readSector({0x66, 0, 1, 0, 1, 1, 2, 0x1B, 0xFF}, 0xD8);
    result({0, 0, 0, 2, 0, 1, 1});
    readSector({0x4C, 0, 1, 0, 2, 1, 2, 0x1B, 0xFF}, 0xD8);
    result({0x40, 0, 0x40, 1, 0, 2, 1});

    const auto sendByte = [&](std::uint8_t value) {
        expect(controller.status() == 0xB0 && controller.irq() && controller.readData() == 0xFF,
               "Write and Scan request CPU-to-FDC bytes");
        controller.writeData(value);
        expect(controller.status() == 0x30 && !controller.irq(), "Byte pacing clears RQM and IRQ");
    };
    const auto sendSector = [&](std::uint8_t value) {
        for (unsigned byte = 0; byte < sectorSize; ++byte) {
            sendByte(value);
            if (byte + 1 != sectorSize) {
                clocks(128);
            }
        }
    };
    command({0x49, 0, 1, 0, 2, 1, 2, 0x1B, 0xFF});
    sendByte(0x93);
    controller.terminalCount();
    result({0, 0, 0, 2, 0, 1, 1});
    auto persisted = ace88::D88Image::parse(controller.image(0), 1);
    expect(persisted && persisted->track(1, 0)[0].deleted == 0x10 &&
           persisted->bytes()[diskHeader + 16] == 0x93 &&
           persisted->bytes()[diskHeader + 17] == 0,
           "Write Deleted Data persists DDAM and pads the rest of a short transfer with zeros");
    command({0x45, 0, 1, 0, 1, 1, 1, 0x1B, 0xFF});
    sendSector(0x27);
    controller.terminalCount();
    result({0, 0, 0, 2, 0, 1, 1});
    expect(!controller.image(0)[sectorOneData - 9], "Write Data restores the normal data mark");
    command({0x49, 0, 1, 0, 2, 1, 2, 0x1B, 0xFF});
    sendSector(0x93);
    controller.terminalCount();
    result({0, 0, 0, 2, 0, 1, 1});
    readSector({0x6C, 0, 1, 0, 1, 1, 2, 0x1B, 0xFF}, 0x93);
    result({0, 0, 0, 2, 0, 1, 1});
    command({0x49, 1, 41, 0, 1, 1, 1, 0x1B, 0xFF});
    result({0x41, 2, 0, 41, 0, 1, 1});

    auto scanMedia = media;
    scanMedia[sectorOneData] = 0xFF;
    expect(controller.mount(0, scanMedia, 1), "Mount Scan fixtures");
    const auto scan = [&](std::uint8_t opcode, std::uint8_t value, std::uint8_t expected) {
        command({opcode, 0, 1, 0, 1, 1, 1, 0x1B, 1});
        sendSector(value);
        clocks(128);
        result({0, 0, expected, 1, 0, 1, 1});
    };
    scan(0x51, 0x27, 0x08);
    scan(0x51, 0xFF, 0x08);
    scan(0x51, 0x28, 0x04);
    scan(0x59, 0x28, 0);
    scan(0x59, 0x26, 0x04);
    scan(0x5D, 0x26, 0);
    scan(0x5D, 0x28, 0x04);
    scan(0x5D, 0x27, 0x08);
    command({0x59, 0, 1, 0, 1, 1, 1, 0x1B, 1});
    for (unsigned byte = 0; byte < sectorSize; ++byte) {
        sendByte(byte == 2 ? 0x26 : 0x28);
        clocks(128);
    }
    result({0, 0, 0x04, 1, 0, 1, 1});
    command({0x51, 0, 1, 0, 1, 1, 2, 0x1B, 1});
    sendSector(0);
    clocks(128);
    sendSector(0xD8);
    clocks(128);
    result({0, 0, 0x08, 1, 0, 2, 1});
    command({0x51, 0, 1, 0, 1, 1, 2, 0x1B, 2});
    sendSector(0);
    clocks(128);
    result({0x40, 0x80, 0x04, 1, 0, 1, 1});
    command({0x51, 0, 1, 0, 1, 1, 2, 0x1B, 1});
    sendByte(0x27);
    controller.terminalCount();
    result({0, 0, 0x08, 1, 0, 1, 1});
    command({0xD1, 0, 1, 0, 2, 1, 2, 0x1B, 1});
    sendSector(0);
    clocks(128);
    sendSector(0xB3);
    clocks(128);
    result({4, 0, 0x08, 1, 1, 1, 1});
    expect(std::ranges::equal(controller.image(0), scanMedia), "Scan leaves the D88 byte-for-byte intact");
    auto stepTracks = *ace88::D88Image::parse(media, 1);
    const std::array stepIds{ace88::SectorId{1, 0, 1, 1}, ace88::SectorId{1, 0, 3, 1}};
    expect(stepTracks.formatTrack(1, 0, stepIds, 0xAA) && controller.mount(0, stepTracks.bytes(), 1),
           "Mount a track where STP=2 is required to reach EOT");
    command({0x51, 0, 1, 0, 1, 1, 3, 0x1B, 2});
    sendSector(0x77);
    clocks(128);
    sendSector(0xAA);
    clocks(128);
    result({0, 0, 0x08, 1, 0, 3, 1});
    expect(controller.mount(0, marked, 1), "Restore deleted sectors for Scan");
    command({0x51, 0, 1, 0, 1, 1, 2, 0x1B, 1});
    result({0x40, 0, 0x40, 1, 0, 1, 1});
    command({0x71, 0, 1, 0, 1, 1, 2, 0x1B, 1});
    sendSector(0xD8);
    clocks(128);
    result({0, 0, 0x48, 1, 0, 2, 1});
    marked[sectorOneData - 9] = 0;
    marked[sectorOneData - 8] = 0x10;
    expect(controller.mount(0, marked, 1), "Mount an image recording DDAM in the status byte");
    readSector({0x4C, 0, 1, 0, 1, 1, 2, 0x1B, 0xFF}, 0x27);
    result({0, 0, 0, 1, 0, 2, 1});
    expect(std::ranges::equal(controller.image(0), marked), "Reading preserves the original DDAM encoding");
}

void highDensity()
{
    FloppyController controller(true);
    auto fm = image(0x42, false, diskHeader, 0);
    fm.resize(diskHeader + 16 + 128);
    fm[0x1B] = 0x20;
    littleEndian(fm, 0x1C, static_cast<std::uint32_t>(fm.size()), 4);
    littleEndian(fm, 0x24, 0, 4);
    fm[diskHeader + 2] = 1;
    fm[diskHeader + 3] = 0;
    fm[diskHeader + 4] = 1;
    fm[diskHeader + 6] = 0x40;
    littleEndian(fm, diskHeader + 14, 128, 2);
    std::fill(fm.begin() + diskHeader + 16, fm.end(), 0x7D);
    auto mfm = image(0x36, false, diskHeader, 0);
    mfm[0x1B] = 0x20;
    expect(controller.mount(0, fm, 1) && controller.mount(1, mfm, 1),
           "Both MA drives accept 2HD media");
    controller.setMotors(3);
    const auto cmd = [&](std::initializer_list<std::uint8_t> bytes) {
        for (auto byte : bytes) {
            expect((controller.status() & 0xC0) == 0x80, "Accept command byte");
            controller.writeData(byte);
        }
    };
    const auto ticks = [&](unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            controller.tick();
        }
    };
    const auto result = [&] {
        std::array<std::uint8_t, 7> bytes;
        for (auto& byte : bytes) {
            expect(controller.status() == 0xD0, "Read command result");
            byte = controller.readData();
        }
        return bytes;
    };
    cmd({0x03, 0xDF, 0x01});
    controller.setDriveMode(0x21);
    cmd({0x06, 0, 0, 0, 1, 0, 1, 0x1B, 128});
    ticks(127);
    expect(controller.status() == 0x70 && !controller.irq(), "2HD FM waits 128 T-states per byte");
    for (unsigned i = 0; i < 128; ++i) {
        ticks(i == 0 ? 1 : 128);
        expect(controller.status() == 0xF0 && controller.irq() &&
               controller.readData() == 0x7D && !controller.irq(), "Read all 128 FM bytes with IRQ");
    }
    controller.terminalCount();
    expect(result()[1] == 0, "TC finishes FM data cleanly");
    cmd({0x46, 1, 0, 0, 1, 1, 1, 0x1B, 0xFF});
    expect((result()[1] & 4) != 0, "Drive 1 density setting does not select 2HD on drive 2");
    controller.setDriveMode(0x23);
    cmd({0x46, 1, 0, 0, 1, 1, 1, 0x1B, 0xFF});
    ticks(127);
    expect(controller.status() == 0x70 && !controller.irq(), "2HD MFM first request allows time to find the ID");
    ticks(1);
    expect(controller.status() == 0xF0 && controller.irq() &&
           controller.readData() == 0x36, "Read a 2HD MFM byte");
    ticks(64 + 52);
    controller.terminalCount();
    expect((result()[1] & 0x10) != 0, "2HD MFM overrun takes priority over TC at the deadline");

    cmd({0x46, 1, 0, 0, 1, 1, 1, 0x1B, 0xFF});
    ticks(128);
    for (unsigned i = 0; i < 256; ++i) {
        expect(controller.status() == 0xF0 && controller.readData() == 0x36, "Read the entire EOT data field");
        if (i != 255) {
            ticks(64);
        }
    }
    ticks(100);
    controller.terminalCount();
    expect(result()[1] == 0, "2HD TC arriving during the data field CRC completes cleanly");

    const auto format = [&](std::uint8_t code, std::uint8_t size, std::uint8_t length, unsigned interval) {
        cmd({code, length, size, 1, 0x20, 0xE5});
        ticks(128);
        for (const auto byte : std::array<std::uint8_t, 4>{0, std::uint8_t(length >> 2), 1, size}) {
            expect(controller.status() == 0xB0, "Format requests the next CHRN byte");
            controller.writeData(byte);
            ticks(interval);
        }
        expect(result()[1] == 0, "The completed Format Track commits the new 2HD track");
    };
    format(0x0D, 0, 0, 128);
    format(0x4D, 1, 4, 64);
    auto disk = ace88::D88Image::parse(controller.image(0), 1);
    expect(disk && disk->track(0, 0).front().density == 0x40 &&
           disk->track(0, 1).front().density == 0 &&
           disk->payload(disk->track(0, 0).front()).size() == 128 &&
           disk->payload(disk->track(0, 1).front()).size() == 256,
           "The 2HD D88 preserves FM and MFM on separate tracks");
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string_view suite = argc > 1 ? argv[1] : "";
    if (suite == "pio") {
        pio();
    } else if (suite == "d88") {
        d88();
    } else if (suite == "disk") {
        disk();
    } else if (suite == "fdc") {
        fdc();
    } else if (suite == "ma-fdc") {
        highDensity();
    } else {
        return 2;
    }
}

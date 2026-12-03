#include "machine.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <vector>

namespace {

using ace88::CpuClock;
using ace88::BasicMode;
using ace88::Machine;
using ace88::RomImages;

bool check(bool condition, std::string_view description)
{
    if (!condition) {
        std::cerr << description << '\n';
    }
    return condition;
}

struct Program {
    struct Observation {
        std::uint8_t value;
        std::string_view description;
    };
    static constexpr std::uint16_t results = 0xA000;

    std::vector<std::uint8_t> code;
    std::vector<Observation> expected;

    void write(std::uint16_t address, std::uint8_t value)
    {
        code.insert(code.end(), {0x3E, value}); // LD A,n
        withAddress(0x32, address); // LD (nn),A
    }

    void out(std::uint8_t port, std::uint8_t value)
    {
        code.insert(code.end(), {0x3E, value, 0xD3, port}); // LD A,n / OUT (n),A
    }

    void read(std::uint16_t address, std::uint8_t value, std::string_view description)
    {
        withAddress(0x3A, address); // LD A,(nn)
        save(value, description);
    }

    void in(std::uint8_t port, std::uint8_t value, std::string_view description)
    {
        code.insert(code.end(), {0xDB, port}); // IN A,(n), using A for the high address byte
        save(value, description);
    }

    bool verify(const Machine& machine) const
    {
        bool ok = true;
        for (std::size_t i = 0; i < expected.size(); ++i) {
            const auto actual = machine.peek(static_cast<std::uint16_t>(results + i));
            if (actual != expected[i].value) {
                std::cerr << expected[i].description << ": expected " << +expected[i].value
                          << ", got " << +actual << '\n';
                ok = false;
            }
        }
        return ok;
    }

    void install(RomImages::Basic& boot) const
    {
        const std::uint8_t loader[]{
            0x21, 0x00, 0x01, // LD HL,0100h
            0x11, 0x00, 0x84, // LD DE,8400h
            0x01, static_cast<std::uint8_t>(code.size()), static_cast<std::uint8_t>(code.size() >> 8),
            0xED, 0xB0,       // LDIR
            0xC3, 0x00, 0x84, // JP 8400h
        };
        std::ranges::copy(loader, boot.begin());
        std::ranges::copy(code, boot.begin() + 0x100);
    }

private:
    void withAddress(std::uint8_t opcode, std::uint16_t address)
    {
        code.insert(code.end(), {opcode, static_cast<std::uint8_t>(address),
                                static_cast<std::uint8_t>(address >> 8)});
    }

    void save(std::uint8_t expectedValue, std::string_view description)
    {
        withAddress(0x32, static_cast<std::uint16_t>(results + expected.size()));
        expected.push_back({expectedValue, description});
    }
};

bool banks()
{
    Program program;
    program.in(0x32, 0x80, "V2 virtual reset mode register");
    program.in(0x70, 0x80, "V2 virtual reset text window");
    program.in(0x71, 0xFF, "Expansion ROM disabled at reset");
    program.in(0x5C, 0xF8, "RAM side selected at reset");
    program.write(0x0000, 0x11);
    program.write(0x6000, 0x12);
    program.read(0x0000, 0x21, "ROM stays visible after write");
    program.read(0x6000, 0x60, "Main ROM visible at expansion boundary");
    program.out(0x31, 0x06);
    program.read(0x0000, 0x11, "MMODE takes priority and reveals RAM under ROM");
    program.read(0x6000, 0x12, "RAM write behind upper part of BASIC ROM");
    program.in(0x31, 0x79, "31h reads V2 settings, with nonzero I/O high byte");
    program.out(0x31, 0x04);
    program.read(0x0000, 0x82, "RMODE selects N-BASIC ROM");
    program.out(0x71, 0xFE);
    program.read(0x6000, 0x82, "Expansion selection does not affect N-BASIC");
    program.out(0x31, 0x00);
    for (std::uint8_t bank = 0; bank < 4; ++bank) {
        program.out(0x32, bank);
        program.in(0x32, bank, "Mode register readback");
        program.read(0x5FFF, 0x5F, "N88 ROM below expansion range");
        program.read(0x6000, static_cast<std::uint8_t>(0x30 + bank), "Expansion ROM start");
        program.read(0x7FFF, static_cast<std::uint8_t>(0x40 + bank), "Expansion ROM end");
    }
    program.in(0x71, 0xFE, "ROM select latch readback");
    program.write(0x7FFF, 0x56);
    program.out(0x31, 0x02);
    program.read(0x7FFF, 0x56, "Expansion overlay leaves backing RAM writable");
    program.out(0x71, 0xFF);
    program.out(0x31, 0x00);
    program.read(0x7FFF, 0x7F, "Disabled overlay restores upper BASIC ROM");

    program.out(0x70, 0x12);
    program.write(0x8000, 0xA0);
    program.write(0x83FF, 0xA1);
    program.read(0x8000, 0xA0, "Text window read uses backing RAM");
    program.out(0x78, 0x55);
    program.in(0x70, 0x13, "78h increments window exactly once");
    program.read(0x82FF, 0xA1, "Window overlaps previous 1 KiB view");
    program.out(0x70, 0xFF);
    program.write(0x83FF, 0xA2);
    program.out(0x78, 0x77);
    program.in(0x70, 0x00, "Eight-bit text window register wraps");
    program.out(0x31, 0x02);
    program.read(0x1200, 0xA0, "Window start maps to base page");
    program.read(0x15FF, 0xA1, "Window end maps to base plus 03FFh");
    program.read(0x02FF, 0xA2, "Window address wraps at FFFFh");
    program.read(0x8000, 0x00, "MMODE disables text window");
    program.out(0x31, 0x04);
    program.read(0x83FF, 0x00, "RMODE disables text window");
    program.out(0x31, 0x00);

    program.write(0xC000, 0x61);
    program.write(0xEFFF, 0x62);
    program.write(0xF000, 0x63);
    program.write(0xFFFF, 0x64);
    for (std::uint8_t plane = 0; plane < 3; ++plane) {
        program.out(static_cast<std::uint8_t>(0x5C + plane), 0x91);
        program.in(0x5C, static_cast<std::uint8_t>(0xF8 | (1 << plane)), "GVRAM status");
        program.write(0xC000, static_cast<std::uint8_t>(0x70 + plane));
        program.write(0xF000, static_cast<std::uint8_t>(0x80 + plane));
        program.write(0xFFFF, static_cast<std::uint8_t>(0x90 + plane));
    }
    for (std::uint8_t plane = 0; plane < 3; ++plane) {
        program.out(static_cast<std::uint8_t>(0x5C + plane), 0x00);
        program.read(0xC000, static_cast<std::uint8_t>(0x70 + plane), "Independent GVRAM planes");
        program.read(0xF000, static_cast<std::uint8_t>(0x80 + plane), "GVRAM hides fast TVRAM");
        program.read(0xFFFF, static_cast<std::uint8_t>(0x90 + plane), "Last byte of GVRAM");
    }
    program.out(0x5F, 0x9A);
    program.in(0x5C, 0xF8, "5Fh selects RAM side");
    program.read(0xC000, 0x61, "GVRAM writes leave main RAM unchanged");
    program.read(0xEFFF, 0x62, "Main RAM below fast TVRAM");
    program.read(0xF000, 0x63, "5Fh restores fast TVRAM");
    program.read(0xFFFF, 0x64, "Last byte of fast TVRAM");
    program.out(0x70, 0xF0);
    program.write(0x8000, 0x65);
    program.read(0xF000, 0x63, "Text window targets backing main RAM, not fast TVRAM");
    program.out(0x32, 0x10);
    program.read(0xF000, 0x65, "TMODE selects main RAM");
    program.out(0x5C, 0x00);
    program.out(0x32, 0x50);
    program.out(0x5D, 0x00);
    program.in(0x5C, 0xF8, "Extended access releases and bypasses independent bank");
    program.read(0xC000, 0x61, "Extended access fallback connects main RAM");
    // FEh now addresses the disk subsystem's 8255 port C.
    program.in(0x72, 0xFF, "Unimplemented port");
    program.code.push_back(0x76); // HALT

    RomImages roms;
    auto& boot = roms.n88.emplace();
    program.install(boot);
    boot[0x5FFF] = 0x5F;
    boot[0x6000] = 0x60;
    boot[0x7FFF] = 0x7F;
    roms.n.emplace().fill(0x82);
    for (std::uint8_t bank = 0; bank < 4; ++bank) {
        auto& expansion = roms.expansion[bank].emplace();
        expansion.front() = static_cast<std::uint8_t>(0x30 + bank);
        expansion.back() = static_cast<std::uint8_t>(0x40 + bank);
    }

    Machine machine({}, roms);
    machine.runUntil(40'000);
    return check(machine.halted(), "Bank test did not reach HALT") && program.verify(machine);
}

bool extendedRam()
{
    Program program;
    program.in(0xE2, 0xFF, "Expansion read and write are disabled at reset");
    program.in(0xE3, 0xF0, "Bank 0 is selected at reset");
    program.write(0x0000, 0xA5);
    program.write(0x7FFF, 0xB6);
    program.write(0x8000, 0xC7);
    program.out(0x71, 0xFE);
    program.out(0xE2, 0x10);
    program.in(0xE2, 0xEF, "E2h reports write-only mapping");
    for (std::uint8_t bank = 0; bank < 4; ++bank) {
        program.out(0xE3, 0xA0 | bank);
        program.in(0xE3, 0xF0 | bank, "E3h reports the selected inner bank");
        program.write(0x0000, 0x10 + bank);
        program.write(0x7FFF, 0x20 + bank);
    }
    program.read(0x0000, 0x21, "Write-only mapping still reads BASIC ROM");
    program.read(0x7FFF, 0x5B, "Write-only mapping still reads the extension ROM");
    program.out(0xE2, 0x01);
    program.in(0xE2, 0xFE, "E2h reports read-only mapping");
    for (std::uint8_t bank = 0; bank < 4; ++bank) {
        program.out(0xE3, bank);
        program.read(0x0000, 0x10 + bank, "First byte is independent per bank");
        program.read(0x7FFF, 0x20 + bank, "Last byte is independent per bank");
    }
    program.write(0x0000, 0xD8);
    program.read(0x0000, 0x13, "Read-only mapping writes through to main RAM");
    program.out(0x31, 0x02);
    program.out(0xE2, 0x11);
    program.in(0xE2, 0xEE, "E2h reports both directions enabled");
    program.read(0x8000, 0xC7, "Address 8000h stays outside the expansion");
    program.out(0xE3, 4);
    program.in(0xE3, 0xFF, "The next card is absent");
    program.read(0x0000, 0xFF, "Unpopulated bank reads the open bus");
    program.write(0x0000, 0x00);
    program.out(0xE3, 0);
    program.read(0x0000, 0x10, "Unpopulated bank does not mirror bank 0");
    program.out(0xE2, 0);
    program.read(0x0000, 0xD8, "Unpopulated bank does not write to main RAM");
    program.read(0x7FFF, 0xB6, "Disabling mapping restores main RAM");
    program.code.push_back(0x76);

    RomImages roms;
    program.install(roms.n88.emplace());
    roms.expansion[0].emplace().back() = 0x5B;
    Machine machine({.model = ace88::MachineModel::Ma}, roms);
    machine.runUntil(50'000);
    const bool ma = check(machine.halted(), "MA expansion program reaches HALT") && program.verify(machine);

    Program fa;
    fa.out(0xE2, 0x11);
    fa.out(0xE3, 3);
    fa.in(0xE2, 0xFF, "No expansion control on the FA configuration");
    fa.in(0xE3, 0xFF, "No expansion bank on the FA configuration");
    fa.read(0x7FFF, 0, "FA still reads BASIC ROM");
    fa.code.push_back(0x76);
    fa.install(*roms.n88);
    Machine withoutExpansion({}, roms);
    withoutExpansion.runUntil(50'000);
    return ma && check(withoutExpansion.halted(), "FA expansion program reaches HALT") &&
        fa.verify(withoutExpansion);
}

bool dictionary()
{
    Program program;
    program.write(0xC000, 0x61);
    program.write(0xF000, 0x62);
    program.read(0xC000, 0x61, "Dictionary is disabled at reset");
    program.out(0xF1, 0);
    program.read(0xC000, 0x10, "Reset bank 0 overlays main RAM");
    program.out(0xF0, 0xFF);
    program.read(0xC000, 0x31, "Only five bank bits are significant");
    program.read(0xFFFF, 0x96, "The last byte of bank 31 is accessible");
    program.read(0xF000, 0x52, "The dictionary overlays high-speed text RAM");
    program.write(0xC000, 0x66);
    program.write(0xF000, 0x67);
    program.read(0xC000, 0x31, "CPU writes cannot modify dictionary ROM");
    program.out(0x5C, 0);
    program.write(0xC000, 0x5A);
    program.read(0xC000, 0x5A, "Independent GVRAM overrides the dictionary");
    program.out(0x32, 0x40);
    program.out(0x35, 0x80);
    program.read(0xC000, 0xA5, "Graphics ALU overrides the dictionary");
    program.out(0x35, 0);
    program.read(0xC000, 0x31, "Leaving graphics accesses restores the dictionary");
    program.in(0xF0, 0xFF, "Dictionary bank port is write only");
    program.in(0xF1, 0xFF, "Dictionary control port has open-bus readback");
    program.out(0xF1, 0x81);
    program.read(0xC000, 0x66, "Deselecting reveals the underlying main RAM write");
    program.read(0xF000, 0x67, "Deselecting reveals the underlying text RAM write");
    program.code.push_back(0x76);

    RomImages roms;
    auto image = std::make_shared<RomImages::Dictionary>();
    image->front() = 0x10;
    (*image)[0x7C000] = 0x31;
    (*image)[0x7F000] = 0x52;
    image->back() = 0x96;
    roms.dictionary = image;
    program.install(roms.n88.emplace());
    const auto machine = std::make_unique<Machine>(ace88::MachineConfig{.model = ace88::MachineModel::Ma}, roms);
    machine->runUntil(50'000);
    const bool ma = check(machine->halted(), "MA dictionary program reaches HALT") && program.verify(*machine);

    Program noDictionary;
    noDictionary.write(0xC000, 0xB3);
    noDictionary.out(0xF0, 31);
    noDictionary.out(0xF1, 0);
    noDictionary.read(0xC000, 0xB3, "Absent or unsupported dictionary leaves main RAM mapped");
    noDictionary.code.push_back(0x76);
    noDictionary.install(*roms.n88);
    for (const auto model : {ace88::MachineModel::Fa, ace88::MachineModel::Ma}) {
        roms.dictionary = model == ace88::MachineModel::Fa ? image : nullptr;
        const auto disabled = std::make_unique<Machine>(ace88::MachineConfig{.model = model}, roms);
        disabled->runUntil(50'000);
        if (!check(disabled->halted(), "Dictionary fallback program reaches HALT") ||
            !noDictionary.verify(*disabled)) {
            return false;
        }
    }
    return ma;
}

struct TimingResult {
    Machine::Tick haltTime;
    Machine::Tick tStates;
    std::uint8_t valueAtEvent;
    Machine::Tick tStatesAtEvent;
    bool ok;
};

TimingResult runTiming(CpuClock clock, bool memoryWait, bool split, BasicMode mode = BasicMode::V2)
{
    constexpr std::uint8_t program[] = {
        0x3E, 0x42,       // LD A,42h
        0x32, 0x00, 0x90, // LD (9000h),A
        0x3A, 0x00, 0x90, // LD A,(9000h)
        0xD3, 0x78,       // OUT (78h),A
        0xDB, 0x70,       // IN A,(70h)
        0x32, 0x01, 0x90, // LD (9001h),A
        0xDB, 0x6E,       // IN A,(6Eh)
        0x32, 0x02, 0x90, // LD (9002h),A
        0x76,             // HALT
    };
    RomImages roms;
    std::ranges::copy(program, roms.n88.emplace().begin());
    Machine machine({.clock = clock, .memoryWait = memoryWait, .mode = mode}, roms);
    constexpr Machine::Tick event = 31;
    if (split) {
        for (Machine::Tick tick = 1; tick < event; ++tick) {
            machine.runUntil(tick);
        }
    }
    machine.runUntil(event);
    const auto value = machine.peek(0x9000);
    const auto tStates = machine.cpuTStates();
    const bool exactEventTime = machine.now() == event;
    machine.runUntil(event - 1);
    const bool monotonicTime = machine.now() == event && machine.cpuTStates() == tStates;
    while (!machine.halted() && machine.now() < 300) {
        machine.runUntil(machine.now() + 1);
    }
    const auto clockPort = clock == CpuClock::MHz4 ? 0x90 : 0x10;
    const bool ok = check(exactEventTime && monotonicTime, "Virtual event deadline was missed") &&
        check(machine.halted(), "Timing test did not reach HALT") &&
        check(machine.peek(0x9000) == 0x42 && machine.peek(0x9001) == 0x81 &&
              machine.peek(0x9002) == clockPort, "Memory or I/O was missed or repeated");
    return {machine.now(), machine.cpuTStates(), value, tStates, ok};
}

bool timing()
{
    const auto slow = runTiming(CpuClock::MHz4, false, false);
    const auto slowWait = runTiming(CpuClock::MHz4, true, false);
    const auto slowSplit = runTiming(CpuClock::MHz4, true, true);
    const auto fast = runTiming(CpuClock::MHz8, false, false);
    const auto fastWait = runTiming(CpuClock::MHz8, true, false);
    constexpr Machine::Tick memoryReads = 22; // Nine opcodes, twelve operands, one data read.
    return slow.ok && slowWait.ok && slowSplit.ok && fast.ok && fastWait.ok &&
        check(slow.haltTime == 2 * fast.haltTime && slow.tStates == fast.tStates,
              "CPU clock changes virtual duration by exactly two") &&
        check(slowWait.tStates == slow.tStates + memoryReads &&
              slowWait.haltTime == slow.haltTime + 2 * memoryReads,
              "4 MHz waits must include each ordinary memory read and only those reads") &&
        check(fastWait.haltTime == fast.haltTime, "8 MHz omits extra board waits") &&
        check(slow.valueAtEvent == 0 && slowWait.valueAtEvent == 0 && fast.valueAtEvent == 0x42 &&
              slow.tStatesAtEvent == 15 && fast.tStatesAtEvent == 31,
              "The same virtual event time sees independent CPU progress") &&
        check(slowSplit.haltTime == slowWait.haltTime &&
              slowSplit.tStatesAtEvent == slowWait.tStatesAtEvent &&
              slowSplit.valueAtEvent == slowWait.valueAtEvent,
              "Pausing at odd ticks changes the result");
}

Machine::Tick runBankRead(std::uint8_t mode, std::uint8_t bankPort, std::uint8_t addressHigh,
                          bool memoryWait)
{
    const std::uint8_t program[] = {
        0x3E, mode,               // LD A,mode
        0xD3, 0x32,               // OUT (32h),A
        0xD3, bankPort,           // OUT (5Ch or 5Fh),A
        0x3A, 0x00, addressHigh,  // LD A,(C000h or F000h)
        0x76,                     // HALT
    };
    RomImages roms;
    std::ranges::copy(program, roms.n88.emplace().begin());
    Machine machine({CpuClock::MHz4, memoryWait}, roms);
    while (!machine.halted() && machine.now() < 160) {
        machine.runUntil(machine.now() + 2);
    }
    return machine.halted() ? machine.cpuTStates() : 0;
}

bool bankWaits()
{
    const auto baseline = runBankRead(0x10, 0x5F, 0xF0, false);
    const auto mainRam = runBankRead(0x10, 0x5F, 0xF0, true);
    const auto textRam = runBankRead(0x00, 0x5F, 0xF0, true);
    const auto graphicsRam = runBankRead(0x00, 0x5C, 0xC0, true);
    constexpr Machine::Tick instructionReads = 10; // Five opcodes and five operands.
    return check(baseline != 0, "Bank wait test did not reach HALT") &&
        check(mainRam == baseline + instructionReads + 1,
              "F000h in main RAM adds a wait to the data read") &&
        check(textRam == baseline + instructionReads && graphicsRam == textRam,
              "Fast text RAM and GVRAM omit the ordinary memory read wait");
}

bool modes()
{
    bool ok = true;
    for (const auto mode : {BasicMode::V1S, BasicMode::V1H, BasicMode::V2}) {
        const auto sense = mode == BasicMode::V1S ? 0xB9 : mode == BasicMode::V1H ? 0xF9 : 0x79;
        Program program;
        program.in(0x30, 0xC3, "N88-BASIC selected in all three modes");
        program.in(0x31, sense, "31h reports the startup mode");
        program.out(0x31, 0x39);
        program.in(0x31, sense, "31h reports the mode independently of its write latch");
        program.out(0x71, 0xFE);
        program.read(0x6000, 0x54, "All modes can select internal EROM 0");
        program.out(0x70, 0x90);
        program.write(0x8000, 0x43);
        program.read(0x9000, 0x43, "All modes map the text window into RAM");
        program.out(0x32, 0);
        program.write(0xF000, 0xA1);
        program.out(0x32, 0x10);
        program.write(0xF000, 0xB2);
        program.out(0x32, 0);
        program.read(0xF000, mode == BasicMode::V1S ? 0xB2 : 0xA1,
                     "TMODE cannot select high-speed text RAM in V1S");
        program.out(0x5C, 0);
        program.write(0xF000, 0xC3);
        program.out(0x5F, 0);
        program.out(0x32, 0x10);
        program.read(0xF000, 0xB2, "GVRAM selection leaves main RAM intact");
        program.code.push_back(0x76);

        RomImages roms;
        std::ranges::copy(program.code, roms.n88.emplace().begin());
        roms.expansion[0].emplace().front() = 0x54;
        Machine machine({.mode = mode}, roms);
        machine.runUntil(4000);
        ok &= check(machine.halted(), "Mode test reached HALT") && program.verify(machine);
    }

    const auto baseline = runTiming(CpuClock::MHz4, false, false);
    const auto explicitWait = runTiming(CpuClock::MHz4, true, false);
    const auto v1s = runTiming(CpuClock::MHz4, false, false, BasicMode::V1S);
    const auto v1sWait = runTiming(CpuClock::MHz4, true, true, BasicMode::V1S);
    const auto v1h = runTiming(CpuClock::MHz4, false, false, BasicMode::V1H);
    const auto v1hWait = runTiming(CpuClock::MHz4, true, false, BasicMode::V1H);
    const auto fast = runTiming(CpuClock::MHz8, false, false);
    const auto v1sFast = runTiming(CpuClock::MHz8, true, false, BasicMode::V1S);
    return check(v1s.tStates == baseline.tStates + 9,
                 "4 MHz V1S with memory wait off adds waits only to the nine M1 fetches") &&
           check(v1sWait.tStates == explicitWait.tStates,
                 "V1S does not stack its M1 wait on the ordinary read wait") &&
           check(v1h.tStates == baseline.tStates && v1hWait.tStates == explicitWait.tStates,
                 "V1H uses the same provisional timing as V2") &&
           check(v1sFast.tStates == fast.tStates, "8 MHz retains the existing wait approximation") &&
           ok && baseline.ok && explicitWait.ok && v1s.ok && v1sWait.ok &&
           v1h.ok && v1hWait.ok && fast.ok && v1sFast.ok;
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc != 2) {
        return 2;
    }
    const std::string_view suite = argv[1];
    if (suite == "banks") {
        return banks() ? 0 : 1;
    }
    if (suite == "ma-ram") {
        return extendedRam() ? 0 : 1;
    }
    if (suite == "ma-dictionary") {
        return dictionary() ? 0 : 1;
    }
    if (suite == "timing") {
        return timing() && bankWaits() ? 0 : 1;
    }
    if (suite == "modes") {
        return modes() ? 0 : 1;
    }
    return 2;
}

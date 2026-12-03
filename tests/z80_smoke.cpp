#include <z80.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <span>
#include <vector>

namespace {

enum class Bus { Fetch, Refresh, Read, Write, In, Out, Irq };

struct BusEvent {
    unsigned tick;
    Bus kind;
    std::uint16_t address;
    std::uint8_t data = 0;
    bool operator==(const BusEvent&) const = default;
};

struct TestMachine {
    z80_t cpu{};
    std::uint64_t pins = z80_init(&cpu);
    std::array<std::uint8_t, 65536> memory{};
    unsigned ticks = 0;
    unsigned portReads = 0;
    unsigned portWrites = 0;
    unsigned interruptAcks = 0;
    std::vector<BusEvent> events;

    void tick(std::uint64_t inputs = 0)
    {
        pins = z80_tick(&cpu, (pins & ~(Z80_WAIT | Z80_INT)) | inputs);
        ++ticks;
        const auto address = Z80_GET_ADDR(pins);
        if (pins & Z80_MREQ) {
            if (pins & Z80_RD) {
                Z80_SET_DATA(pins, memory[address]);
                events.push_back({ticks, (pins & Z80_M1) ? Bus::Fetch : Bus::Read,
                                  address, memory[address]});
            } else if (pins & Z80_WR) {
                memory[address] = Z80_GET_DATA(pins);
                events.push_back({ticks, Bus::Write, address, memory[address]});
            } else if (pins & Z80_RFSH) {
                events.push_back({ticks, Bus::Refresh, address});
            }
        } else if (pins & Z80_IORQ) {
            if (pins & Z80_M1) {
                ++interruptAcks;
                Z80_SET_DATA(pins, 0x10);
                events.push_back({ticks, Bus::Irq, address, 0x10});
            } else if (pins & Z80_RD) {
                ++portReads;
                const auto data = static_cast<std::uint8_t>(address == 0x4210 ? 0xA5 : 0xFF);
                Z80_SET_DATA(pins, data);
                events.push_back({ticks, Bus::In, address, data});
            } else if (pins & Z80_WR) {
                ++portWrites;
                events.push_back({ticks, Bus::Out, address, Z80_GET_DATA(pins)});
            }
        }
    }
};

bool checkBusProgram(TestMachine& machine, unsigned waitAt = 0, unsigned waitTicks = 0)
{
    constexpr std::array<std::uint8_t, 10> program{
        0x3E, 0x42,       // LD A,42h
        0xDB, 0x10,       // IN A,(10h)
        0x32, 0x00, 0x80, // LD (8000h),A
        0xD3, 0x11,       // OUT (11h),A
        0x76,             // HALT
    };
    std::ranges::copy(program, machine.memory.begin());
    machine.tick();
    constexpr auto fetch = Z80_M1 | Z80_MREQ | Z80_RD;
    if ((machine.pins & fetch) != fetch || Z80_GET_ADDR(machine.pins) != 0) {
        return false;
    }
    while (!(machine.pins & Z80_HALT) && machine.ticks < 100) {
        const auto next = machine.ticks + 1;
        machine.tick(next >= waitAt && next < waitAt + waitTicks ? Z80_WAIT : 0);
    }
    // Pin trace captured before the acesms integration. Tick 1 is the initial fetch.
    std::array expected{
        BusEvent{1, Bus::Fetch, 0, 0x3E}, BusEvent{3, Bus::Refresh, 0},
        BusEvent{6, Bus::Read, 1, 0x42}, BusEvent{8, Bus::Fetch, 2, 0xDB},
        BusEvent{10, Bus::Refresh, 1}, BusEvent{13, Bus::Read, 3, 0x10},
        BusEvent{17, Bus::In, 0x4210, 0xA5}, BusEvent{19, Bus::Fetch, 4, 0x32},
        BusEvent{21, Bus::Refresh, 2}, BusEvent{24, Bus::Read, 5, 0},
        BusEvent{27, Bus::Read, 6, 0x80}, BusEvent{30, Bus::Write, 0x8000, 0xA5},
        BusEvent{32, Bus::Fetch, 7, 0xD3}, BusEvent{34, Bus::Refresh, 3},
        BusEvent{37, Bus::Read, 8, 0x11}, BusEvent{40, Bus::Out, 0xA511, 0xA5},
        BusEvent{43, Bus::Fetch, 9, 0x76}, BusEvent{45, Bus::Refresh, 4},
        BusEvent{47, Bus::Fetch, 9, 0x76},
    };
    for (auto& event : expected) {
        if (event.tick >= waitAt) {
            event.tick += waitTicks;
        }
    }
    return (machine.pins & Z80_HALT) && machine.memory[0x8000] == 0xA5 &&
           machine.portReads == 1 && machine.portWrites == 1 &&
           std::ranges::equal(machine.events, expected);
}

bool checkMode2Interrupt()
{
    TestMachine machine;
    constexpr std::array<std::uint8_t, 11> program{
        0x31, 0x00, 0xF0, // LD SP,F000h
        0x3E, 0x20,       // LD A,20h
        0xED, 0x47,       // LD I,A
        0xED, 0x5E,       // IM 2
        0xFB,             // EI
        0x76,             // HALT
    };
    constexpr std::array<std::uint8_t, 6> handler{
        0x3E, 0x5A,       // LD A,5Ah
        0x32, 0x00, 0x80, // LD (8000h),A
        0x76,             // HALT
    };
    std::ranges::copy(program, machine.memory.begin());
    std::ranges::copy(handler, machine.memory.begin() + 0x3000);
    machine.memory[0x2010] = 0x00;
    machine.memory[0x2011] = 0x30;

    while (!(machine.pins & Z80_HALT) && machine.ticks < 100) {
        machine.tick();
    }
    if (!(machine.pins & Z80_HALT) || machine.interruptAcks != 0) {
        return false;
    }
    for (unsigned i = 0; i < 100; ++i) {
        machine.tick(machine.interruptAcks == 0 ? Z80_INT : 0);
        if (machine.memory[0x8000] == 0x5A && (machine.pins & Z80_HALT)) {
            constexpr std::array expected{
                BusEvent{49, Bus::Irq, 0x2008, 0x10}, BusEvent{51, Bus::Refresh, 0x2009},
                BusEvent{55, Bus::Write, 0xEFFF, 0}, BusEvent{58, Bus::Write, 0xEFFE, 0x0B},
                BusEvent{61, Bus::Read, 0x2010, 0}, BusEvent{64, Bus::Read, 0x2011, 0x30},
                BusEvent{66, Bus::Fetch, 0x3000, 0x3E}, BusEvent{68, Bus::Refresh, 0x200A},
                BusEvent{71, Bus::Read, 0x3001, 0x5A}, BusEvent{73, Bus::Fetch, 0x3002, 0x32},
                BusEvent{75, Bus::Refresh, 0x200B}, BusEvent{78, Bus::Read, 0x3003, 0},
                BusEvent{81, Bus::Read, 0x3004, 0x80}, BusEvent{84, Bus::Write, 0x8000, 0x5A},
                BusEvent{86, Bus::Fetch, 0x3005, 0x76}, BusEvent{88, Bus::Refresh, 0x200C},
                BusEvent{90, Bus::Fetch, 0x3005, 0x76},
            };
            return machine.interruptAcks == 1 && machine.events.size() >= expected.size() &&
                   std::ranges::equal(std::span(machine.events).last(expected.size()), expected);
        }
    }
    return false;
}

bool checkRegisterPairsAndAlu()
{
    TestMachine machine;
    constexpr auto program = std::to_array<std::uint8_t>({
        0x31, 0x00, 0x90,       // LD SP,9000h
        0x01, 0x34, 0x12,       // LD BC,1234h
        0x06, 0xAB, 0x0E, 0xCD, // LD B,ABh; LD C,CDh
        0xC5, 0xDD, 0xE1,       // PUSH BC; POP IX
        0xDD, 0x26, 0x12, 0xDD, 0x2E, 0x34, // LD IXH,12h; LD IXL,34h
        0xFD, 0x21, 0x00, 0x90, // LD IY,9000h
        0xFD, 0x26, 0xA0, 0xFD, 0x2E, 0x02, // LD IYH,A0h; LD IYL,02h
        0xDD, 0x36, 0xFE, 0x81, // LD (IX-2),81h
        0xDD, 0xCB, 0xFE, 0x06, // RLC (IX-2), sets carry
        0xFD, 0x7E, 0x00,       // LD A,(IY)
        0xCE, 0x00,             // ADC A,0, result 80h with S/H/PV
        0xF5, 0xE1, 0x22, 0x00, 0x80, // PUSH AF; POP HL; LD (8000h),HL
        0xFE, 0x28,             // CP 28h, X/Y come from operand; A stays 80h
        0xF5, 0xE1, 0x22, 0x02, 0x80,
        0xD9, 0x01, 0x56, 0x78, 0xD9, // EXX; LD BC,7856h; EXX
        0xC5, 0xE1, 0x22, 0x04, 0x80, // PUSH BC; POP HL; LD (8004h),HL
        0x76,
    });
    std::ranges::copy(program, machine.memory.begin());
    machine.memory[0xA002] = 0x7F;
    while (!(machine.pins & Z80_HALT) && machine.ticks < 350) {
        machine.tick();
    }
    constexpr std::array<std::uint8_t, 6> expected{0x94, 0x80, 0x3E, 0x80, 0xCD, 0xAB};
    return (machine.pins & Z80_HALT) && machine.memory[0x1232] == 0x03 &&
           std::ranges::equal(std::span(machine.memory).subspan(0x8000, expected.size()), expected);
}

} // namespace

int main()
{
    TestMachine baseline;
    constexpr unsigned waitTicks = 2;
    if (!checkBusProgram(baseline)) {
        std::cerr << "Z80 memory or I/O bus trace differs\n";
        return 1;
    }
    // Fetch, operand read, IN, and WAIT just after the OUT strobe.
    for (const unsigned waitAt : {2, 6, 17, 41}) {
        TestMachine withWait;
        if (!checkBusProgram(withWait, waitAt, waitTicks) ||
            withWait.ticks != baseline.ticks + waitTicks) {
            std::cerr << "Z80 bus trace with WAIT differs at T-state " << waitAt << '\n';
            return 1;
        }
    }
    if (!checkMode2Interrupt()) {
        std::cerr << "Z80 IM 2 acknowledge or handler execution failed\n";
        return 1;
    }
    if (!checkRegisterPairsAndAlu()) {
        std::cerr << "Z80 register pair or ALU result differs\n";
        return 1;
    }
}

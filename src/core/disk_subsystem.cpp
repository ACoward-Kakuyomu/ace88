#include "disk_subsystem.h"

namespace ace88 {
namespace {

constexpr std::uint8_t unmappedData = 0xFF;
constexpr std::uint16_t ramBase = 0x4000;

constexpr std::uint8_t swapNibbles(std::uint8_t data)
{
    return static_cast<std::uint8_t>((data << 4) | (data >> 4));
}

} // namespace

DiskSubsystem::DiskSubsystem(bool diskBoot, bool supports2Hd)
    : fdc_(supports2Hd)
{
    if (diskBoot) {
        fdc_.setMotors(3); // Initial motor state for a 2D disk boot.
    }
}

std::uint8_t DiskSubsystem::Pio::outputMask(unsigned port) const
{
    if (port == 0) {
        return (control & 0x10) ? 0 : 0xFF;
    }
    if (port == 1) {
        return (control & 0x02) ? 0 : 0xFF;
    }
    return static_cast<std::uint8_t>(((control & 0x08) ? 0 : 0xF0) |
                                     ((control & 0x01) ? 0 : 0x0F));
}

std::uint8_t DiskSubsystem::readPio(Side side, std::uint8_t port) const
{
    const unsigned reg = port & 3;
    if (reg == 3) {
        return unmappedData;
    }
    const auto& local = pio_[static_cast<unsigned>(side)];
    const auto& peer = pio_[static_cast<unsigned>(side) ^ 1u];
    const auto localMask = local.outputMask(reg);
    std::uint8_t input;
    if (reg == 2) {
        input = swapNibbles(peer.output[2] & peer.outputMask(2));
    } else {
        const auto other = reg ^ 1u;
        input = peer.outputMask(other) ? peer.output[other] : unmappedData;
    }
    return static_cast<std::uint8_t>((local.output[reg] & localMask) | (input & ~localMask));
}

void DiskSubsystem::writePio(Side side, std::uint8_t port, std::uint8_t data)
{
    auto& local = pio_[static_cast<unsigned>(side)];
    const unsigned reg = port & 3;
    if (reg != 3) {
        local.output[reg] = data;
    } else if (data & 0x80) {
        if (data & 0x64) {
            local = {}; // Modes 1/2 are outside this model.
        } else {
            local.control = data;
            local.output.fill(0);
        }
    } else {
        const auto mask = static_cast<std::uint8_t>(1u << ((data >> 1) & 7));
        auto& portC = local.output[2];
        portC = static_cast<std::uint8_t>((portC & ~mask) | ((data & 1) ? mask : 0));
    }
}

std::uint8_t DiskSubsystem::readSubPort(std::uint8_t port)
{
    if (port >= 0xFC) {
        return readPio(Side::Sub, port);
    }
    switch (port) {
    case 0xF8:
        fdc_.terminalCount();
        return unmappedData;
    case 0xFA:
        return fdc_.status();
    case 0xFB:
        return fdc_.readData();
    default:
        return unmappedData;
    }
}

void DiskSubsystem::writeSubPort(std::uint8_t port, std::uint8_t data)
{
    if (port >= 0xFC) {
        writePio(Side::Sub, port, data);
    } else if (port == 0xF4) {
        fdc_.setDriveMode(data);
    } else if (port == 0xF8) {
        fdc_.setMotors(data);
    } else if (port == 0xFB) {
        fdc_.writeData(data);
    }
}

void DiskSubsystem::step(std::span<const std::uint8_t> rom)
{
    fdc_.tick();
    pins_ = z80_tick(&cpu_, (pins_ & ~Z80_INT) | (fdc_.irq() ? Z80_INT : 0));
    const auto address = Z80_GET_ADDR(pins_);
    if (pins_ & Z80_MREQ) {
        const bool ramSelected = address >= ramBase && address < ramBase + ram_.size();
        if (pins_ & Z80_RD) {
            auto data = unmappedData;
            if (address < rom.size()) {
                data = rom[address];
            } else if (ramSelected) {
                data = ram_[address - ramBase];
            }
            Z80_SET_DATA(pins_, data);
        } else if (ramSelected && (pins_ & Z80_WR)) {
            ram_[address - ramBase] = Z80_GET_DATA(pins_);
        }
    } else if (pins_ & Z80_IORQ) {
        const auto port = static_cast<std::uint8_t>(address);
        if (pins_ & Z80_M1) {
            Z80_SET_DATA(pins_, 0); // NOP on the bus for IM 0.
        } else if (pins_ & Z80_RD) {
            Z80_SET_DATA(pins_, readSubPort(port));
        } else if (pins_ & Z80_WR) {
            writeSubPort(port, Z80_GET_DATA(pins_));
        }
    }
}

} // namespace ace88

#pragma once

#include "floppy_controller.h"

#include <z80.h>

#include <variant>

namespace ace88 {

class DiskSubsystem {
public:
    using FaRom = std::array<std::uint8_t, 0x0800>;
    using MaRom = std::array<std::uint8_t, 0x2000>;
    using Rom = std::variant<FaRom, MaRom>;

    explicit DiskSubsystem(bool diskBoot, bool supports2Hd);

    std::uint8_t readHostPort(std::uint8_t port) const { return readPio(Side::Main, port); }
    void writeHostPort(std::uint8_t port, std::uint8_t data) { writePio(Side::Main, port, data); }
    bool mount(unsigned drive, std::span<const std::uint8_t> bytes, unsigned imageNumber)
    {
        return fdc_.mount(drive, bytes, imageNumber);
    }
    bool mount(const std::array<std::span<const std::uint8_t>, 2>& images)
    {
        return fdc_.mount(images);
    }
    bool eject(unsigned drive) { return fdc_.eject(drive); }
    std::span<const std::uint8_t> image(unsigned drive) const { return fdc_.image(drive); }
    void step(std::span<const std::uint8_t> rom);

private:
    enum class Side { Main, Sub };

    struct Pio {
        std::array<std::uint8_t, 3> output{};
        std::uint8_t control = 0x9B; // Mode 0, all ports input.

        std::uint8_t outputMask(unsigned port) const;
    };

    std::uint8_t readPio(Side side, std::uint8_t port) const;
    void writePio(Side side, std::uint8_t port, std::uint8_t data);
    std::uint8_t readSubPort(std::uint8_t port);
    void writeSubPort(std::uint8_t port, std::uint8_t data);

    std::array<std::uint8_t, 0x4000> ram_{};
    z80_t cpu_{};
    std::uint64_t pins_ = z80_init(&cpu_);
    std::array<Pio, 2> pio_;
    FloppyController fdc_;
};

} // namespace ace88

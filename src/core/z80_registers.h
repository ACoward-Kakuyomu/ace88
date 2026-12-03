#pragma once

#include <array>
#include <bit>
#include <cstdint>

namespace ace88 {

enum class Z80Alu8 { Add, AddCarry, Subtract, SubtractCarry, And, Xor, Or, Compare };

// Adapted from acesms Z80Registers and Z80::alu8. See THIRD_PARTY_NOTICES.md.
struct Z80Registers {
    std::uint16_t af{};
    std::uint16_t bc{};
    std::uint16_t de{};
    std::array<std::uint16_t, 3> hlx{}; // HL, IX, IY.
    std::uint16_t afAlternate{};
    std::uint16_t bcAlternate{};
    std::uint16_t deAlternate{};
    std::uint16_t hlAlternate{};
    std::uint16_t sp{};
    std::uint16_t pc{};
    std::uint16_t wz{};
    std::uint8_t i{};
    std::uint8_t r{};

    static constexpr std::uint8_t high(std::uint16_t pair)
    {
        return static_cast<std::uint8_t>(pair >> 8);
    }

    static constexpr std::uint8_t low(std::uint16_t pair)
    {
        return static_cast<std::uint8_t>(pair);
    }

    static constexpr void setHigh(std::uint16_t& pair, std::uint8_t value)
    {
        pair = static_cast<std::uint16_t>((pair & 0x00FF) | (value << 8));
    }

    static constexpr void setLow(std::uint16_t& pair, std::uint8_t value)
    {
        pair = static_cast<std::uint16_t>((pair & 0xFF00) | value);
    }

    constexpr std::uint8_t a() const { return high(af); }
    constexpr std::uint8_t f() const { return low(af); }
    constexpr std::uint8_t b() const { return high(bc); }
    constexpr std::uint8_t c() const { return low(bc); }
    constexpr std::uint8_t d() const { return high(de); }
    constexpr std::uint8_t e() const { return low(de); }
    constexpr std::uint8_t h() const { return high(hlx[0]); }
    constexpr std::uint8_t l() const { return low(hlx[0]); }

    constexpr void setA(std::uint8_t value) { setHigh(af, value); }
    constexpr void setF(std::uint8_t value) { setLow(af, value); }
    constexpr void setB(std::uint8_t value) { setHigh(bc, value); }
    constexpr void setC(std::uint8_t value) { setLow(bc, value); }
    constexpr void setD(std::uint8_t value) { setHigh(de, value); }
    constexpr void setE(std::uint8_t value) { setLow(de, value); }
    constexpr void setH(std::uint8_t value) { setHigh(hlx[0], value); }
    constexpr void setL(std::uint8_t value) { setLow(hlx[0], value); }

    constexpr void alu8(Z80Alu8 operation, std::uint8_t operand)
    {
        const auto acc = a();
        if (operation >= Z80Alu8::And && operation <= Z80Alu8::Or) {
            const auto value = static_cast<std::uint8_t>(operation == Z80Alu8::And ? acc & operand :
                operation == Z80Alu8::Xor ? acc ^ operand : acc | operand);
            setA(value);
            setF(static_cast<std::uint8_t>((value & 0xA8) | (value == 0 ? 0x40 : 0) |
                (operation == Z80Alu8::And ? 0x10 : 0) | (std::popcount(value) % 2 == 0 ? 0x04 : 0)));
            return;
        }
        const bool compare = operation == Z80Alu8::Compare;
        const bool subtract = compare || operation == Z80Alu8::Subtract ||
            operation == Z80Alu8::SubtractCarry;
        const int carry = operation == Z80Alu8::AddCarry || operation == Z80Alu8::SubtractCarry
            ? f() & 1 : 0;
        const int wide = subtract ? acc - operand - carry : acc + operand + carry;
        const auto value = static_cast<std::uint8_t>(wide);
        const auto overflow = subtract
            ? (acc ^ operand) & (acc ^ value) : ~(acc ^ operand) & (acc ^ value);
        if (!compare) {
            setA(value);
        }
        const auto xy = compare ? operand : value;
        setF(static_cast<std::uint8_t>((value & 0x80) | (xy & 0x28) | (value == 0 ? 0x40 : 0) |
            ((acc ^ operand ^ value) & 0x10) | ((overflow & 0x80) >> 5) |
            (subtract ? 0x02 : 0) | (wide < 0 || wide > 0xFF ? 1 : 0)));
    }
};

} // namespace ace88

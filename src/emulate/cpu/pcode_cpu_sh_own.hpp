// emulate/cpu/pcode_cpu_sh_own.hpp -- what the SuperH p-code adapter (pcode_cpu_sh.cpp) carries itself, because the descriptions (sh-2.sla, SuperH4_le.sla) leave it out or
// do not hold the machine's state for it: the SH-4's FPU, register banks, SSR/SPC/SGR/DBR, FPSCR/FPUL, RTE, SHAD/SHLD, the cache instructions, the status register moves,
// MAC.W and MAC.L's saturation, and the delayed branches whose delay slot is one of these or one the emulator must not run (the branch's effect is made here).
//
// The adapter copies the emulator's registers in, runs one word, and copies them back: the state that is only here (the banks, the FPU) stays between words.
#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "emulate/sh2.hpp"

namespace cb::emulate::pcode_cpu {

class ShOwn {
public:
    explicit ShOwn(emulate::sh2::Bus& bus) : bus_(&bus), sh4_(bus.variant() == emulate::sh2::Variant::Sh4) {
        if (sh4_) sr = 0x700000F0;   // MD, RB and BL set and the interrupts masked, as a reset leaves it
    }

    std::array<std::uint32_t, 16> r{};
    std::uint32_t pr = 0, gbr = 0, vbr = 0;
    std::uint32_t mach = 0, macl = 0;
    std::uint32_t sr = 0xF0;
    // The SH-4's
    std::uint32_t ssr = 0, spc = 0, sgr = 0, dbr = 0;
    std::array<std::uint32_t, 8> bank{};                  // R0-R7 of the register bank SR.RB does not select
    std::uint32_t fpscr = 0, fpul = 0;
    std::array<std::array<std::uint32_t, 16>, 2> fp{};    // fp[FPSCR.FR] is FR0-FR15, the other XF0-XF15 (bit patterns)

    std::uint32_t fr(unsigned n) const { return fp[(fpscr & emulate::sh2::fpscr::FR) != 0 ? 1 : 0][n & 15]; }
    // Write SR as LDC does: the bits the chip keeps, with R0-R7 swapped with the other bank when RB changes.
    void set_sr(std::uint32_t value);

    // What a delayed branch does to the flow once its delay slot has run.
    struct Flow {
        std::uint32_t target = 0;
        bool taken = false;
        bool restore_sr = false;   // the SH-4's RTE: SR comes back from SSR after the slot
        std::uint32_t new_sr = 0;
    };
    // A delayed branch at `at` (BRA BSR BRAF BSRF JMP JSR RTS RTE BT/S BF/S): its effects on the registers, and where it goes.
    std::optional<emulate::sh2::Fault> branch(std::uint16_t word, std::uint32_t at, Flow& flow);
    // The instruction at `at` that is not a branch (one of the words the file's head lists).
    std::optional<emulate::sh2::Fault> execute(std::uint16_t word, std::uint32_t at);

private:
    std::optional<emulate::sh2::Fault> load(std::uint32_t at, std::uint32_t address, unsigned size, std::uint32_t& value);
    std::optional<emulate::sh2::Fault> store(std::uint32_t at, std::uint32_t address, unsigned size, std::uint32_t value);
    std::optional<emulate::sh2::Fault> mac_w(std::uint32_t at, unsigned rm, unsigned rn);
    std::optional<emulate::sh2::Fault> mac_l(std::uint32_t at, unsigned rm, unsigned rn);
    // The SH-4's own words: handled = false leaves the word to the system register moves of execute().
    struct Outcome {
        bool handled = false;
        std::optional<emulate::sh2::Fault> fault;
    };
    Outcome sh4_system(std::uint16_t word, std::uint32_t at);
    std::optional<emulate::sh2::Fault> fmov(std::uint16_t word, std::uint32_t at);
    std::optional<emulate::sh2::Fault> fpu(std::uint16_t word);
    void set_t(bool v) { sr = v ? (sr | emulate::sh2::sr::T) : (sr & ~emulate::sh2::sr::T); }
    bool t() const { return (sr & emulate::sh2::sr::T) != 0; }

    emulate::sh2::Bus* bus_;
    bool sh4_;
};

}  // namespace cb::emulate::pcode_cpu

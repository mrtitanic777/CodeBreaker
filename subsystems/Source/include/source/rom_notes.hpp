// source/rom_notes.hpp -- what the code of a PC's ROM (its BIOS, an option ROM) works on, by name.
//
// A program says what it does by the system services it calls; a BIOS works on the hardware itself, so its text is numbers: I/O ports, the
// BIOS's variables in segment 40h, bytes of the CMOS memory, the places every BIOS has in common. Their names are knowledge
// (config/knowledge/pc/registers.json); which of them an instruction means follows from what its segment and port registers hold there, and
// that is followed here through the whole program (constants, `push`/`pop`, calls: a routine starts with what all its callers agree on).
//
//     const RomNotes notes(instructions, starts, called, segment_bytes, RomNames::standard());
//     notes.text(at, "mov    ax, word ptr ds:[013h]")   ->  "mov    ax, word ptr ds:[memory_size_kb]"
//     notes.comment(at)                                 ->  "FDC_STATUS"            (what `in al, dx` reads)
//     notes.equates()                                       the names used, as the `equ` lines the text needs
//
// Positions are offsets in the ROM's segment.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"

namespace cb::source::rom_notes {

// A routine recognised by its bytes (config/knowledge/pc/routines.json): `digest` is over the first `size` bytes with what differs between
// builds left out (routine_digest). Places inside are by their distance from its start.
struct Routine {
    std::string name;
    std::string about;                              // what it does, what it is given and gives back
    std::uint32_t size = 0;
    std::string al, ah, bx;                         // what the register means to it: "cmos" (an index of the CMOS memory), "setting" (a few
                                                    // bits of it: BH = index, BL = lowest bit + 8 * (bits - 1) + 80h for the second bank)
    std::string calls;                              // the routine its first call or jump out goes to: tells apart those that only pass on
    bool place = false;                             // no routine, a place that is jumped to (an interrupt's handler, one of its functions)
    std::string text;                               // where it is given a text that ends with a zero byte: "stack" (its offset, pushed), "si"
    std::map<std::uint32_t, std::string> labels;    // places jumped to
    std::map<std::uint32_t, std::string> notes;     // said at the instruction there
    std::map<std::uint32_t, std::string> data;      // the name of the place in the ROM that the instruction there refers to
};

// A ROM known as a whole (config/knowledge/pc/roms.json), by the digest of all its bytes: every place of it that has a name, and the variables
// it keeps in memory.
struct KnownRom {
    std::map<std::uint32_t, std::string> places;                          // by offset: routines, labels, tables
    std::map<std::uint32_t, std::string> about;                           // what the routine there does
    struct Memory {
        std::string segment;                         // "ds", "es", "fs" or "gs"
        std::uint32_t from = 0, to = 0xFFFF;         // the code that has it point there: parts of a ROM keep their data in segments of their own
        std::map<std::uint32_t, std::string> names;  // by offset
    };
    std::vector<Memory> memory;
    std::vector<std::uint32_t> segments;             // where its code segments begin, in order, for a ROM whose parts run in segments of their own
    std::vector<std::uint32_t> starts, starts32;     // where its routines begin, 16-bit and 32-bit ones, in order
    std::vector<std::uint32_t> data;                 // tables and variables in it

    std::uint32_t segment_of(std::uint32_t at) const;   // the one the code at `at` runs in
};

// What turns a label of the ROM's segment into an offset in the code segment that begins at `base` of it: "" for 0, " - 02BDCh".
std::string less_base(std::uint32_t base);

struct RomNames {
    struct Field {
        std::string name;
        std::uint32_t width = 1;
    };
    std::map<std::uint32_t, std::string> ports, cmos, handlers, places;   // by port, index, interrupt, offset in segment F000h
    std::map<std::uint32_t, std::string> drive_record;                    // the fields of what the disk routines keep of a drive, by offset
    std::map<std::uint32_t, Field> variables;                             // by offset in segment 40h
    std::multimap<std::string, Routine, std::less<>> routines;            // by digest
    std::map<std::string, KnownRom, std::less<>> roms;                    // by digest (rom_digest)
    static const RomNames& standard();
};

struct Insn {
    Bytes bytes;
    std::string mnemonic;
    std::string operands;                 // as the decoder writes them: "ax, word ptr [0x13]"
    std::optional<std::uint32_t> target;  // of a near jump or call
};

// The place in the ROM an instruction reads as data (`cs:[0xace0]`, `cs:[bx - 0x2b41]`), nullopt for one that reads none.
std::optional<std::uint32_t> rom_place(const Insn& insn);

// The digest a routine is known by, after each instruction from `start` on, up to `limit` bytes: {bytes so far, digest}. Left out of it: the
// distances of near jumps and calls that leave the stretch's 128-byte reach, and the offsets of data in the ROM.
std::vector<std::pair<std::uint32_t, std::string>> routine_digests(const std::map<std::uint32_t, Insn>& code, std::uint32_t start, std::uint32_t limit);

// The digest a whole ROM is known by: FNV-1a over its segment's bytes, 16 hexadecimal digits.
std::string rom_digest(ByteView rom);

class RomNotes {
public:
    // `starts`: where code begins with nothing known of its registers; `functions`: every routine's start; `rom`: the segment's bytes;
    // `tables`: the jump tables in it, each with the places it leads to.
    RomNotes(const std::map<std::uint32_t, Insn>& code, const std::set<std::uint32_t>& starts, const std::set<std::uint32_t>& functions, ByteView rom,
             const RomNames& names, bool system_rom, const std::map<std::uint32_t, std::vector<std::uint32_t>>& tables = {});

    // The instruction's text with what it refers to by name.
    std::string text(std::uint32_t at, const std::string& written) const;
    // What to say beside it; empty: nothing.
    std::string comment(std::uint32_t at) const;
    // Names for places of the segment: routines, labels, data.
    const std::map<std::uint32_t, std::string>& names() const { return names_; }
    // Places of the segment that instructions refer to as data.
    const std::set<std::uint32_t>& data() const { return data_; }
    // Places of the segment that hold a text the code shows, which ends with a zero byte.
    const std::set<std::uint32_t>& texts() const { return texts_; }
    // What a routine is, where that is known.
    const Routine* routine(std::uint32_t at) const;
    // `name equ number` of every name text() may have used.
    std::vector<std::string> equates() const;

private:
    // A word a register may hold: a number, or the segment of the extended BIOS data area, or the code's own segment.
    using Word = std::optional<std::uint32_t>;
    enum Reg : std::size_t { Ax, Bx, Cx, Dx, Si, Di, Bp, Ds, Es, kRegs };
    struct State {
        std::array<Word, kRegs> low, high;          // by halves, so `mov ah, 2` leaves AL (a segment register is kept in `low`)
        std::vector<Word> stack;
        bool meet(const State& other);              // what both agree on; true: this one changed
        Word word(Reg r) const;
        void set(Reg r, Word value);
    };
    void follow(const std::map<std::uint32_t, Insn>& code, std::set<std::uint32_t> starts, const std::map<std::uint32_t, std::vector<std::uint32_t>>& tables);
    void step(const Insn& i, State& s) const;
    Word memory(std::string_view operand, const State& s) const;
    std::string variable(std::uint32_t offset) const;
    std::uint32_t segment_of(std::uint32_t at) const { return whole_ != nullptr ? whole_->segment_of(at) : 0; }
    static std::optional<std::pair<Reg, int>> reg_of(std::string_view name);   // 0: the whole register, 1: its low half, 2: its high half

    const RomNames& known_;
    Bytes rom_;
    std::map<std::uint32_t, State> before_;
    std::map<std::uint32_t, std::string> names_;
    std::set<std::uint32_t> data_, functions_, texts_;
    std::map<std::uint32_t, const Routine*> routines_;
    const KnownRom* whole_ = nullptr;              // this very ROM, where it is known
    std::map<std::uint32_t, Routine> own_;         // its routines
    bool drives_ = false;                          // it has the disk routines whose drive records `drive_record` describes
    std::map<std::uint32_t, std::string> comments_;
    std::map<std::uint32_t, std::uint32_t> calls_;   // a call -> what it calls
    std::map<std::uint32_t, std::string> mnemonics_;
    std::map<std::uint32_t, std::uint32_t> pushed_texts_;   // the `push` that gives a text -> the text
};

}  // namespace cb::source::rom_notes

// source/pe_writer.hpp -- a 32-bit Windows program as assembly source that builds back into it, byte for byte.
//
//     pe_writer::Result r = pe_writer::reconstruct("lz32.dll", "out", {});
//     r.source, r.image, r.same, r.instructions, r.raw, r.rounds
//
// The whole file is one NASM source assembled flat (-f bin): one section for the headers and one for every section of the image, each
// placed at its file offset (start=) and at its address (vstart=), so a label's value is the address the program sees. Nothing the loader
// patches is a number: every place the base-relocation table names is written as the label it points at, the import table's addresses
// are written as `label - IMAGE`, and the entry point as the label of the entry. Calls and jumps go to labels.
//
// Code is what is reached from the entry point, from the starts of functions, and from every relocated pointer into code (function
// pointers, the tables of a switch), each path stopping at an instruction that would cut through a relocated place; what is not reached
// is data. An instruction is written as its mnemonic only where NASM gives the original's bytes back (checked every round from the
// assembler's map, source/flat_rounds); one that differs, or that the assembler rejects, is written as its bytes with its mnemonic
// beside it. The DOS program in front of the headers (the stub) is the original's bytes, or comes from its own source when that builds
// back (`Options::find_stub`, source/stub.hpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "formats/pe.hpp"
#include "platforms/decoder.hpp"
#include "source/flat_rounds.hpp"
#include "source/stub.hpp"
#include "source/x86_flat.hpp"
#include "l2/l2.hpp"

namespace cb::source::pe_writer {

// The stub's types are the whole-file writers' common ones (source/stub.hpp).
using ::cb::source::FindStub;
using ::cb::source::KeepStub;
using ::cb::source::SearchStub;
using ::cb::source::Stub;

// An address in the program. It is wider than the processor's 32 bits only so that the sum of the image base and a 32-bit field (an
// import table's RVA) is never wrapped into another address.
using Va = std::uint64_t;

struct Options {
    Stub stub = SearchStub{};
    FindStub find_stub;                                 // used for SearchStub; none: the stub's bytes are kept
    std::function<void(std::string_view)> say;          // progress, one line a round
    std::set<Va> functions;                             // where functions begin, by the program's symbol file
    std::set<Va> marks;                                 // places that get a label whatever names them (not one inside an instruction)
    x86_dialect::Dialect dialect = x86_dialect::Dialect::Nasm;   // the source is also written in this one (NASM is always written; MASM beside it as <name>.masm.asm)
};

// A section of the image: what the file says of it, and the writer's own facts.
struct Section {
    std::string name;                // its name in the file
    std::uint32_t virtual_size = 0, virtual_address = 0, raw_size = 0, raw_ptr = 0, characteristics = 0;
    Va va = 0;                       // where it is in memory (the image base and its address)
    Va extent = 0;                   // how far it reaches in memory: to the next section
    bool stored = false;             // it has bytes in the file
    bool code = false;
    std::string nasm_name;           // its name in the source
};

// The program, read and decoded, as the file written whole. Its rounds are flat_rounds::flat's. An instruction is named by its address.
class Image final : public flat_rounds::FlatImage<Va> {
public:
    // `file_name` is how the source names the program. FormatError when `pe` has no sections or lies about its tables.
    // `functions`: where functions begin that are known from elsewhere (a symbol file), beside those the program itself tells of.
    Image(formats::pe::Image pe, std::string file_name, const std::set<Va>& functions = {});
    static Image open(const std::filesystem::path& program, const std::set<Va>& functions = {});

    // The DOS program in front of the headers: assembled from its source at `stub` (included by NASM), instead of the bytes kept.
    void set_stub(std::optional<std::filesystem::path> stub) { stub_ = std::move(stub); }
    void set_marks(std::set<Va> marks) { marks_ = std::move(marks); }

    const formats::pe::Image& pe() const { return pe_; }
    Va image_base() const { return base_; }
    std::span<const Section> sections() const { return sections_; }
    std::size_t instruction_count() const { return insns_.size(); }
    // The instructions found as code, by address.
    const std::map<Va, x86_flat::Insn>& instructions() const { return insns_; }
    // Where each function begins: the entry and the functions found, and every place a call lands, where an instruction was found.
    const std::set<Va>& function_starts() const { return starts_; }
    // The places the base-relocation table names: the address of each relocated dword, and the address it holds.
    const std::map<Va, std::uint32_t>& relocated() const { return sites_; }
    // The label of each import address table slot.
    const std::unordered_map<Va, std::string>& import_labels() const { return imports_; }
    // The last writing, as one L2 tree (each function and section a fragment); build the document with `assembly().document(arena)`.
    const translate::l2::Assembly& assembly() const { return assembly_; }

    flat_rounds::Source<Va> write(const std::set<Va>& raw, bool final) override;
    std::set<Va> differing(ByteView built, const flat_rounds::LabelMap& labels, const std::set<Va>& raw) override;
    bool spread() override { return !std::exchange(spread_, true); }

    // The file's text with `raw` written as bytes. `mark_all`: a label on every instruction (the rounds need them to find where each went).
    flat_rounds::Source<Va> source(const std::set<Va>& raw, bool mark_all);

private:
    ByteView data() const { return pe_.data(); }
    ByteView bytes(std::size_t lo, std::size_t hi) const;      // [lo, hi) of the file, cut to its end
    const Section* section_of(Va va) const;
    std::optional<Va> table_far_behind(Va site, const x86_flat::Insn& insn) const;   // the table a place outside every section stands for
    std::optional<std::size_t> offset(Va va) const;            // the file offset of an address in a section's file part (or the headers)
    std::optional<Va> va_of_offset(std::size_t offset) const;
    std::size_t round_place(std::size_t offset) const;         // where a round puts what the file holds at `offset` (spread())
    bool in_code(Va va) const;
    std::map<std::size_t, std::uint32_t> import_rva_fields() const;

    void decode_code(const std::set<Va>& functions);
    bool text_at(Va va) const;
    bool pushes_a_number(const platforms::Decoder& decoder, Va va) const;
    bool identifier_at(Va va) const;
    std::optional<x86_flat::Insn> instruction(const platforms::Decoder& decoder, Va va) const;
    bool reads_as_code(const platforms::Decoder& decoder, Va va) const;
    bool fits(const x86_flat::Insn& insn) const;
    bool in_a_word(Va va) const;
    std::set<Va> wanted() const;
    std::string name(Va va) const;                              // the name an address would have
    std::string ref(Va va) const;                               // how the source spells an address
    std::string site_ref(Va site) const;                        // ... the address a relocated dword holds
    void find_tables_read_from_later_on();
    std::vector<std::string> text(const x86_flat::Insn& insn, bool raw) const;
    std::optional<std::string> nasm_text(const x86_flat::Insn& insn, const std::optional<std::uint32_t>& target,
                                         const std::vector<std::uint32_t>& inside) const;
    void write_nobits(translate::l2::Assembly& out, const Section& s) const;
    void write_data(translate::l2::Assembly& out, Va from, Va to, bool header) const;

    bool spread_ = false;                                       // the rounds place the sections further apart
    formats::pe::Image pe_;
    std::string file_name_;
    Va base_ = 0;
    std::uint32_t headers_ = 0;                                  // the size of the headers, in the file and in memory
    std::size_t tail_ = 0;                                       // bytes after the last section
    std::vector<Section> sections_;
    std::map<Va, std::uint32_t> sites_;                          // relocated dword -> the address it holds
    std::map<Va, std::uint32_t> before_table_;                   // of those, the ones of a table read from its second entry on -> how far in front of it they point
    std::unordered_map<Va, std::string> imports_;                // an import address table slot -> its label (looked up only)
    std::map<std::size_t, std::uint32_t> rva_fields_;            // file offset of an RVA field of the import directory -> the RVA
    std::optional<std::filesystem::path> stub_;
    std::set<Va> marks_;
    platforms::DecoderSet decoders_;
    std::map<Va, x86_flat::Insn> insns_;
    std::unordered_map<Va, Va> covered_;                         // every byte of an instruction -> where its instruction starts (looked up only)
    std::set<Va> starts_;
    std::map<Va, std::string> placed_;                           // the labelled addresses of the last writing
    translate::l2::Assembly assembly_;
};

// The program's code as assembly that gives its bytes back, a label on every instruction, for whoever needs some of its functions.
struct Listing {
    struct Line {
        Va at = 0;
        int section = 0;
        bool label = false;
        std::string text;
    };
    std::vector<std::string> prelude;
    std::vector<Line> lines;
    std::map<std::string, std::pair<std::string, std::string>> imports;   // {a slot's label: (module, name or #ordinal)}
};
// The rounds are made in `work`.
Listing listing(const std::filesystem::path& program, const std::filesystem::path& work);

struct Result {
    std::filesystem::path source;
    std::optional<std::filesystem::path> image;   // the file built
    bool same = false;                            // it is the original
    std::size_t rounds = 0;
    std::size_t raw = 0;                          // instructions written as bytes
    std::string log;
    std::size_t instructions = 0;
    std::map<std::string, Va> imports;            // the label of each slot of the import address table -> where it is
    std::optional<flat_rounds::MasmFile> masm;    // with Options::dialect MASM

    flat_rounds::FlatReport report() const;
};

// Write `program` as <outdir>/<name>.asm (name: its file name in lower case), assembled with NASM, rounds until nothing differs.
// NotFoundError when there is no assembler; FormatError for a program that is not a PE file; ToolError when NASM rejects what is not the
// writer's to blame.
Result reconstruct(const std::filesystem::path& program, const std::filesystem::path& outdir, const Options& options);

// What the command `pe-source <program> [--out DIR] [--stub SOURCE.ASM] [--keep-stub] [--dialect nasm|masm]` needs of its surroundings.
struct Environment {
    std::filesystem::path state;     // the default out folder is <state>/pe_source/<program name>
    FindStub find_stub;
};
// The command line without the command's name; `say` takes every line printed. -> the exit code (2: no program named).
int command(std::span<const std::string> args, const Environment& env, const std::function<void(std::string_view)>& say);

// The command's usage text.
std::string_view usage();

}  // namespace cb::source::pe_writer

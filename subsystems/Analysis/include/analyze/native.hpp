// analyze/native.hpp -- a module as the analyses see it: its bytes at their addresses, its functions decoded by
// following their code, the starts it gives away, and what is held at a call.
//
// One address space per module, whatever its format: spans of bytes, function starts and their limits, the
// addresses standing for imports, and where the file says the loader writes an address. A function is decoded with
// Capstone by following its code from the start -- fall through, direct branches, recognised jump tables, never
// past the next function -- so bytes nothing reaches (tables and padding inside the code) are not read as
// instructions and produce no false references. discover() adds the starts the module gives away.
//
// This is the engine that used to be cbanalyze.dll's `image.cc`. The analyses (call_graph, strings, resources, and
// the conventions and globals passes that follow) work on an `Image` directly: there is no handle, no JSON between
// them and no copy of the module. Building an Image from a PE, NE or LE file is the job of analyze/image.hpp (it
// fills an ImageSpec from the format readers); this header knows nothing of file formats.
//
// An Image is not thread-safe: functions are decoded lazily and remembered, so even reading one may change it.
// Give each worker its own Image, or decode everything (`for (Va f : image.functions()) image.function(f)`) first.
//
// Addresses are `Va`, a signed 64-bit integer, on purpose: they are computed from signed displacements and
// compared across the two layouts (a flat 32-bit address, or a 16-bit segment's `selector << 16 | offset`), and the
// analyses' arithmetic must not wrap.
#pragma once

#include <concepts>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/bytes.hpp"

namespace cb::analyze {

using Va = std::int64_t;

enum class ImageKind { Pe, Ne, Le };

// The name of a register or an instruction. There are a few hundred of them and millions of uses in a large program: each name is kept once,
// and a use is a pointer to it. Reads as a string.
class Word {
public:
    Word() = default;
    explicit Word(std::string_view text);
    Word& operator=(std::string_view text) { return *this = Word(text); }

    const std::string& str() const { return *text_; }
    operator const std::string&() const { return *text_; }
    operator std::string_view() const { return *text_; }
    bool empty() const { return text_->empty(); }
    std::size_t size() const { return text_->size(); }
    char operator[](std::size_t i) const { return (*text_)[i]; }
    bool starts_with(std::string_view s) const { return text_->starts_with(s); }
    bool ends_with(std::string_view s) const { return text_->ends_with(s); }

    friend bool operator==(const Word& a, const Word& b) { return a.text_ == b.text_; }
    template <class S>
        requires(!std::same_as<S, Word> && std::convertible_to<const S&, std::string_view>)
    friend bool operator==(const Word& a, const S& b) {
        return std::string_view(*a.text_) == std::string_view(b);
    }

private:
    static const std::string kEmpty;
    const std::string* text_ = &kEmpty;
};

// A set of register names, sorted: a pointer to the one such set there is, as a Word is.
class RegisterSet {
public:
    RegisterSet() = default;
    explicit RegisterSet(const std::set<std::string>& names);

    bool contains(const std::string& name) const { return names_->contains(name); }
    bool empty() const { return names_->empty(); }
    std::size_t size() const { return names_->size(); }
    auto begin() const { return names_->begin(); }
    auto end() const { return names_->end(); }
    void clear() { names_ = &kNone; }
    friend bool operator==(const RegisterSet& a, const RegisterSet& b) { return a.names_ == b.names_; }

private:
    static const std::set<std::string> kNone;
    const std::set<std::string>* names_ = &kNone;
};

// An operand: a register, an immediate (masked to its size) or a memory reference.
struct Operand {
    enum class Kind { Register, Immediate, Memory };
    Kind kind = Kind::Register;
    Word reg;                             // Register: its name
    Word base, index, seg;                // Memory: empty means none
    Va value = 0;                         // Immediate: the value; Memory: the displacement (the address when no base)
    int scale = 0;
    int size = 0;                         // bytes
};

enum class Flow { None, Call, Jump, CondJump, Return };

struct Instruction {
    Va addr = 0;
    int size = 0;
    Word mnemonic;
    std::string text;                     // mnemonic and operands as Capstone prints them
    std::vector<Operand> operands;
    RegisterSet reads, writes;            // whole registers (al and ax are eax)
    Flow flow = Flow::None;
    std::optional<Va> target;             // the address a direct call or branch goes to
};

// A `jmp [table + reg*N]` the decoder understood.
struct JumpTable {
    Va site = 0;                          // the jump
    Va table = 0;                         // where the table is
    Va low = 0;                           // what is subtracted from the selector before it indexes the table
    std::vector<Va> targets;
    std::string selector;                 // what the selector is, as a register or an operand text
    std::optional<Va> default_target;     // where a selector past the table goes
    std::optional<std::vector<std::uint8_t>> index_bytes;   // a byte table that maps the selector to a target
    bool bounded = false;                 // is the number of entries known from a bound check?
};

struct Function {
    Va start = 0;
    Va limit = 0;                         // where the next function starts (the bytes it may run to)
    Va end = 0;                           // the end of the last instruction reached
    std::vector<Instruction> insns;       // in address order
    std::vector<JumpTable> tables;
};

struct Span {
    Va va = 0;
    Bytes data;
    bool executable = false;
    bool writable = false;
    Va initialised = 0;                   // how much of `data` the file holds a value for (the rest is reserved memory)
    std::string name;                     // the section's name (".rsrc", ...), as the file gives it
};

// Where the file says the loader writes an address, and what kind of address.
enum class PointerKind { Abs32, Far, Selector, Offset, Byte };
struct Pointer {
    PointerKind kind = PointerKind::Byte;
    std::optional<Va> target;
};

// Everything an Image is made from.
struct ImageSpec {
    ImageKind kind = ImageKind::Pe;
    int bits = 32;                        // 32 or 16
    bool flat = false;                    // one flat address space run in user mode (PE)
    std::vector<Span> spans;
    std::vector<std::pair<Va, Va>> functions;               // (start, limit) of each known function
    std::unordered_map<Va, std::string> function_names;     // by start; may be partial
    std::unordered_map<Va, std::string> imports;            // the address standing for an import -> "MODULE!name"
    bool has_pointers = false;            // does the file say where addresses are? (a 32-bit module with relocations)
    std::vector<std::pair<Va, Pointer>> pointers;           // in the file's order
    Va data_segment = 0;                  // 16-bit: the automatic data segment's address
    std::vector<Va> roots;                // where execution can enter from outside
};

class Image {
public:
    explicit Image(ImageSpec spec);
    Image(Image&&) noexcept;
    Image& operator=(Image&&) noexcept;
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;
    ~Image();

    ImageKind kind() const { return kind_; }
    int bits() const { return bits_; }
    bool flat() const { return flat_; }
    Va data_segment() const { return data_segment_; }
    const std::vector<Span>& spans() const { return spans_; }
    const std::vector<Va>& roots() const { return roots_; }
    bool has_pointers() const { return has_pointers_; }
    const std::vector<std::pair<Va, Pointer>>& pointer_list() const { return pointer_list_; }
    const Pointer* pointer_at(Va va) const;

    // ---- the bytes ----
    // The span holding `va`, or nullptr.
    const Span* span(Va va) const;
    // Up to `n` bytes at `va` (fewer at the end of the span, none outside).
    Bytes read(Va va, std::int64_t n) const;
    std::optional<std::uint32_t> u16(Va va) const;
    std::optional<std::uint32_t> u32(Va va) const;
    bool is_code(Va va) const;
    // In the module, and not at an address standing for an import.
    bool is_data(Va va) const;

    // ---- functions and names ----
    const std::vector<Va>& functions() const { return functions_; }     // sorted
    bool is_function(Va va) const { return limits_.contains(va); }
    Va function_limit(Va start) const;
    // The start of the function whose bytes hold `va`.
    std::optional<Va> owner(Va va) const;
    bool is_import(Va va) const { return imports_.contains(va); }
    // Every import by the address that stands for it, "MODULE!name" (looked up, or collected into a set: its order is not one).
    const std::unordered_map<Va, std::string>& imports() const { return imports_; }
    const std::string& import_name(Va va) const;                        // "" if none
    const std::string& function_name(Va va) const;                      // "" if none
    void set_function_name(Va va, std::string name);
    // A name for an address: the function, the import, or the address in hex.
    std::string label(Va va) const;
    // Function starts found by discover(), in the order they were found.
    const std::vector<Va>& discovered() const { return discovered_order_; }
    bool was_discovered(Va va) const { return discovered_set_.contains(va); }

    // ---- instructions ----
    // The decoded function starting at `start` (decoded once). `start` should be a function start.
    const Function& function(Va start);
    // Up to `n` instructions read straight on from `va` (no branch followed; not a function).
    Function linear(Va va, int n);
    // The decoded instruction whose bytes hold `va`, or nullptr when no function reaches it.
    const Instruction* covering(Va va);
    // Add the function starts the module gives away beyond those it was made with:
    //   * the target of a direct call made by code reached from a known start (a function called from one place
    //     only is not among the scanned ones);
    //   * an address the file marks as an address (a relocation) that points at code no known function reaches: a
    //     virtual function, a callback, a handler handed to the system.
    // Both repeat until nothing new turns up. Every function is decoded on the way. Returns the starts added, in
    // the order found; they have no name until the caller gives one (set_function_name).
    std::vector<Va> discover();
    // Each C++ function with an exception frame goes up to the next start that is no part of it (discover() does this at its end).
    void span_cxx_functions();
    // The same of each C function with a `__try`.
    void span_try_functions();

private:
    struct Decoder;
    std::unique_ptr<Function> decode(Va start);
    bool jump_table(const Function& fn, const Instruction& ins, const std::map<Va, Instruction>& seen, JumpTable& out);
    std::set<Va> held_code_addresses();
    bool looks_like_code(Va va, int most = 48);
    bool reads_as_code(Va va, int most);   // (looks_like_code, worked out)

    ImageKind kind_;
    int bits_;
    bool flat_;
    bool has_pointers_;
    Va data_segment_;
    std::vector<Span> spans_;                                   // sorted by address
    std::vector<Va> span_starts_;
    std::vector<Va> functions_;
    std::unordered_map<Va, Va> limits_;
    std::unordered_map<Va, std::string> function_names_;
    std::unordered_map<Va, std::string> imports_;
    std::vector<std::pair<Va, Pointer>> pointer_list_;
    std::unordered_map<Va, Pointer> pointers_;
    std::vector<Va> roots_;
    std::vector<Va> discovered_order_;
    std::unordered_set<Va> discovered_set_;
    std::map<std::pair<Va, int>, bool> code_looks_;   // what looks_like_code has said
    std::map<Va, std::unique_ptr<Function>> decoded_;
    std::unique_ptr<Decoder> decoder_;
};

// ---- what a function holds at a call ---------------------------------------------------------------------------

// The whole register a register name is part of: al, ax -> eax.
std::string_view family(std::string_view reg);

// An argument as the instructions before a call give it.
struct Argument {
    enum class Kind { Register, Immediate, Memory, LoadAddress, CallResult };
    Kind kind = Kind::Immediate;
    std::string reg;                      // Register
    Va value = 0;                         // Immediate: the value; Memory: the displacement
    std::optional<Va> call_target;        // CallResult: what the call went to, or the slot it called through
};

// What `reg` holds just before function.insns[i], looking back through straight-line code (at most `depth`
// instructions); nothing if it cannot tell.
std::optional<Argument> definition(const Function& fn, int i, std::string_view reg, int depth = 14);

// What `definition` found, with the operand in full (a memory operand keeps its base, index and scale, which an
// Argument does not): `kind` says what the register holds, `operand` is what it was loaded from for Register,
// Immediate and Memory (a zeroing `xor` is an Immediate of 0), `call_target` the callee of a CallResult.
struct Definition {
    Argument::Kind kind = Argument::Kind::Immediate;
    Operand operand;
    std::optional<Va> call_target;
};
std::optional<Definition> definition_operand(const Function& fn, int i, std::string_view reg, int depth = 14);

// The operands of the `n` pushes before function.insns[i], nearest first (a pushed register is replaced by what it
// holds, when that can be told).
std::vector<Argument> arguments(const Function& fn, int i, std::size_t n);

}  // namespace cb::analyze

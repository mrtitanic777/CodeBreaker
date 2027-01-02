// decompile/describe.hpp -- take an executable apart and describe it to the decompiler.
//
//     describe32(module, image, functions, outdir, knowledge, ppc)   a PE module (x86 or PowerPC)
//     describe16(module, outdir, knowledge)                          a 16-bit Windows module (NE)
//     describe_le(module, name, outdir, knowledge)                   a virtual device driver (LE)
//     describe_dos(program, outdir)                                  a real-mode program (MZ, .COM, driver, IO.SYS)
//     describe_nes(rom, functions, outdir)                           a NES cartridge
//
// A description says which processor, where the file's bytes sit in memory, and the facts read from the binary
// rather than guessed: every function's start and name, how it returns (far or near, how many bytes of arguments it
// removes), and every import with the same for it. It is written as the text file the native decompiler reads: one
// fact to a line, tab separated (F a function, X/I an import, O a call's convention, J a switch table, R a return that
// is a jump, `bytes` where the file's bytes sit, `reg`, `arch`). A 16-bit module is a set of segments the loader
// places: each segment gets a selector (segment 1 -> 0x1000, then every 8) and so an address (selector * 0x10000).
//
// What a description asks of the rest of CodeBreaker -- the symbol tables (what an API removes from the stack, what a
// number imported by ordinal is called), the calling-convention analysis of a PE image -- it asks through `Knowledge`,
// so this module reads nothing but the binary it is given; `NoKnowledge` answers nothing (a test, or a module whose
// imports are not wanted). The switches that were environment variables are the fields of `Policy`.
//
// 16-bit instructions are decoded by Capstone (platforms): `Code16` is one segment's bytes with each instruction
// decoded once, since finding functions, their returns and the stubs in front of them walks the same bytes again and
// again. A Code16 and a description that holds them belong to one thread.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

#include "analyze/dos_functions.hpp"
#include "core/bytes.hpp"
#include "core/core16_types.hpp"
#include "formats/dos.hpp"
#include "formats/le.hpp"
#include "formats/ne.hpp"
#include "formats/nes.hpp"
#include "formats/pe.hpp"

namespace cb::symbols::prototypes {
struct Prototype;
}

namespace cb::decompile::describe {

using core16::FunctionNotes;
using core16::SegOff;
// The address spaces (selectors, imports, LE objects) are core16's (core/core16_types.hpp); the decompiler lays modules out by them.
using core16::Va;
using core16::kFirstSelector, core16::kExternSelector, core16::kImportSelector, core16::kLeBase, core16::kLeStride, core16::kLeSlots;
using core16::selector, core16::address, core16::le_address, core16::where;

// the decompiler's language id of each kind (what the platform table calls its cpu)
inline constexpr std::string_view kArchNe = "x86:LE:16:Protected Mode:default";
inline constexpr std::string_view kArchLe = "x86:LE:32:default:windows";
inline constexpr std::string_view kArchDos = "x86:LE:16:Real Mode:default";
inline constexpr std::string_view kArchNes = "6502:LE:16:NES:default";

// The decompiler's language for a PE image of this machine type, or nullopt.
std::optional<std::string_view> language_of_machine(std::uint16_t machine);


// How the Windows headers declare an API function: its result type and its parameters (type, name) as written there; `...` ends
// a function that takes more.
struct Declared {
    std::string returns;
    std::vector<std::pair<std::string, std::string>> parameters;
    bool varargs = false;
};

// A header's declaration as a Declared (nullopt for none).
std::optional<Declared> declared_of(const symbols::prototypes::Prototype* prototype);

// Whether a 16-bit Windows function declared to return `type` returns four bytes, DX:AX: a long, a far pointer, a procedure's address.
bool returns_long16(std::string_view type);

// --- what a description asks of the rest of CodeBreaker -------------------------------------------------------------
class Knowledge {
public:
    virtual ~Knowledge() = default;
    // How the Windows SDK's headers declare `name` for 64-bit code; nullopt when none does. (A 64-bit module's imports are typed from it.)
    virtual std::optional<Declared> declared(std::string_view name) { (void)name; return std::nullopt; }
    // How the 16-bit SDK's headers declare `name` as a Pascal (WINAPI) function; nullopt for none (or one of another convention). A 16-bit
    // module's calls of its imports are written in that order (calls16).
    virtual std::optional<Declared> declared16(std::string_view name) { (void)name; return std::nullopt; }
    // The type an export of a 16-bit module returns, as the SDK declares it ("" for none). `name` as the module's table has it: in capitals, mostly.
    virtual std::string export_returns16(std::string_view name) { (void)name; return {}; }
    // The SDK's name for `value` passed as parameter `index` (of `count`) of the Windows function `function`: one constant or an OR of them
    // ("GMEM_SHARE | GMEM_ZEROINIT"); nullopt for a parameter whose values the SDK does not name, or a value it has no name for.
    virtual std::optional<std::string> constant16(std::string_view function, std::size_t index, std::size_t count, std::int64_t value) {
        (void)function; (void)index; (void)count; (void)value;
        return std::nullopt;
    }
    // The value of one of the SDK's constants.
    virtual std::optional<std::uint32_t> constant_value(std::string_view name) { (void)name; return std::nullopt; }
    // The SDK's name for `value` returned by `function` (a module's own export, by its name), where its header names the function's
    // results (lzexpand.h's LZERROR_); nullopt for none.
    virtual std::optional<std::string> result_constant16(std::string_view function, std::int64_t value) {
        (void)function; (void)value;
        return std::nullopt;
    }
    // Bytes of arguments a Win16 API removes (read from the module that exports it); nullopt when not known.
    virtual std::optional<std::int64_t> win16_argument_bytes(std::string_view api) { (void)api; return std::nullopt; }
    // The same for a Win32 export (by name, or "#n" for a number) of the module with this stem ("KERNEL32").
    virtual std::optional<std::int64_t> win32_argument_bytes(std::string_view module_stem, std::string_view api) {
        (void)module_stem; (void)api;
        return std::nullopt;
    }
    // Bytes of arguments a function's declaration in the SDK headers gives.
    virtual std::optional<std::int64_t> declared_argument_bytes(std::string_view name) { (void)name; return std::nullopt; }
    // The name an export of `module` has by its number in that module's own tables (the corpus's copy of it, the shipped ones),
    // spelled as the headers spell it -- for naming what a 16-bit module's code does with it (import_names16). By default import_name.
    virtual std::optional<std::string> export_name(std::string_view module, std::uint32_t ordinal) { return import_name(module, ordinal); }
    // The C name an export of `module` has by its number, when it has one.
    virtual std::optional<std::string> import_name(std::string_view module, std::uint32_t ordinal) {
        (void)module; (void)ordinal;
        return std::nullopt;
    }
    // The label of a virtual device's service (the real name, else a placeholder).
    virtual std::string driver_service_label(std::uint32_t device, std::uint32_t service);
    // The names a PE module imports (what its own functions' names must not take).
    virtual std::set<std::string> imported_names(const std::filesystem::path& module) { (void)module; return {}; }
    // What the calling-convention analysis says of the functions of a PE module, by address.
    struct Conventions {
        std::set<Va> thiscall, fastcall;
        std::map<Va, std::int64_t> floats;   // functions that return a float (4) or double (8) on the x87 stack (ST0), not in EAX
        std::set<Va> results_read;           // functions whose result in EAX a caller reads, or gives back in its turn to one that does
        std::set<Va> results_kept;           // those, and the functions no caller is known of (an export, a method, a callback): the result their code leaves is given back
        std::set<Va> wide;                   // functions that give back 64 bits, in EDX and EAX
        std::set<Va> keeps_eax;              // functions after which EAX is what it was before: their callers go on with it (conventions::keep_eax)
        std::set<Va> no_result;              // functions whose result nothing reads and whose code shows none (analyze::conventions::give_nothing): `void`
        std::map<Va, std::int64_t> cdecl_args;   // a function its callers clean up after: the 4-byte arguments its own code reads
        std::set<Va> word_results;               // those of them that widen a byte to the two bytes they return (`movzx ax, byte [ecx] / ret`)
        std::map<Va, std::vector<std::string>> any_value;   // the registers a function reads as it was entered with them, where any value does
        std::map<Va, std::vector<std::string>> registers;   // a function that takes arguments in registers no convention names (eax, edi, ...)
        struct PointerCall {
            std::int64_t bytes = 0;        // its arguments (-1: nothing says how many)
            bool caller_removes = false;   // (a C function's)
            bool object = false;           // something is handed over in ECX too
            Va function = 0;               // the function that calls
            bool guessed = false;          // nothing checked the count
            bool method = false;           // what is in ECX is the object the call's table is of
            int registers = 0;             // the arguments that are surely in registers: 1, in ECX; 2, in ECX and EDX
            std::int64_t field = -1;       // where in what a register points at the pointer is; -1: somewhere else
        };
        std::map<Va, PointerCall> pointer_calls;   // the calls through a pointer whose arguments the stack gives (analyze/pointer_calls.hpp), by address
        // The direct calls that say their own count (pointer_calls::counted_calls), of a C function whose count its own code does not say (one with `...`).
        struct CountedCall { std::int64_t bytes = 0; Va function = 0; };
        std::map<Va, CountedCall> counted_calls;
        // The jumps through a table that no code before them checks the number of, and where the table's places lead: as many as lie in the function.
        std::map<Va, std::vector<Va>> unchecked_tables;
        std::set<Va> hand_on;                      // the functions that hand their call on, each call with its own count of arguments (pointer_calls::hands_on)
        // The functions whose calls through a pointer are of C functions, which leave their arguments to the caller: as far as they say. One without arguments says
        // nothing, nor does one nobody could count or check (the last calls of DEBMP's CHUpdateParagraphFunctions get their arguments before a branch).
        std::set<Va> callers_of_c_pointers() const {
            std::set<Va> some, others;
            for (const auto& [site, call] : pointer_calls) {
                if (call.object) others.insert(call.function);
                else if (call.caller_removes) some.insert(call.function);
                else if (call.bytes > 0 && !call.guessed) others.insert(call.function);
            }
            std::erase_if(some, [&](Va f) { return others.contains(f); });
            return some;
        }
        // And of a function that calls both kinds, the fields its C functions are called from: VSDRW's VwStreamRead calls its own __stdcall `getit` and the viewer's
        // callbacks, which lie at fixed places of one structure.
        std::map<Va, std::set<std::int64_t>> fields_of_c_pointers() const {
            const std::set<Va> all = callers_of_c_pointers();
            std::map<Va, std::set<std::int64_t>> out, others;
            for (const auto& [site, call] : pointer_calls) {
                if (call.field < 0 || all.contains(call.function)) continue;
                if (!call.object && call.caller_removes) out[call.function].insert(call.field);
                else if (call.object || (call.bytes > 0 && !call.guessed)) others[call.function].insert(call.field);
            }
            for (auto& [function, fields] : out)
                if (const auto o = others.find(function); o != others.end()) std::erase_if(fields, [&](std::int64_t f) { return o->second.contains(f); });
            std::erase_if(out, [](const auto& entry) { return entry.second.empty(); });
            return out;
        }
        std::map<Va, std::int64_t> slot_args;   // every function: how many 4-byte argument slots its code reads (no guess about `...`)
    };
    virtual Conventions conventions(const std::filesystem::path& module) { (void)module; return {}; }
    // Bytes of arguments the function at `rva` of a PE module removes (read from its returns); nullopt when not found.
    virtual std::optional<std::int64_t> pe_function_pop(const std::filesystem::path& module, std::uint32_t rva) {
        (void)module; (void)rva;
        return std::nullopt;
    }
    // Readable names for the module's C++ methods, by address: a virtual table's slot function is <Class>__vf_<slot>
    // (analyze::classes). Empty by default; where a module's virtual tables are found, its methods are named so over sub_<address>.
    virtual std::map<Va, std::string> class_method_names(const std::filesystem::path& module) { (void)module; return {}; }
    // The names the namer recovers for a module's functions that nothing in the module itself names -- an accepted proposal, a body named in
    // another module -- by address: a qualified C++ name (Sexy::Widget::Draw) or a C name. Empty by default.
    virtual std::map<Va, std::string> recovered_names(const std::filesystem::path& module) { (void)module; return {}; }
};
class NoKnowledge : public Knowledge {};

// The switches of the 16-bit describer (each was an environment variable; `from_environment` reads them).
struct Policy {
    bool caller_args = true;       // a call's arguments from the cleanup after it (CB_CALLER_ARGS=0 turns off)
    bool dx_unspecified = false;      // a callee whose callers read DX is four bytes when some way sets DX, the others unspecified (CB_DX_UNSPECIFIED=0 turns it off)
    bool dx_shared_bodies = false;   // DxReturns follows jumps into other functions' code and calls that never write DX (CB_DX_SHARED=0 turns it off)
    bool caller_results = false;   // a callee's four-byte result from its callers' reads of DX (CB_CALLER_RESULTS=1)
    bool fastcall = true;          // _fastcall functions (CB_FASTCALL=0 turns off)
    bool inline_helpers = true;    // helpers that change their caller's registers become part of it (CB_INLINE_HELPERS=0)
    bool call_overrides = true;    // `O` lines (CB_NO_CALL_OVERRIDES set turns off)
    static Policy from_environment();
};

// --- decoded 16-bit instructions ------------------------------------------------------------------------------------
enum class OperandKind : std::uint8_t { Invalid, Register, Immediate, Memory };   // Capstone's X86_OP_*

struct Operand {
    OperandKind kind = OperandKind::Invalid;
    std::uint32_t reg = 0;                         // Capstone's register ids
    std::int64_t imm = 0;
    std::uint32_t segment = 0, base = 0, index = 0;
    std::int64_t disp = 0;
    std::int32_t size = 0;                         // the operand's width in bytes
};

// One decoded instruction, as Capstone gives it: `mn` its mnemonic, `op_str` its operands as text (hex as 0x..), what
// registers it reads and writes (when Capstone can say), and which of the generic groups it is in.
struct Insn {
    std::int64_t address = 0;
    std::int64_t size = 0;
    std::string mn, op_str;
    Bytes bytes;
    std::vector<Operand> operands;
    std::vector<std::uint16_t> regs_read, regs_write;
    std::uint32_t groups = 0;                      // bit g set: in group g (kGroupJump ...)
    bool regs_ok = false;                          // regs_read/regs_write are known

    bool in_group(unsigned g) const { return (groups >> g) & 1u; }
    bool imm_first() const { return !operands.empty() && operands[0].kind == OperandKind::Immediate; }
    std::int64_t first_imm() const { return operands[0].imm; }
    std::int64_t first_size() const { return operands.empty() ? 0 : operands[0].size; }
    std::int64_t end() const { return address + size; }
};
// capstone's generic instruction groups
inline constexpr unsigned kGroupJump = 1, kGroupCall = 2, kGroupRet = 3, kGroupInt = 4, kGroupIret = 5;

// One segment's bytes with each instruction decoded once (the instruction at an offset, decoded as if 16 bytes
// followed it).
// The argument registers the function at `off` reads as they come in (Microsoft C's _fastcall), each with the bits it is seen to read:
// 0 not one, 0xFF its low byte -- a char argument is pushed whole and read as a byte, so a register only pushed counts as that --, 0xFFFF all.
struct RegisterArguments {
    std::uint16_t ax = 0, dx = 0, bx = 0;
    bool wide = false;   // one of them is read as its 32-bit register (WINOA386's 1:1F90: `or ebx, ebx`, a virtual machine's handle), which 16-bit C cannot hand over
    bool any() const { return ax != 0 || dx != 0 || bx != 0; }
};

class Code16 {
public:
    explicit Code16(Bytes bytes) : bytes_(std::move(bytes)) {}
    ByteView bytes() const { return bytes_; }
    std::int64_t size() const { return static_cast<std::int64_t>(bytes_.size()); }
    // The instruction at `at`, or null when none decodes there.
    const Insn* one(std::int64_t at) const;
    // code[a:b] decoded from `a`, clamping the range to the segment (count 0: to the end).
    std::vector<Insn> decode(std::int64_t a, std::int64_t b, bool detail, std::size_t count = 0) const;
    // What `make` says the function at `off` takes in registers, `depth` calls down: worked out once (each call of KRNL386 asked for its callee's anew,
    // a third of the time its description took).
    template <class Make>
    RegisterArguments registers_taken(std::int64_t off, int depth, Make&& make) const {
        const std::int64_t key = off * 8 + depth;
        if (const auto known = taken_.find(key); known != taken_.end()) return known->second;
        const RegisterArguments made = make();
        taken_.emplace(key, made);
        return made;
    }

private:
    std::vector<Insn> decode_kept(std::int64_t a, std::int64_t b, std::size_t count) const;

    Bytes bytes_;
    mutable std::unordered_map<std::int64_t, std::unique_ptr<Insn>> seen_;   // lookup only; null: not an instruction
    // The instructions decoded with their operands, and where each address's is in them (its place and one; 0: not decoded yet). Every fact read of a
    // function asks for its code anew: that was half of what describing a 16-bit program took.
    mutable std::vector<Insn> kept_;
    mutable std::vector<std::uint32_t> place_;
    mutable std::unordered_map<std::int64_t, RegisterArguments> taken_;      // lookup only
};

// The instructions of `code` from address `at`, to the end (what Capstone decodes before the first byte it cannot).
std::vector<Insn> decode16(ByteView code, std::int64_t at, bool detail, std::size_t count = 0);
// A function's instructions, from `from` to `end`, with the tables its switches jump through left out. A table (`jmp word ptr cs:[bx + 0B54h]`) is stepped
// over, up to the first place it sends to; past other bytes that decode to nothing, the reading goes on at the next place a jump of the function lands.
// Read in a line, MODEM.CPL's CPLAPPLET ended in its table: the `mov dx, [bp-2]` before its return was never seen, its C returned a word of the long,
// and the Control Panel showed no Modems.
std::vector<Insn> function_code(const Code16& code, std::int64_t from, std::int64_t end, bool detail, std::set<std::int64_t>* cases = nullptr);   // (`cases`: the places its tables send to are added)
std::vector<Insn> function_code(ByteView code, std::int64_t from, std::int64_t end, bool detail);
// Capstone's name of a register id ("" when it has none).
std::string register_name16(std::uint32_t reg);

// --- what describes a module ----------------------------------------------------------------------------------------
// What is said of a module before it is decompiled. `lines` are the description itself; the file at `path` is written
// from them (`write`). The decompiler's notes of each function (decompiler.split_notes) are kept by function name.
struct Description {
    std::filesystem::path path;
    std::map<Va, std::string> names;               // {address: function name}
    std::vector<std::string> lines;
    std::map<std::string, FunctionNotes> notes;

    // The file the native decompiler reads, written from the lines (at `to`: there from now on).
    void write(const std::optional<std::filesystem::path>& to = std::nullopt);
    // The fields of each line of the given kinds (`F`, `O` ...), in order.
    std::vector<std::vector<std::string>> records(const std::vector<std::string_view>& kinds) const;
};

enum class Distance { Near, Far };
inline std::string_view distance_name(Distance d) { return d == Distance::Far ? "far" : "near"; }

// How a made-up selector or offset value stands for an import of a 16-bit module.
enum class SelectorUse { Segment, Offset };
struct SelectorImport {
    std::string symbol;
    SelectorUse use = SelectorUse::Segment;
};

// A 16-bit module (describe16).
struct CallsOf;   // what a module's own calls say of the functions they reach (describe_ne_facts.cpp)
struct NeDescription : Description {
    std::map<Va, SegOff> where_map;                      // {address: (segment, offset)}
    std::vector<std::string> imports;                    // import names by stand-in address order (kExternSelector:16*n)
    std::set<SegOff> far_called;                         // (seg, off) a far call reaches
    std::set<std::string> caller_cleaned;                // imports that leave their arguments to the caller (caller_cleaned_imports)
    std::map<std::string, std::string> import_names;     // symbol -> the import's real name
    std::set<std::string> long_undeclared;               // the imports with no SDK declaration whose callers read DX: four bytes returned
    std::set<Va> long_imports;                           // the imports that return four bytes, by the address calls of them have
    std::set<SegOff> declared_long;                      // the exports the SDK declares with a result of four bytes
    std::set<Va> unread;                                 // the functions whose DX no caller reads (results: 2, see unread_dx)
    std::map<std::string, Declared> import_declared;     // symbol -> how the 16-bit SDK declares it (Pascal functions only)
    // The SDK's name for a number an import is called with (Knowledge::constant16, by the import's symbol), and a constant's value.
    std::function<std::optional<std::string>(const std::string& symbol, std::size_t index, std::size_t count, std::int64_t value)> constant_of;
    std::function<std::optional<std::uint32_t>(std::string_view name)> constant_value;
    std::function<std::optional<std::string>(std::string_view function, std::int64_t value)> result_of;   // Knowledge::result_constant16
    bool library = false;                                // a DLL: it runs on its caller's stack, SS is not DS
    std::map<std::string, std::pair<std::string, std::string>> named_imports;   // the symbol of an import by name -> (module, name)
    std::map<Va, SelectorImport> selector_imports;       // made-up value -> (import symbol, "segment" | "offset")
    std::map<std::int64_t, std::int64_t> code;           // segment -> bytes of code
    std::map<std::int64_t, Bytes> images;                // segment -> its bytes, relocated
    std::int64_t data_segment = 0;
    std::map<std::int64_t, Bytes> segment_bytes;         // segment -> the bytes as the loader has them (stored, then zeros)
    std::map<Va, std::int64_t> results;                  // address -> bytes it returns (results())
    std::set<Va> inlined;                                // helpers made part of their callers (addresses)
    Policy policy;

    // Is `va` in one of the described module's code segments?
    bool inside(Va va) const;
    // The decoded segment of the loader's bytes / of the relocated image (kept for the life of the description).
    Code16& loaded(std::int64_t seg) const;
    Code16& relocated(std::int64_t seg) const;
    // The instructions read so far are let go (those asked for again are read again). No reference from `loaded` or `relocated` may be held.
    void forget_instructions() const { loaded_.clear(), relocated_.clear(); }
    // What the module's direct calls say of the functions they reach: read from its code once, and again when it has more functions.
    const CallsOf& calls_of() const;

private:
    mutable std::map<std::int64_t, std::unique_ptr<Code16>> loaded_, relocated_;
    mutable std::shared_ptr<const CallsOf> calls_of_;
};

// A virtual device driver (describe_le).
struct LeDescription : Description {
    std::map<std::int64_t, std::pair<Va, std::int64_t>> spans;   // object -> (address, length)
    std::string device;                                          // the driver's device name
    std::string unrelocated;                                     // why the fix-ups were not applied (a damaged table); empty when they were
};

// A real-mode program (describe_dos).
struct DosDescription : Description {
    std::map<std::int64_t, std::pair<Va, std::int64_t>> spans;   // part number -> (address, length)
    Bytes image;                                                 // the program's bytes as they sit in memory
    std::int64_t base = 0;                                       // its linear base
    formats::dos::Program program;
    std::shared_ptr<const analyze::dos_functions::Analysis> analysis;
    std::map<std::string, std::vector<analyze::dos_functions::Interrupt>> interrupts;   // function name -> its interrupt calls
    std::map<Va, char> flag_results;   // the functions that answer in a flag: 'c' the carry, 'z' the zero flag, 'a' a flag beside AX or both
};

// --- PE (and PowerPC) -----------------------------------------------------------------------------------------------
// What a PowerPC image says about itself (formats/powerpc_image): where its bytes sit, which stubs are imports, which
// register save/restore runs are part of their callers, and what run-time type information names.
struct PowerPcFacts {
    struct Span {
        Va va = 0;
        std::uint64_t file_offset = 0, length = 0;
    };
    std::vector<Span> spans;
    std::map<Va, std::string> imports, inlined, names;
};

// An import by number as it is called, and the bytes of arguments it removes.
struct NumberedImport {
    std::string module;
    std::int64_t number = 0;
    std::optional<std::int64_t> pop;
};

struct PeDescription {
    std::filesystem::path path;                           // the description file
    std::map<Va, std::string> names;                      // {va: name}
    std::set<std::string> in_ecx;                         // names of its functions that take an argument in ECX
    std::map<std::string, NumberedImport> by_number;      // the C name an import by number is called by
    // The bytes of arguments removed by each import whose C name is not its own (C++'s `?_set_new_handler@@YAP6AHI@ZP6AHI@Z@Z`), by the C name.
    std::map<std::string, std::int64_t> renamed;
    std::vector<std::string> placed;                      // each import's C name, in the order of their made-up addresses (kImportPlaces)
    std::map<std::string, std::string> stubs;             // a function that is only `jmp [import]` -> the import's C name
};

// Where the decompiler has the imports of a module: the first of these addresses, and how far apart (session.cc, kExternBase; PrintC::importStride). A variable may be
// long: HalDispatchTable, sixteen bytes on, was KeInitializeEvent, and the hardware layers of Windows NT 4 wrote their functions over it.
inline constexpr Va kImportPlaces = 0xE3A50000, kImportStride = 0x1000;

// {va: name}: an export's own name, else sub_<rva>. A name also used by an import of this module stays with the import
// (the call has to bind to it).
std::map<Va, std::string> function_names(const formats::pe::Image& image, std::span<const Va> functions,
                                         const std::set<std::string>& imported);
// {address: linker name} for the functions a module exports under a name that is not a C name (a C++ decorated name).
std::map<Va, std::string> decorated_names(const formats::pe::Image& image);
// The `P` line's result and arguments (x64) for a function a decorated C++ name declares (`??2@YAPEAX_K@Z`: `8p	8u`), every type
// known; nullopt for a name that is not one or a type that is not known (a class by value).
std::optional<std::string> x64_prototype_of_decorated(std::string_view decorated);
std::map<Va, std::string> decorated_names(const formats::ne::Module& module);
// {symbol: name} for a 16-bit module's imports by number: the symbol the C text uses (`USER_91`) and the real name.
std::map<std::string, std::string> import_names16(const formats::ne::Module& module, Knowledge& knowledge);
// Whether a decorated C++ name says that the caller takes the arguments off the stack (`??3@YAXPAX@Z`: __cdecl).
bool caller_cleans(std::string_view name);
// Write the description of a PE module for the native program. `ppc` is given for a PowerPC image. UnsupportedError for a
// machine type with no language.
// `fold_pieces`: the pieces that clean up after a C++ exception are shown in the functions that call them, and not by themselves (for C++, whose
// compiler makes them again; C that is linked with the rest needs each).
PeDescription describe32(const std::filesystem::path& module, const formats::pe::Image& image, std::span<const Va> functions,
                         const std::filesystem::path& outdir, Knowledge& knowledge, const PowerPcFacts* ppc = nullptr, bool fold_pieces = false);

// --- NE: finding functions and how they return ---------------------------------------------------------------------
// Every function start that can be established, and whether it is far or near.
std::map<SegOff, Distance> find_functions(const formats::ne::Module& module);
// The module's segments as they are to be read: a code segment that holds nothing but texts (Microsoft's compiler puts constant texts there: NETDI's 54) is
// data, and its C names it as it does the other data segments.
std::vector<formats::ne::Segment> segments_read(const formats::ne::Module& module);
// The places in a code segment kept as near pointers in words of the data it calls through (`mov word [9A44h], 282h` ... `call word [9A44h]`): the word,
// and the function's offset in the segment.
std::set<std::pair<std::uint16_t, std::uint16_t>> near_pointer_targets(ByteView code);
// Entry sequences after an end that are not among `known`.
std::vector<SegOff> hidden_functions(const formats::ne::Module& module, const std::set<SegOff>& known);
// Offsets in one code segment where an entry sequence follows the end of code.
std::vector<std::int64_t> prologues_after_ends(const Code16& code);

struct Return {
    std::optional<Distance> kind;       // how it returns
    std::int64_t pops = -1;             // bytes of arguments removed; -1 when no return was met within the limit
};
// How the function at `off` returns, from its own nearest return instruction (`want` asks for one kind).
Return returns(const Code16& code, std::int64_t off, std::int64_t limit = 600, std::optional<Distance> want = std::nullopt);
// Windows 1.x's frame helper (USER's and GDI's FARFRAME): the places in a code segment that call it, each `call helper / db locals, arguments`
// at the start of a function. frame_helper_calls_as_enter writes each as what it does in the function -- `enter N, 0 / nop`, N the bytes the
// helper puts below BP (DS, the locals, SI, DI, the argument count and its own return) -- so the decompiler reads a frame, not the two bytes
// as an instruction. How the function returns (far, twice the second byte) is returns()'s.
std::vector<std::int64_t> frame_helper_calls(ByteView code);
// Is the code at `at` of a code segment Windows 1.x's frame helper itself (near or far)?
bool is_frame_helper(ByteView code, std::int64_t at);
void frame_helper_calls_as_enter(Bytes& code);
// Microsoft C's far stack probe (_aFchkstk), called with the size of a function's locals in AX: `pop bx / pop dx / inc ax / and al, FEh / sub ax, sp
// / jae / neg ax / ... / mov sp, ax / push dx / push bx / retf` -- it makes the room itself.
bool is_stack_probe(ByteView code, std::int64_t at);
// Is the function at `at` the setjmp of Microsoft C's 16-bit library, of any memory model? By its instructions: BP as it came in, DI, SI and SP
// are kept one behind the other through its argument.
bool is_setjmp(ByteView code, std::int64_t at);
// Each `mov ax, N / call far probe` of a code segment written as what it does, `sub sp, N / xor ax, ax / nop x 2` (`segment`: the bytes behind a selector;
// empty when there is none; AX holds a piece of the stack's address after it, no value of the program's). A decompiler that does not know that a callee moves SP lays every later push over the locals.
void stack_probe_calls_as_sub(Bytes& code, const std::function<ByteView(std::uint16_t)>& segment);
// The far call at `at`, one of KERNEL's DOS3Call, written as the `int 21h` it stands for, `nop`s behind it: the same service, which takes its arguments in
// the same registers and answers in them and in the carry. Read as a call it was one with no arguments, and what it gave back in BX, CX and the carry was
// whatever had been there: LZEXPAND's 11:0010 (the time of a file, AX = 5700h, BX its handle) stored its CX and DX from nothing. Anything but a far call stays.
void dos_call_as_interrupt(Bytes& code, std::int64_t at);
// Does the function at `off` start by calling Windows 1.x's far frame helper, the one with the Windows prologue (`mov ax, ds / nop`, then
// `inc bp / push bp / mov bp, sp / push ds / mov ds, ax`)? Read in the original's bytes (`images` has the call made `enter`). Such a
// function loads its module's DS as an export's prologue does: its C is `__export` (Windows 1.01 USER's GetFocus, called by MSDOS).
bool framed_by_windows_prologue(ByteView original, std::int64_t off);

// Is ins[k] a return that is a jump (the instructions straight before it push exactly what it takes off)?
bool jump_by_return(const std::vector<Insn>& ins, std::size_t k, const std::set<std::int64_t>& targets = {});
// The addresses of returns that are jumps, in every code segment.
std::vector<Va> return_jumps(const NeDescription& d);
// {(seg, off): "callee" | "caller"} -- who removes a function's arguments, as the original's own calls show.
enum class Remover { Callee, Caller };
std::map<SegOff, Remover> callers_say(const NeDescription& d);
// Bytes of arguments a thunk's caller has removed, for a thunk that puts more arguments under its return address and
// jumps on; nullopt when it is not such a thunk.
std::optional<std::int64_t> forwards(const NeDescription& d, std::int64_t seg, std::int64_t off, Distance kind);
// For `forwards` on a module that is not described whole: segment `seg`'s bytes (`d.segment_bytes`) with the far pointers the loader fills in, as
// `d.images` -- a thunk's far jump to another segment then goes where it goes (Win95 KEYBOARD's Inquire, `pop eax / pop ebx / push 1 / push ebx / push 0 /
// push eax / jmp far`), and one to another module is told from it.
void relocate_far_pointers(NeDescription& d, const formats::ne::Module& m, std::int64_t seg);
// The bytes of arguments a function of Windows takes by its published prototype, for the few whose code does not show it to `returns` and `forwards`.
std::optional<std::int64_t> published_arguments(std::string_view module, std::int64_t ordinal);
// A near entry to a far function of its own segment (`lea bx, [x] / jmp h`, h: `pop ax / push cs / push ax / jmp bx`).
bool enters_far(const Code16& code, std::int64_t off);
bool falls_into_far(const Code16& code, std::int64_t off);
// Bytes of arguments a function takes off the stack itself at its start, or nullopt.
std::optional<std::int64_t> popped_by_hand(const Code16& code, std::int64_t off, Distance kind);
// The bytes a far function puts under its return address at its start, for the code it shares with others (`mov cl, 0A0h / pop eax / push cx / push eax`):
// its return removes them, and no caller passed them.
std::int64_t pushed_under_return(const Code16& code, std::int64_t off);
// The bytes of arguments a function reads through BP, or nullopt when it keeps no such frame.
std::optional<std::int64_t> args_read(const Code16& code, std::int64_t start, std::int64_t end, Distance kind);
// Is this the prologue of a far function that Windows calls (exports, callbacks)?
bool windows_far_prologue(ByteView code, std::int64_t off);
// Whether the function at `off` begins with the three bytes Windows makes `mov ax, DGROUP` when it loads an exported function (`mov ax, ds / nop`,
// `push ds / pop ax / nop`).
bool loader_gives_data(ByteView code, std::int64_t off);

// What a function passes on of its result: another function's (a near call in its segment, or unknown for a call whose
// callee is not known), or a jump on into the middle of one.
struct PassOn {
    enum class Kind { Unknown, Near, Far, Into } kind = Kind::Unknown;   // (Far: `offset` is the call's own, what it goes to is in its fix-up)
    std::int64_t offset = 0;
};
// What a function returns, by its instructions: 0, 2 or 4 bytes. `passes` and `voided`, when given, are appended to.
std::int64_t result_bytes(const Code16& code, std::int64_t start, std::int64_t end, std::vector<PassOn>* passes = nullptr,
                          std::vector<std::int64_t>* voided = nullptr);
// Does a function return one byte: on every way to each of its returns AL is set alone, and what AH holds is no value of its own -- a call's
// leftover, or the prologue's? `byte_callee` says it of a function called near, by its offset, or far, by the call's own; its AL goes back as it came.
std::set<Va> byte_results(const NeDescription& d);   // (the module's, by `d.results`' words)
bool returns_byte(const Code16& code, std::int64_t start, std::int64_t end, const std::function<bool(const PassOn&)>& byte_callee);
// `J` lines: each switch jump through a table in its own code segment.
std::vector<std::string> jump_tables(const NeDescription& d);
// The imports that leave their arguments to the caller (C's variable arguments: USER's _wsprintf, SETUPX's message box): the module that
// exports one removes nothing (`removes`: the bytes it takes off, by its symbol), and a call to it here is followed by `add sp, n`.
std::set<std::string> caller_cleaned_imports(const NeDescription& d, const std::function<std::optional<std::int64_t>(const std::string&)>& removes);
// How many bytes of arguments an import takes off the stack, by its symbol; nothing where it is not known.
using ArgumentBytes = std::function<std::optional<std::int64_t>(const std::string& symbol)>;
// `O` lines: for each call through a pointer, the words the code pushed for it, those before a call made to compute the others too.
// (`unsized`: what each call to an import of a size not known says of it, by its symbol)
std::vector<std::string> call_overrides(const NeDescription& d, const ArgumentBytes& removes = {}, std::map<std::string, std::vector<std::int64_t>>* unsized = nullptr);
// Whether the `int 21h` at `ins[at]` asks for a DOS service that leaves DS and ES as they were: its number is put in AH just before, with no way in between
// (`joins`: the places jumped to).
bool dos_keeps_segments(const std::vector<Insn>& ins, std::size_t at, const std::set<std::int64_t>& joins);
// Whether the `int 31h` at `ins[at]` asks for a DPMI service that hands back nothing but AX and the carry: every other register is as it was. As above.
bool dpmi_keeps_registers(const std::vector<Insn>& ins, std::size_t at, const std::set<std::int64_t>& joins);
// {address: bytes it returns} for every function described.
std::map<Va, std::int64_t> results(const NeDescription& d);
// Of the functions described as returning four bytes, those whose DX nothing reads: only the module's own code reaches them, by direct calls, and on every
// way on from each of those DX is set again before it is read. `exported`: the places the module exports; `fixed`: {where a fix-up is: where it points}.
std::set<SegOff> unread_dx(const NeDescription& d, const std::set<SegOff>& exported, const std::map<SegOff, SegOff>& fixed);

// the bytes of arguments the caller takes off right after the call ins[j], or 0
std::int64_t caller_cleanup(const std::vector<Insn>& ins, std::size_t j);

// Does a function hand back a DX of its own -- on every way to each of its returns?
class DxReturns {
public:
    explicit DxReturns(const NeDescription& d);
    ~DxReturns();
    // any_way: DX set on at least one way (the others leave it unspecified) instead of on every way
    bool every_way(const SegOff& place, const std::set<SegOff>& four, bool any_way = false);

    struct Impl;   // (the decoded functions it keeps; defined in describe_ne_facts.cpp)

private:
    std::unique_ptr<Impl> impl_;
};

// The functions a call to which is followed, before anything else could set it, by a read of DX. `edges`, when given,
// has (caller, callee) added.
std::set<SegOff> callers_read_dx(const NeDescription& d, std::vector<std::pair<SegOff, SegOff>>* edges = nullptr, std::set<std::string>* imports = nullptr);
// Is the function at `off` a helper whose effect is on its caller's registers (a short straight run to a plain `ret`
// that leaves SI, DI or DS changed)?
bool register_helper(const Code16& code, std::int64_t off, std::optional<std::int64_t> end = std::nullopt);
// The `places` a call to which is followed, before anything sets it, by a read of AX.
std::set<SegOff> callers_read_ax(const NeDescription& d, const std::set<SegOff>& places);
RegisterArguments register_argument_bits(const Code16& code, std::int64_t off);
// The argument words (bit k: the k-th above the return address) of which the function at `off` reads the low byte only: a char's, whose upper half is
// whatever its caller's register held. 0 where that cannot be told: no BP frame, a jump through a table, a place in the arguments taken.
std::uint32_t byte_argument_words(const Code16& code, std::int64_t off, bool far);
// The argument words (counted so) that are the offset of a far pointer the function at `off` only ever writes one byte through: `les bx, [bp+8] / mov
// es:[bx], al`. 0 where that cannot be told.
std::uint32_t byte_written_words(const Code16& code, std::int64_t off, bool far);
// A function that asks a virtual device driver for one service: `enter 8, 0`, the service's number in a local, the driver's entry from `getter` (a function of
// its segment; 0 when there is none), and the entry called with the number in AX. The driver finds the arguments through its caller's BP. (SETUPX has 32, NETDI 15,
// SYSDETMG 12, in one form.)
struct DriverService {
    std::uint16_t number = 0;
    std::uint32_t getter = 0;
};
std::optional<DriverService> driver_service(ByteView segment, std::size_t off);
// The tables of near code pointers in the automatic data segment, which no relocation marks (a function's offset is a number to the linker): three
// words or more in a row that are where functions of one segment start, in a module that calls through such words, or two the code takes the address of.
struct NearCodeTables {
    std::map<std::uint32_t, SegOff> sites;   // where in the data -> the function it names
    std::set<SegOff> unsure;                 // functions in a run that names another segment's functions as well
};
NearCodeTables near_code_tables(const formats::ne::Module& module, const std::set<SegOff>& starts);
// The functions the code of their own segment gives by their offset as a number (`push 973Ah`, a routine to call for each object: GDI's 1:9710), and that
// nothing calls, jumps to, exports or has a fix-up of: that number is the only way to them. Not one whose number stands each time beside its segment's
// selector, as one far pointer's two halves (`push seg / push offset`, or both stored side by side): named_by_halves gives those.
std::set<SegOff> named_by_number(const formats::ne::Module& module, const std::set<SegOff>& starts);
// {a function: the functions of `starts` it names by an offset beside a segment's selector (`mov ax, 6642h / mov dx, seg 1`)}: a far pointer in two moves.
std::map<SegOff, std::set<SegOff>> named_by_halves(const formats::ne::Module& module, const std::set<SegOff>& starts);
// The places of its code where a module of Windows 95 takes a fault itself: KERNEL looks a faulting address up in the table the module exports as __GP
// (rows of a selector, two offsets and the place to go on at) before it ends the program.
struct FaultRange {
    std::uint32_t segment = 0, start = 0, end = 0, resume = 0;
    friend bool operator==(const FaultRange&, const FaultRange&) = default;
};
std::vector<FaultRange> fault_ranges(const formats::ne::Module& module);
// Whether it takes any.
bool register_arguments(const Code16& code, std::int64_t off);
// Whether the function at `off` is one of the C runtime's long shifts (DX:AX shifted CL places: _LSHL, _aNulshr).
bool long_shift(ByteView code, std::int64_t off);
// The description line for a function at `va`.
std::string model_line(const NeDescription& d, Va va, const std::string& name, Distance dflt = Distance::Near);

// --- the writers ----------------------------------------------------------------------------------------------------
// Write the description (and the relocated image it points at).
NeDescription describe16(const formats::ne::Module& module, const std::filesystem::path& outdir, Knowledge& knowledge,
                         const Policy& policy = {});
// Describe one LE image to the decompiler.
LeDescription describe_le(const formats::le::Module& module, std::string_view name, const std::filesystem::path& outdir,
                          Knowledge& knowledge);
// Describe a real-mode program to the decompiler.
std::map<Va, char> dos_flag_results(const formats::dos::Program& program, const analyze::dos_functions::Analysis& found);
DosDescription describe_dos(const formats::dos::Program& program, const std::filesystem::path& outdir);
// Write the description of a NES cartridge. `functions` are the function starts of its fixed address space
// (Rom::functions). -> the path of the description and {va: name}
struct NesDescription {
    std::filesystem::path path;
    std::map<Va, std::string> names;
};
NesDescription describe_nes(const formats::nes::Rom& rom, std::span<const std::uint32_t> functions,
                            const std::filesystem::path& outdir);

}  // namespace cb::decompile::describe

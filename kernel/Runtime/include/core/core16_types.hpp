// core/core16_types.hpp -- the records and the emulator interface shared by the modules of the "core16" cycle (analyze,
// build, decompile, emulate, engine lanes, source, symbols, verify), so that their headers do not include each other in a
// circle. Each of the records is made by one of them and read by the rest; what it is and who makes it is said at it.
//
// Addresses are 64-bit signed (`Va`), as in analyze: a 16-bit module's address is (selector << 16) + offset
// (decompile::describe lays it out so), and "(seg, off)" is `SegOff`.
//
// Nothing here has code: records, and the abstract `Uc` the emulators, the shadows and the lanes call the Unicorn engine
// through (the host supplies a subclass over the unicorn library; emulate/native_trace has its own, lower-level face of
// the same engine for the 32-bit recorder).
#pragma once

#include <compare>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "core/ordered_map.hpp"

namespace cb::translate::ir {
struct Node;   // a node of the typed L2 model (translate/ir.hpp)
}
namespace cb::translate::native_l2 {
struct Written;   // a function's tree as the C back end wrote it (translate/native_l2.hpp)
}

namespace cb::core16 {

using Va = std::int64_t;

// A real-mode or protected-mode address as its two halves.
struct SegOff {
    std::uint32_t seg = 0;
    std::uint32_t off = 0;
    friend constexpr auto operator<=>(const SegOff&, const SegOff&) = default;
};

// ---- the address spaces of a 16-bit (and LE) module, as the decompiler lays them out -----------------------------------
// Segment n stands at selector kFirstSelector + 8*(n-1); an address is (selector << 16) + offset. Imported functions stand at
// kExternSelector:16*n, an LE object n at kLeBase + (n-1)*kLeStride.
// An import used for its selector or its offset is a number that the program does not use itself, from kImportSelector on.
using Va = std::int64_t;
// (Numbers programs do not use for anything else: a number equal to a selector is written as the segment. They began at 1000h, and THREED.VBX's
// message 1008h was written as its data segment, COMMCTRL's flag 1000h as its code.)
inline constexpr Va kFirstSelector = 0x6803;
inline constexpr Va kExternSelector = 0xE000;
inline constexpr Va kImportSelector = 0xD000;
inline constexpr Va kLeBase = 0x1000000;
inline constexpr Va kLeStride = 0x1000000;
inline constexpr Va kLeSlots = 0x0F000000;     // one pointer per service called, read as that service

constexpr Va selector(Va seg) { return kFirstSelector + 8 * (seg - 1); }
constexpr Va address(Va seg, Va off) { return (selector(seg) << 16) + off; }
constexpr Va le_address(Va obj, Va off) { return kLeBase + (obj - 1) * kLeStride + off; }
// (segment, offset) of an address inside the module's segments.
constexpr SegOff where(Va va) {
    const Va s = (va >> 16) - kFirstSelector;
    const Va q = s / 8 - ((s % 8 != 0 && s < 0) ? 1 : 0);   // floor division
    return SegOff{static_cast<std::uint32_t>(q + 1), static_cast<std::uint32_t>(va & 0xFFFF)};
}

// ==== analyze: classes, structures ===================================================================================

// A C++ class found in a module: one row of analyze::classes::hierarchy(image), also what source::classes_writer makes
// for a PowerPC image (where `com`, `message_map` and `size` are not known).
struct ClassRecord {
    Va vtable = 0;                            // address of the table of virtual functions
    std::int64_t slots = 0;                   // how many virtual functions
    std::vector<Va> methods;                  // each slot's function address
    std::string name;                         // "class_<hex vtable>" when the binary does not state it
    std::vector<std::string> bases;
    std::vector<std::string> evidence;        // where each fact came from
    std::optional<Va> size;                   // the object's size
    std::optional<bool> size_exact;           // none: taken as exact
    std::vector<Va> installed_by;             // functions that install the table (constructors, destructors)
    bool com = false;                         // has the shape of a COM interface
    std::optional<Va> message_map;            // MFC message map address
};

// ==== decompile: what the native decompiler says of a function besides its C =========================================

// A structure the decompiler recovered from a variable's field accesses: its name, its bytes, and its fields in offset
// order (`type` is one word, a pointer's ending in `*`, or `^` for a 16-bit far pointer).
struct StructField {
    std::int64_t offset = 0;
    std::int64_t bytes = 0;
    std::string type;
};
struct StructNote {
    std::string name;
    std::int64_t bytes = 0;
    std::vector<StructField> fields;
};

// A global a function touches: its address, its width, and the width of what it points at.
struct GlobalNote {
    Va address = 0;
    std::int64_t bytes = 0;
    std::int64_t elem = 0;
};

// What the decompiler says of a function besides its C, and what the C back end adds when it writes the C from the
// document. The L2 document is a node of the typed model, owned by the arena of whoever decompiled (the notes do not own
// it); a pass that rewrites the tree in place is seen by every holder of the pointer.
struct FunctionNotes {
    std::vector<GlobalNote> globals;
    OrderedMap<std::string, std::int64_t> pointers;   // name -> bytes, in the order the decompiler wrote them (16-bit)
    std::vector<StructNote> structs;
    translate::ir::Node* l2 = nullptr;                // the function's L2 document; none: the decompiler wrote no document
    // The document exactly as the native program wrote it, kept when it holds an integer past 64 bits (a PowerPC constant
    // of 2^63 or more): the typed tree cannot, so everything that hands the document to the C back end uses this text.
    std::optional<std::string> l2_exact_json;
    bool placed = false;                              // the frame, shape and asm-block passes were applied to `l2`
    bool from_l2 = false;                             // the text handed on is the C back end's, written from `l2`
    // Why the C back end's text was not used although there was a document: its "bad value" / "missing" (a document it could
    // not read), kept with the printed C that stood in. Empty when the back end wrote the text, or declined by its own account.
    std::string l2_fallback;
    // The tree the C back end wrote the text from (`l2` after the module's passes on the document) and what it wrote otherwise than
    // the tree spells it: kept only when asked (CB_L2CC_MEASURE=1), for compiling the tree itself (docs/design/compiler-tools.md, "Compiling from L2").
    std::shared_ptr<const translate::native_l2::Written> written;
};

// ==== emulate: the Unicorn engine as the emulators, the shadows and the lanes use it ================================

// An engine's register ids are Unicorn's own (UC_X86_REG_*). Every method that fails in Unicorn throws EmulationError.
class Uc {
public:
    virtual ~Uc() = default;
    virtual void* handle() const = 0;                                      // the uc_engine
    virtual void mem_map(std::uint64_t address, std::uint64_t size) = 0;
    // `size` bytes of the caller's, kept where they are and alive for as long as the engine, read and run but not written by the code: false where the
    // binding has no such memory. `host`, `address` and `size` are whole pages.
    virtual bool mem_map_shared(std::uint64_t address, std::uint64_t size, const void* host) { (void)address, (void)size, (void)host; return false; }
    virtual void mem_unmap(std::uint64_t address, std::uint64_t size) = 0;
    virtual Bytes mem_read(std::uint64_t address, std::uint64_t size) = 0;
    virtual void mem_write(std::uint64_t address, ByteView data) = 0;
    virtual std::uint64_t reg_read(int reg) = 0;                           // an integer register
    virtual double reg_read_float(int reg) = 0;                            // ST0 (an x87 register)
    virtual void reg_write(int reg, std::uint64_t value) = 0;
    // GDTR / LDTR: written as the (selector, base, limit, flags) Unicorn takes
    struct Descriptor {
        std::uint32_t selector = 0, base = 0, limit = 0, flags = 0;
    };
    virtual void reg_write_descriptor(int reg, const Descriptor& value) = 0;
    // A saved machine state, restored with context_restore.
    struct Context {
        virtual ~Context() = default;
    };
    virtual std::unique_ptr<Context> context_save() = 0;
    virtual void context_restore(const Context& context) = 0;
    virtual void ctl_flush_tb() = 0;
    virtual void emu_start(std::uint64_t begin, std::uint64_t until, std::uint64_t timeout_us = 0, std::uint64_t count = 0) = 0;
    virtual void emu_stop() = 0;
    // A hook on every instruction in [begin, end]: called with the address and size.
    virtual void hook_add_code(std::function<void(Uc&, std::uint64_t address, std::uint32_t size)> callback, std::uint64_t begin,
                               std::uint64_t end) = 0;
    // Hooks on `in` (port, size -> the value read) and `out` (port, size, value).
    virtual void hook_add_insn_in(std::function<std::uint32_t(Uc&, std::uint32_t port, std::uint32_t size)> callback) = 0;
    virtual void hook_add_insn_out(std::function<void(Uc&, std::uint32_t port, std::uint32_t size, std::uint32_t value)> callback) = 0;
    // A hook on `syscall` (x64): called in its place, the run going on after it (a no-op where the binding has no such hook).
    virtual void hook_add_insn_syscall(std::function<void(Uc&)> callback) { (void)callback; }
    // Mapped pages the code may read and run and no longer write (a no-op where the binding has no such thing).
    virtual void mem_read_only(std::uint64_t address, std::uint64_t size) { (void)address, (void)size; }
    // A hook on a read or write (never a fetch) of an address where nothing is mapped: true when it has mapped something there, and the access is made
    // again; false leaves it the fault it was (a no-op where the binding has no such hook).
    virtual void hook_add_mem_unmapped(std::function<bool(Uc&, std::uint64_t address, std::uint32_t size)> callback) { (void)callback; }
    // The same reads, for less (a no-op where the binding is not one that can).
    virtual void speed_up() {}
};

}  // namespace cb::core16

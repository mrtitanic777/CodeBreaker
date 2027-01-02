// emulate/windows16.hpp -- run one function of a 16-bit Windows module (NE) in protected mode and record what it did.
//
//     Runner runner(Environment{.governor = &governor, .models = models, .argument_bytes = sizes});
//     ProbeOptions options;  options.function = Ordinal{7};  options.args = {1, 2};
//     Trace16 t = runner.probe("lzexpand.dll", options);
//     t.ending, t.ax, t.dx_ax, t.imports_hit, t.observed.path, t.observed.mem_writes ...
//     emulate::Run run = record(t);                      // the one run record the judge compares (emulate/run.hpp)
//
// The module's segments are laid out behind selectors of their own, each in a 64K window of one Unicorn engine, with their
// relocations applied; every import is a far address in a segment of landing places, so a call to Windows is seen, named, and
// returned from with the arguments it was given. The function is entered the way it is really called (far, or near with a
// return offset only), with its arguments pushed left to right (Pascal). Memory and the instruction stream are kept by the
// 16-bit recorder (emulate/native_win16); the events it hands up -- an import entered, a callee that is not run, an interrupt
// -- are this module's. What a run did is judged in verify/lanes/win16.
//
// `trace` runs the function under an environment the caller models call by call (the `import_stub`); `probe` runs it under the
// controlled Win16 environment (`default_stub`: the knowledge base's stand-ins, a far heap whose blocks are real selectors).
//
// What is kept between runs: the module, parsed and fixed up once (each run after the first writes the fixed-up segments as they
// were; walking every fix-up chain again was most of a run's setup), the pattern a data segment's tail is filled with, and where
// the recorded system's `retf n` removes its arguments. All of it is guarded: one Runner may be asked by several threads; the
// engine of each run is its own. The governor in the Environment is the caller's and is not: one thread per governor.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "core/bytes.hpp"
#include "core/core16_types.hpp"
#include "emulate/emulator.hpp"
#include "emulate/native_shadow.hpp"
#include "emulate/native_trace.hpp"
#include "emulate/native_win16.hpp"
#include "emulate/ports16.hpp"
#include "emulate/run.hpp"

namespace cb::knowledge {
class Knowledge;
}

namespace cb::emulate::windows16 {

// ---- the layout of the machine (linear addresses of a 32-bit protected-mode engine) ------------------------------------------------
inline constexpr std::uint32_t kGdtAddress = 0x1000;
inline constexpr std::uint32_t kSegmentOrigin = 0x100000;   // the first NE segment's base; each gets a 64K window of its own
inline constexpr std::uint32_t kSegmentStride = 0x10000;
inline constexpr std::uint32_t kStackBase = 0x900000;       // the stack segment
inline constexpr std::uint32_t kSentinelBase = 0xA00000;    // the import-sentinel segment: a far call here is a call to Windows
inline constexpr std::uint32_t kOtherBase = 0xA80000;       // a second scratch segment, kOtherSelector's
inline constexpr std::uint32_t kScratchBase = 0xB00000;     // the segment every selector the run does not name points at
inline constexpr unsigned kGdtSlots = 8192;                 // a full GDT (and LDT): every selector value is present, as every value was a paragraph in real mode
inline constexpr unsigned kHeapTop = 512;                   // the far-heap blocks' GDT indices count down from here
inline constexpr unsigned kStackSlot = 101;                 // the stack's GDT index, the sentinel's the next: the same whatever the module
// The module's segment n is at GDT index kModuleSlot + n - 1, its selector D008h and up, past what a data segment's offsets reach and below the stack's: numbers no offset, count or size a function is run with
// comes near. (At 300 they began at 960h, and SYSDETMG's 2:0EC4, stepping an offset by 1Ch, passed 0:0A00h: in the rebuild, of more segments, a function's address.)
inline constexpr unsigned kModuleSlot = 0x1A01;
inline constexpr unsigned kModuleSegments = 188;            // the most segments a module has here
inline constexpr unsigned kHeapSlots = 24;                  // GDT indices below kHeapTop kept for far-heap blocks
inline constexpr std::uint32_t kImportStride = 0x10;        // the size of an import's place in the sentinel segment
inline constexpr std::uint16_t kEntryAx = 0x7E57;           // AX as a function is entered: a function that sets no result hands it back
// BX, CX and DX as well where interrupts are answered (Setup::interrupts, the checker's runs; else 0): no zeros, so a function that uses what its caller left there does not do what C that passes 0 does.
inline constexpr std::uint16_t kEntryBx = 0x0A52, kEntryCx = 0x0B53, kEntryDx = 0x0C54;
inline constexpr std::uint16_t kNearReturn = 0xFFEE;        // where a near function entered by the tracer returns to
inline constexpr std::uint16_t kFarReturn = 0xFFF0;         // the offset in the sentinel segment a far function returns to
inline constexpr std::uint16_t kProcSlot = 0xFFC0;          // the function GetProcAddress answers with, in the sentinel segment
inline constexpr std::uint16_t kServiceSlot = 0xFFB0;       // a virtual device driver's entry, as a callee marked `gives_service` answers with, there too
inline constexpr std::uint32_t kLdtAddress = 0x1F00000;     // a recorded call's LDT
inline constexpr std::uint32_t kScratchLdtAddress = 0x11000; // a run's own LDT: every index onto the scratch segment
inline constexpr std::uint32_t kForeignBase = 0x2000000;    // the recorded segments' copies, a window each
inline constexpr std::uint32_t kSnapshotBase = 0x10000000;  // a recorded call's whole memory
inline constexpr std::uint32_t kApartBase = 0xC000000;      // the data segment, where DataPlace::Apart puts it: nothing behind it up to the recorded memory
inline constexpr std::uint32_t kOwnBase = 0x8000000;        // the module's own code as the recorded memory's selectors name it
inline constexpr std::uint32_t kHeapBase = 0xB00000;        // the first far-heap block (the scratch window's own address: block 0 is the scratch)
inline constexpr std::uint32_t kHeapStride = 0x10000;

// The selector for GDT index `index` at privilege `rpl`.
constexpr std::uint16_t selector(unsigned index, unsigned rpl = 0) { return static_cast<std::uint16_t>((index << 3) | (rpl & 3)); }
inline constexpr std::uint16_t kSafeSelector = 200 << 3;                // names a real, writable scratch segment
// ... and another: with one alone, C that takes one pointer's segment for another's did the same as the original (SETUPX's 5:7220 read the record before
// through the next one's)
inline constexpr std::uint16_t kOtherSelector = 201 << 3;
inline constexpr std::uint16_t kStackSelector = kStackSlot << 3;        // the stack's, whatever the module
inline constexpr std::uint16_t kImportSelector = (kStackSlot + 1) << 3;   // the sentinel's: an import's address is in it

// One 8-byte GDT descriptor: a present, byte-granular segment of `limit`+1 bytes at `base`, 16-bit unless `big`.
std::array<std::uint8_t, 8> descriptor(std::uint32_t base, std::uint32_t limit, bool code, unsigned dpl = 0, bool big = false);

// Where the module's segment `index` (1-based) is laid out: its own 64K window.
// Where a run has the module's data segment: in its window among the module's others; in the stack's, as an application's is (SS == DS: the stack is the
// top of its data segment, from kSharedStackLow up); or apart, at kApartBase. 32-bit code in a 16-bit segment reaches past 64K of it (USER keeps its window
// structures there: `mov ax, [eax+40h]`), and what is behind it in its window is the module's next segment, another one in a rebuild.
enum class DataPlace { Window, Stack, Apart };
inline constexpr std::uint32_t kSharedStackLow = 0x8000;
inline constexpr std::uint16_t kStackTop = 0xFFF0;
constexpr std::uint32_t segment_base(unsigned index) { return kSegmentOrigin + index * kSegmentStride; }

// The base the descriptor for `selector` gives, read from the GDT as it is now (0 where the table cannot be read).
std::uint32_t selector_base(core16::Uc& machine, std::uint32_t selector);

// ---- what a run is asked --------------------------------------------------------------------------------------------------------

// An exported function by its entry-table ordinal, or by its place: an NE segment number (1-based) and an offset in it.
struct Ordinal {
    std::uint32_t number = 0;
};
struct CodePoint {
    std::uint32_t segment = 0;
    std::uint32_t offset = 0;
};
using Function = std::variant<Ordinal, CodePoint>;

// What an import's stand-in answers: DX:AX the result and the Pascal argument bytes the callee removes. Absent: not given (an
// unmodelled call answers 0, and probe takes the argument bytes from the import's own export).
struct StubResult {
    std::optional<std::uint32_t> ax, dx, pop;
};
// A caller that models Windows calls itself: told each call (the hit may be annotated: `unmodelled`, `arg_bytes`), answers it, or
// answers nothing (AX = 0, no arguments removed).
using ImportStub = std::function<std::optional<StubResult>(ImportHit&, core16::Uc&)>;

// A far-heap allocator that installs real GDT descriptors, so GlobalAlloc gives genuinely distinct far selectors.
class HeapContext {
public:
    virtual ~HeapContext() = default;
    virtual std::uint16_t alloc_heap(std::uint32_t size = 0x10000) = 0;   // a new far selector
};
// probe's `stub`: as ImportStub, with the run's heap.
using HeapStub = std::function<StubResult(ImportHit&, core16::Uc&, HeapContext&)>;

// The heap of one run: each block is a window and the top GDT index not yet taken.
class Heaps : public HeapContext {
public:
    explicit Heaps(core16::Uc& machine) : machine_(machine) {}
    std::uint16_t alloc_heap(std::uint32_t size = 0x10000) override;
    struct Block {
        std::uint32_t base = 0, size = 0;
    };
    const std::map<std::uint16_t, Block>& blocks() const { return blocks_; }   // by selector

private:
    core16::Uc& machine_;
    unsigned made_ = 0;
    std::map<std::uint16_t, Block> blocks_;
};

// What a stand-in does for a system function, as the knowledge base's win16 model says (knowledge/models/win16.json): each of DX,
// AX and the bytes removed is a number, a new heap selector, or the Nth word of the arguments as pushed.
struct FromHeap {};
struct FromArgument {
    std::size_t index = 0;
};
using ModelWord = std::variant<std::int64_t, FromHeap, FromArgument>;
// A structure the function fills through a pointer argument (BeginPaint's PAINTSTRUCT, GetClientRect's RECT ...): the far pointer is the
// words `seg_arg` (its segment) and `seg_arg + 1` (its offset) of the arguments as pushed, `bytes` long. The stand-in writes the same fixed
// bytes there on both sides of a comparison, so what the caller later reads of it is the same and a caller that lays its frame out
// differently shows. (The knowledge base's `fill`: "1:32" or, for two, "2:2,4:2".)
struct FillArgument {
    std::size_t seg_arg = 0;
    std::uint32_t bytes = 0;
};
struct StubModel {
    std::optional<ModelWord> ax, dx, pop;
    std::vector<FillArgument> fills;
};
// The model of a function by its name as the hit gives it ("KERNEL.GLOBALALLOC"; a KERNEL ordinal "KERNEL.@15" is looked up by its
// number too); absent when it is not modelled.
using ModelLookup = std::function<std::optional<StubModel>(std::string_view api)>;
// The lookup over the knowledge base (`api_model("win16", ...)` and the `kernel_ordinal` table).
ModelLookup models_of(knowledge::Knowledge& knowledge);

// The module's other functions, not run: reaching one is a call recorded and answered at once with a result made from its words,
// so a function is judged on what it does itself whatever its callees' state.
struct Callee {
    std::string name;
    std::optional<std::uint32_t> removes;   // bytes of arguments it removes; absent: not known (the stack after it is not either)
    bool far = false;
    std::uint32_t takes = 0;                // of one that removes none: the bytes its callers take off after it (Runner::cleaned_after); 0: not known
    std::uint16_t ax = 0, dx = 0, bx = 0;   // the bits of these it takes as arguments (_fastcall): each such register is told after the words pushed
    std::uint32_t bytes = 0;                // the words pushed (bit k: the k-th above the return address) it reads the low byte of only: told as that
    bool gives_service = false;             // its result is a virtual device driver's entry, called with a service's number in AX: where it is not 0, kServiceSlot
    std::uint32_t writes_byte = 0;          // ... that are the offset of a pointer it writes one byte through, no more: a local filled for it is filled so
    bool handed_out = true;                 // the function run can store or pass its address (Runner::code_places); where not, a number equal to it is that number
    bool makes_room = false;                // Microsoft C's stack probe: takes AX bytes (made even) off the stack for its caller, and leaves nothing in AX
};
using Callees = std::map<core16::SegOff, Callee>;

// A setup call run before the function, sharing its machine and import stand-ins; its trace is then discarded.
struct PreludeCall {
    Function function;
    std::vector<std::uint16_t> args;
};

// Memory written before the run: at a linear address, or at an offset of the module's data segment wherever this build has it.
struct DataOffset {
    std::uint32_t offset = 0;
};
struct MemoryInit {
    std::variant<std::uint32_t, DataOffset> where;
    Bytes data;
};

// A call recorded in the running system (a breakpoint at the function's entry), replayed. The recorded stack is the run's stack at
// the same SP (its return address replaced by the tracer's); the selectors the system had name the same bytes here (an LDT of
// them): SS the stack, the module's data selector its data segment, the rest the recorded segments' copies, any other one scratch.
struct RecordedSegment {
    Bytes bytes;
    bool code = false;
};
struct RecordedRegisters {
    std::uint16_t ax = 0, bx = 0, cx = 0, dx = 0, si = 0, di = 0, bp = 0;
};
struct RecordedMemory {            // the whole of memory at the call, and where the LDT was in it
    Bytes memory;
    std::uint32_t ldt_at = 0, ldt_limit = 0;
};
struct Redirect {                  // that function of this side's build, by name
    std::uint32_t segment = 0, offset = 0;
    std::string name;
};
struct RecordedCall {
    Bytes stack;                   // its stack segment's bytes
    std::uint16_t sp = 0, ss = 0;
    std::optional<std::uint16_t> ds, es;
    RecordedRegisters regs;
    std::map<std::uint16_t, RecordedSegment> ldt;           // by selector
    std::optional<std::uint16_t> data_selector;             // the module's own data selector there
    std::optional<RecordedMemory> snapshot;                 // with it every selector the system had names its bytes
    std::map<std::uint16_t, std::uint32_t> own;             // selector -> the module's own code segment: far pointers sent on by name
    std::map<core16::SegOff, Redirect> redirect;            // (recorded segment, offset) -> this side's function of the same name
    std::string key;                                        // the recording's name: where its `retf n` are remembered; empty: not remembered
};

struct OffsetRange {
    std::uint32_t lo = 0, hi = 0;
};
// Past the original's data, the same on both sides: zeros from `image_end` (or the data image's end) to `segment_end` -- what the
// loader gives -- then a pattern to 64K. A build's own data segment is laid out longer, and a read past the end found the build's
// bytes on one side and nothing on the other.
struct DataEnd {
    std::uint32_t image_end = 0, segment_end = 0;
};

// What every run asks.
struct Setup {
    Function function;
    std::vector<std::uint16_t> args;               // Pascal words pushed left to right; empty: `arity` zeros
    std::size_t arity = 0;
    std::int64_t insn_cap = emulator::kMaxInsns;
    std::vector<PreludeCall> prelude;
    bool near_entry = false;                       // a NEAR function: only a return offset is pushed, and returning to it ends the run
    Bytes data_image;                              // written over the start of the data segment before the run (a rebuild gets the original's data)
    Callees callees;
    DataPlace data_place = DataPlace::Window;
    std::optional<DataEnd> data_end;
    const RecordedCall* context = nullptr;         // a call to replay (the arguments are then not pushed); not owned
    std::vector<MemoryInit> mem_init;
    std::optional<OffsetRange> branches;           // offsets in the function's segment: also log each conditional jump there
    bool late_compares = true;                     // of those also a compare that is the first to touch its place, told once the place is mapped
    std::uint16_t stack_top = kStackTop;           // where SP is before the arguments are pushed: another place shows what follows where the stack lies
    std::optional<std::uint16_t> bp;               // BP as the function is entered (else 0): a helper that works in its caller's frame
    std::optional<std::array<std::uint16_t, 3>> registers;   // AX, DX and BX as the function is entered (else kEntryAx ...): the arguments of one that takes them there
    bool ports = false;                            // `in` and `out` reach the UARTs and interrupt controllers (ports16); else they read 0
    native_shadow::Shadow* shadow = nullptr;       // the path explorer's, kept up beside the run; not owned
    std::uint32_t vary = 0;                        // not 0: each call's answer is one of several by its name, how often it was made and this (varied_answer)
    std::map<std::string, std::uint32_t> answers;  // these calls answer this instead, in DX:AX: by name and how often it was made before ("KERNEL.@625#0")
    // "*" is the answer of every call that no other line names, and of every interrupt but DOS's.
    // What a call hands back through the address of a local (`&local, SS`) is an answer too: "KERNEL.@625#0>2+1" in `answers` is the word one after the
    // place its argument 2 names ("...+1b": a byte alone), and "=AX", "=DX" and "=BX" are what those registers hold as the function is entered.
    // `outputs`: the function's locals that calls fill, by how far below its BP they begin, and what each word of them is used as. Those `answers` does not
    // tell are made up by `output_kind`; every word given is in Trace16::answered, under its name.
    enum class Output : std::uint8_t { Number, Offset, Selector, Letters, Byte };
    std::map<std::uint32_t, std::vector<Output>> outputs;
    std::set<std::uint32_t> byte_locals;           // of those with room for a byte only: the word a callee is taken to leave is one there, and told
    enum class OutputKind : std::uint8_t { Zeros, Numbers, Pointers } output_kind = OutputKind::Zeros;   // (Pointers: every two words a far pointer)
    // Any interrupt the code takes is answered and recorded with its registers, instead of ending the run: AX and DX (INT 31h, the DOS protected-mode
    // interface: what the function returns), carry and zero clear -- or as `vary` has them. `interrupt_routines`: a rebuild's
    // own (segment, offset), which take the registers from a record BP points at (m.h's codebreaker_int): the mask in it says which are set.
    bool interrupts = false;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> interrupt_routines;
    // Not 0: a place in the stack handed to a Windows function (`&local, SS`) that the function's stand-in leaves alone gets this many words, made up from
    // the function's name and which argument it is -- the same in every build. (Windows would have filled it; left alone it is what the frame held before.)
    std::uint32_t fill_locals = 0;
    std::uint32_t fill_salt = 0;   // (other words for the same places)
    enum class Fill { Numbers, FarPointer, Text } fill_with = Fill::Numbers;   // (or, two words long, a far pointer into the scratch segment, or two letters and their zero)
    bool fill_pages = true;                        // pages mapped on demand are filled with the pattern (false: zeros)
    // An access through selector 0 ends the run, as on a processor. Not so, there is memory behind it like anywhere else: a function given a null handle goes on,
    // and more of it is seen. (Nothing for a module of real-mode Windows, where every number is a segment.)
    bool null_faults = false;
    bool argument_places = true;                   // an argument that is the address of one of the function's own: what lies there is recorded (own_arguments)
    // The length of a text (KERNEL's lstrlen) is one the text can have: an answer made up or told that is longer than the room there is for it is not given.
    // "KERNEL.@90#0=" in `answers` is given as it is: what the original was answered, for the rebuild, whose frame may have another room.
    bool lengths_fit = false;
    std::map<core16::SegOff, std::string> texts;   // texts in the module's segments the function can have the address of: a call handed one answers by what it says
    std::set<std::uint32_t> watched;               // calls through a pointer, by offset in the function's segment: the stack at each goes into Trace16::pointer_calls
};

// What the `nth` call of `name` answers in a run with `Setup::vary` = `seed`, in DX:AX: half the time 0, else 1, -1, a small number, or a far pointer into
// the scratch segment. The same in every build.
std::uint32_t varied_answer(std::string_view name, std::uint32_t nth, std::uint32_t seed);
// Whether a Windows function's answer is the length of the text it is handed (Setup::lengths_fit).
bool gives_length(std::string_view api);

struct TraceOptions : Setup {
    ImportStub import_stub;                        // empty: every import answers AX = 0
};
struct ProbeOptions : Setup {
    bool cdecl_args = false;                       // reverse `args` before pushing: INTERNAL functions are often __cdecl16far
    HeapStub stub;                                 // empty: the Runner's default_stub
    std::optional<std::uint32_t> stub_ret;         // what a Windows function the stub does not model returns in DX:AX (else 0)
    // The bytes of arguments, by name, of the Windows functions Environment::argument_bytes says nothing of (verify's pushed_for_imports); none: they
    // remove nothing, and the stack is off after them.
    std::shared_ptr<const std::map<std::string, std::uint32_t>> pushed;
};

// ---- what a run recorded -----------------------------------------------------------------------------------------------------------

enum class Ending : std::uint8_t {
    Returned,       // reached the return address
    Truncated,      // the instruction cap or the governor stopped it
    BadOrdinal,     // the ordinal is not in the entry table: nothing ran (the record has the module and the ordinal only)
    Faulted,        // Unicorn stopped it, a limit was passed, or an interrupt ended it: `fault_text` says why
    Exited,         // it called what never returns (FatalExit, DOS's terminate): the program ends there, and so does the run
};

struct Layout {
    std::vector<std::uint32_t> segment_bases;     // by NE segment number - 1
    std::optional<std::uint32_t> data_base;       // the module's data segment (DGROUP)
    std::uint32_t autodata_segment = 0;
};
// A call into another of the module's functions, recorded and answered.
struct CalleeCall {
    std::string name;
    std::vector<std::uint16_t> args;
    std::uint16_t sp = 0;
    std::int64_t n = 0;
    std::uint16_t ret_ip = 0;
    std::vector<std::pair<std::size_t, std::vector<std::uint16_t>>> own_arguments;   // (as ImportHit's)
};
// The stack as a call through a pointer was made (Setup::watched), wherever it went.
struct PointerCall {
    std::uint32_t at = 0;                         // the call instruction
    std::int64_t n = 0;
    std::uint16_t sp = 0, bp = 0;
    std::uint32_t below_entry = 0;                // the bytes between SP and the return address the function was entered with
    std::size_t calls_before = 0;                 // calls_out and imports_hit together
    std::vector<std::uint16_t> words;             // from SP up
};
// The instruction at the faulting CS:EIP.
struct Fault {
    std::uint32_t cs = 0, eip = 0;
    std::optional<std::string> insn;
    std::string bytes;                            // the first 8 bytes, as hex
};
struct EntryRegisters {                           // as the function is entered
    std::uint16_t ax = 0, bx = 0, cx = 0, dx = 0, si = 0, di = 0, bp = 0, cs = 0, ds = 0, es = 0, ss = 0;
};
struct ExitRegisters {                            // the ones a function must hand back, as it left them
    std::uint16_t si = 0, di = 0, ds = 0;
};

struct Trace16 {
    std::string module;                           // the file's name
    std::optional<std::uint32_t> ordinal;
    std::uint32_t segment = 0, offset = 0;
    std::vector<std::uint16_t> args;              // the words pushed
    Ending ending = Ending::Returned;
    std::string fault_text;                       // Faulted: Unicorn's text, or why
    native_win16::Trace observed;                 // what the hooks saw: path, memory, pages mapped, counters
    std::vector<ImportHit> imports_hit;
    Layout layout;
    std::vector<CalleeCall> calls_out;
    std::vector<PointerCall> pointer_calls;       // the first 256
    std::vector<std::pair<std::string, std::uint32_t>> answered;       // each made-up answer, in order, under its name in Setup::answers
    bool unsure = false;                          // how many bytes a callee removes was not known
    std::optional<std::uint8_t> interrupt;        // an interrupt (other than int 21h) that ended the run
    std::optional<std::vector<native_trace::BranchEntry>> branches;   // asked for with Setup::branches
    std::size_t prelude_ran = 0;
    EntryRegisters entry_regs;
    ExitRegisters exit_regs;
    std::uint16_t ax = 0;                         // AX at the end
    std::uint32_t dx_ax = 0;                      // DX:AX
    std::uint16_t sp_delta = 0;                   // how far SP moved: the return address, plus any arguments removed
    bool overran = false;                         // the return address it was entered with is written over (its frame was too small for what went in it)
    std::uint32_t code_base = 0;
    std::size_t n_imports = 0;
    std::optional<Fault> fault;
    std::optional<std::vector<ports16::LogEntry>> io;                  // asked for with Setup::ports
    std::map<std::uint16_t, std::uint32_t> heap_sels;                  // probe: selector -> base of the stand-in heaps made

    // "ret", "truncated", "bad-ordinal" or "exception: <fault_text>": the words the run record carries.
    std::string exit_text() const;
};

// The record as the one run record (emulate/run.hpp): AX and DX:AX the results, every Windows call made, the devices' log, SI DI DS
// as they went in and came out, the linear addresses run in order. The Trace16 is the run's `raw` (a std::shared_ptr<const Trace16>).
Run record(const std::shared_ptr<const Trace16>& trace);

// ---- the runner -----------------------------------------------------------------------------------------------------------------------

struct Environment {
    // The instruction ceiling for one function (the caller resets `n` and sets `ceil`); required, and the caller's alone.
    native_trace::Governor* governor = nullptr;
    // The knowledge base's win16 stand-ins (`models_of`); empty: no call is modelled.
    ModelLookup models;
    // The bytes of arguments a Windows function removes, by the name a hit gives ("USER.@171"); empty: not known.
    std::function<std::optional<std::uint32_t>(std::string_view api)> argument_bytes;
    // What the function of that name removes in a later Windows than the module was made for: asked last, after ProbeOptions::pushed. Empty: nothing to ask.
    std::function<std::optional<std::uint32_t>(std::string_view api)> later_argument_bytes;
    // A new 32-bit x86 engine; empty: core's Unicorn.
    std::function<std::unique_ptr<core16::Uc>()> open_engine;
    // Where the module's segments begin in the GDT (at least kStackSlot + 2); runs recorded with another place are compared at theirs.
    unsigned module_slot = kModuleSlot;
};

class Runner {
public:
    // UsageError when `environment.governor` is missing.
    explicit Runner(Environment environment);
    Runner(const Runner&) = delete;
    Runner& operator=(const Runner&) = delete;
    ~Runner();

    // Run one exported function with `options.import_stub` answering Windows. A fault of the guest is the Trace's `ending`, not an
    // exception; an exception a stub or hook raised, a module that cannot be read (IoError, FormatError) and a function that cannot be
    // found (UsageError) are. A function by an ordinal the entry table does not have is a Trace16 ending BadOrdinal.
    Trace16 trace(const std::filesystem::path& module, const TraceOptions& options = {});

    // Run one function under the controlled Win16 environment: Windows calls answered by `options.stub` (default_stub), the arguments
    // of one the stub does not model removed as the real function would.
    Trace16 probe(const std::filesystem::path& module, const ProbeOptions& options = {});

    // probe() as the one run record (the platform's runner).
    Run recorded(const std::filesystem::path& module, const ProbeOptions& options = {});

    // The stand-in for the Win16 APIs an LZ-class module calls, as the model lookup says; an unmodelled call answers AX = 0.
    StubResult default_stub(const ImportHit& hit, HeapContext& heap) const;

    // The module's data segment as the loader leaves it -- its fix-ups applied (the selectors of far pointers kept in it) -- the bytes
    // a rebuilt module is given in place of its own, so both sides start from the same globals. Empty when it has no data segment.
    Bytes relocated_data(const std::filesystem::path& module);

    // What the module's fix-ups to other modules were given: {offset in the sentinel segment (kImportSelector): the import's name}. One place a fix-up,
    // so an import has several, and other ones in a rebuild. Only those whose address the module can store or pass: one that is only called is
    // no value of the module's, and a number equal to its place is that number (SUWIN's 4:0000 passes one on that a call answered).
    std::map<std::uint32_t, std::string> import_places(const std::filesystem::path& module);

    // The places in the module's own segments whose address it can store or pass: what a fix-up puts somewhere else than in a call, and each number an instruction
    // has right beside a selector's fix-up or CS (more than there are); each with the places it is found at. Any other offset with a segment's selector after it is
    // two numbers that met by chance.
    std::map<core16::SegOff, std::vector<core16::SegOff>> code_places(const std::filesystem::path& module);

    // The bytes the module's own code takes off the stack right after its direct calls of each place (`add sp, n`): the arguments of a function that leaves
    // them to its caller. The least of them where calls differ (one `add` can clean up after two calls). Places no call cleans up after are left out.
    std::map<core16::SegOff, std::uint32_t> cleaned_after(const std::filesystem::path& module);

    // The module's own far calls, by the place of each (its segment and offset): the import it calls, or the place in the module.
    struct FarCall {
        std::string api;   // empty: `to`
        core16::SegOff to;
    };
    std::map<core16::SegOff, FarCall> far_calls(const std::filesystem::path& module);

    struct Impl;   // (the run's own helpers reach into it)

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace cb::emulate::windows16

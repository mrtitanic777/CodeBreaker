// build/module_internal.hpp -- what the pieces of the module builder (module_*.cpp) share. Not part of the API.
//
// The module builder is split by concern: the linker and the assembler (module_tools), the passes that read the original's
// instructions to decide which functions cannot be C (module_scan), packing rebuilt functions into the holes of a frame
// (module_pack), assembling the run of functions that stay assembly (module_asm16), the two builds (module_build16,
// module_build32), the checks and the gate (module_check, module_gate), the report and the L2 document.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "build/asm16.hpp"
#include "build/module.hpp"
#include "decompile/describe.hpp"
#include "formats/ne.hpp"
#include "formats/pe.hpp"

namespace cb::build::module::internal {

namespace stdfs = std::filesystem;
using Env = functions::Env;
using Place = core16::SegOff;
using Places = std::map<Place, std::string>;                  // the function that starts at each place of a 16-bit module
using Segments = std::map<std::uint32_t, formats::ne::Segment>;   // by number, from 1

// ---- small things ---------------------------------------------------------------------------------------------------------

// The last `n` bytes of `s` (all of it when it is shorter).
std::string tail_of(std::string_view s, std::size_t n);
// `s` without white space at its ends, then its last `n` bytes.
std::string trimmed_tail(std::string_view s, std::size_t n);
// What follows the first "{" of a function's text (all of it when there is none): the body.
std::string_view after_brace(std::string_view text);
// Whether the environment variable is set and not empty; its value ("" when it is not set).
bool env_is_set(const char* name);
std::string env_text(const char* name);
std::optional<std::string> env_value(const char* name);
// `'symbol'`: a linker symbol that holds `@`, `?` or `$` is quoted (unquoted, `@` means "read a file").
std::string quote_symbol(std::string_view symbol);
// A file's text, '\n' line ends, bytes that are not UTF-8 replaced.
std::string read_text_lossy(const stdfs::path& file);
// Whether `text` has `word` as a whole identifier (not part of a longer one).
bool has_identifier(std::string_view text, std::string_view word);
// The names that the linker's map has in no segment (0000:...): those of `symbols` and the build's own. A constant has no segment either, and is not told.
std::vector<std::string> names_without_place(std::string_view map_text, const std::set<std::string>& symbols);
// The linker's lines that load a module's data segments as the original's were (preload, moveable, discardable, shared), and give each task its own or not.
std::vector<std::string> data_segment_lines(const Segments& segs, const formats::ne::Header& header);
// The far addresses kept as numbers whose function is no longer at that number, by the linker's map.
std::vector<std::string> numbers_of_moved(const std::vector<Built::KeptNumber>& kept, std::string_view map_text);
// The near calls and jumps of a linked 16-bit module that reach what they name only across the end of its 64K. A processor carries such a call out; QEMU without
// a hypervisor pushes a wrong return address. `link_text`: what the linker was told, for the objects and their order.
struct NearAcross {
    std::string stem;     // the object that has the call
    std::uint32_t segment = 0, at = 0;
    std::string symbol;   // what it reaches
};
std::vector<NearAcross> near_across_the_end(const stdfs::path& folder, std::string_view link_text, std::string_view map_text);
// The fewest functions that take part in all of them, the one with the most first. `parts`: for each such call the functions that may go back to their
// instructions; one that has none is counted in `left`.
std::vector<std::string> fewest_that_cover(std::vector<std::vector<std::string>> parts, std::size_t& left);
// What is done about them. Nothing, unless CB_NEAR_WRAPS=1: then the fewest functions go back to their instructions.
struct AroundTheEnd {
    std::size_t with_c = 0;              // calls that a function's C makes, or that reach one (the others are the original's instructions on both sides)
    std::vector<std::string> go_back;
    std::size_t left = 0;                // asked for, and nothing can be done about them
};
// `stems`: {function: its object}, `symbols`: {symbol: its function}. `may_go`: whether a function that is C may go back to its instructions.
AroundTheEnd around_the_end(const std::vector<NearAcross>& calls, const std::map<std::string, std::string>& stems, const std::map<std::string, std::string>& symbols,
                            const std::function<bool(const std::string&)>& may_go);

// `codebreaker_code_<segment>` as a whole identifier in `text`: the C reads its segment's own bytes through CS.
bool reads_code_data(std::string_view text, std::int64_t segment);

// The module's header with codebreaker_code_<segment> laid out as the original's segment is, a member gap_<offset> wherever it leaves bytes out, so that it can
// be the original's own bytes, kept in the segment's frame, and not a copy of them.
struct CodeDataInPlace {
    std::string header;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;   // the original's bytes its members are, in order: [from, to)
};
std::optional<CodeDataInPlace> code_data_in_place(std::string_view header, std::uint32_t segment);

// ---- running the tools ----------------------------------------------------------------------------------------------------

struct ToolRun {
    std::uint32_t code = 0;
    std::string out, err;
    std::string said() const { return out + err; }
};
ToolRun run_tool(const stdfs::path& exe, std::vector<std::string> args, const stdfs::path& cwd, const Env& env,
                 std::chrono::milliseconds timeout = std::chrono::minutes(30));

// Run the linker on `lines` (written to m.lnk in `folder`). -> the m.dll it made (nullopt: none), everything it said.
struct Linked {
    std::optional<stdfs::path> image;
    std::string log;
};
Linked link_image(const stdfs::path& linker, const Env& env, const stdfs::path& folder, const std::vector<std::string>& lines);

// Link; give whatever is undefined a stand-in and link again; whatever is still undefined after that is left unresolved (and
// reported). `stand_in(symbol)` gives C text or nothing; `compile_extra(stem, text)` gives "" or why it does not compile.
std::optional<stdfs::path> link_resolving(Built& b, const stdfs::path& linker, const Env& env, const stdfs::path& folder,
                                          std::vector<std::string> lines,
                                          const std::function<std::optional<std::string>(const std::string&)>& stand_in,
                                          const std::function<std::string(const std::string&, const std::string&)>& compile_extra);

// A stand-in for something the link could not find: the header's declaration of it with an empty body, or -- when it was never
// declared -- the function a call to an undeclared name assumes.
std::optional<std::string> stand_in_from_header(std::string_view header, std::string_view symbol);

// The functions that the linked image lacks, each with the reason: refused by the compiler with nothing in their place, called but in no object, or
// left unresolved; and its data, when they are missing. "" when it lacks nothing.
std::string missing_parts(const Built& b);

// The functions of a 32-bit module that begin inside its import address table: the search for functions took the addresses a file was bound to for
// instructions (OPENGL32's slot of DCIBeginAccess). Taken out of `m` and of `starts`. -> their names, by address; a start without C has none.
std::map<std::uint64_t, std::string> begin_in_the_import_table(const formats::pe::Image& pe, const decompile::c_text::Compilable32& m, const std::vector<std::uint64_t>& starts);
void leave_out(const std::map<std::uint64_t, std::string>& functions, decompile::c_text::Compilable32& m, std::vector<std::uint64_t>& starts);
// Whether a function's C names one of them.
bool names_one_of(std::string_view text, const std::map<std::uint64_t, std::string>& functions);

// The original's DOS part (the bytes before its NE header) as a stub for the linker: its MZ header made to say just that much.
// -> the file's name in `folder`, or nullopt.
std::optional<std::string> write_dos_stub(const stdfs::path& original, const stdfs::path& folder);

// CodeBreaker's own assembler (toolchain/asm/own_assembler) at work in a folder: no program is started.
class Assembler {
public:
    Assembler(const Services& services, stdfs::path folder) : services_(services), folder_(std::move(folder)) {}
    const stdfs::path& folder() const { return folder_; }
    struct Result {
        std::uint32_t code = 0;   // 0, or 1 when it was refused
        std::string message;
    };
    // Write `text` as <stem>.asm in the folder and assemble it into <stem>.obj.
    Result assemble(const std::string& stem, std::string_view text) const;
    // What the assembler is (a cache key).
    std::string tool_inputs() const;

private:
    const Services& services_;
    stdfs::path folder_;
};

// The functions of a 32-bit module's listing, cut out of it.
class Pieces32 {
public:
    using Read = std::function<std::optional<ByteView>(std::uint64_t address, std::uint64_t size)>;   // the original's bytes
    Pieces32(Assembly32 listing, std::vector<std::uint64_t> starts, Read bytes);
    bool empty() const { return at_.empty(); }
    // Whether a place of the code is in a table or a text, not in an instruction.
    bool in_table(std::uint64_t a) const;
    // Where instructions begin again behind a table or a text.
    std::vector<std::uint64_t> code_after_data() const;
    // The function a place of the code is in.
    std::optional<std::uint64_t> holder(std::uint64_t address) const;
    bool instruction(std::uint64_t address) const { return at_.contains(address); }
    // Whether the listing has instructions there, not data: the clean-up code of a C++ function's exception frame, which only a `push` names.
    // (In front of the first function nothing is: RICHED32's texts begin its code section, and some read as instructions.)
    bool code(std::uint64_t address) const {
        const auto it = at_.find(address);
        return it != at_.end() && listing_.lines[it->second].text[0] == 'L' && holder(address).has_value();
    }
    // Whether a place is in the middle of an instruction: nothing is kept there, an address that says so counts from in front of a table somewhere else.
    bool within_instruction(std::uint64_t address) const {
        const auto it = at_.lower_bound(address);
        if (it == at_.begin() || (it != at_.end() && it->first == address)) return false;
        const auto before = std::prev(it);
        return address - before->first < 16 && code(before->first);
    }
    std::string import_name(const std::string& label) const {
        const auto i = listing_.imports.find(label);
        return i == listing_.imports.end() ? std::string() : i->second.first == "KERNEL32" || !i->second.second.starts_with("#") ? i->second.second : std::string();
    }
    // What a function names outside itself.
    struct Uses {
        std::set<std::uint64_t> branches, data;   // where it jumps and calls; what else it names
        std::set<std::string> imports;            // the labels of the slots
        std::set<std::string> given;              // the slots it calls, or goes to, with a value put in ECX since the call before, or the one it was called with
        std::set<std::uint64_t> given_to;         // the functions, the same
        std::set<std::string> pushed;             // the slots it calls with something pushed since the call before (what a register was saved with is none)
        std::set<std::uint64_t> pushed_to;        // the functions, the same
        std::map<std::uint64_t, std::uint32_t> cleaned;   // {a function it calls: the fewest words taken off the stack right behind a call of it}
        bool object = false;                      // it calls through a pointer with an object in ECX: a virtual method, which C calls without one
        bool pointer = false;                     // it calls through a pointer that is no import's
        bool frame_chain = false;                 // it uses FS: an exception frame
        bool segments = false;                    // it loads a segment register, or reads or writes through ES, GS or SS: memory a 32-bit pointer does not reach
        std::map<std::uint64_t, std::uint64_t> ends;   // {a label a loop compares with: the table between the functions that ends there, whatever code is behind it}
        std::set<std::uint64_t> past;                  // those places themselves (a label and a distance)
        std::set<std::uint64_t> hands_eax;        // the functions it goes on into (by a jump, or by running on into the next) right after giving EAX a value
        std::map<std::uint64_t, char> hands_number;   // the same, after putting a number in ECX or EDX ('c', 'd'): `mov cl, 47h / jmp` into the calls of 16-bit services
        std::set<std::uint64_t> entered;          // the functions it goes to a distance into, `lea ecx, [ecx + function] / jmp ecx`
        std::set<std::uint64_t> wide;             // the functions whose EDX it reads behind a call of them: they give 64 bits, or leave EDX as it was
        bool flags = false;                       // it goes by the flags as a call left them: `call [ecx*4 + table] / jz`
        std::set<std::uint64_t> gives_flags;      // the functions it calls so, and the tables of them
        std::set<std::uint64_t> reads;            // the functions whose EAX it reads behind a call of them, as they left it
        std::set<std::uint64_t> leaves;           // the functions whose EAX is still there as it ends: called last, or gone on into
        std::set<std::uint64_t> passes;           // the functions whose EDX it gives back as its own: called right before it ends, or gone on into
        bool stub = false;                        // an import's `jmp [slot]`
        // Of EBX, ESI and EDI (bits 1, 2 and 4), which a C function gives back as they were: those it puts something in, and those it keeps on the stack.
        unsigned puts = 0, keeps = 0;
        // Of ECX and EDX (bits 1 and 2): those it reads as its caller left them, and {a function it calls or goes on into: those it leaves to that one so}.
        unsigned takes = 0;
        std::map<std::uint64_t, unsigned> leaves_to;
        std::optional<std::uint64_t> runs_on;     // the function it runs on into, with no jump: its C has that one's code too
        bool callers_frame = false;               // it reads by EBP before it gives it a value: a piece of its caller, `lea ecx, [ebp-10h] / jmp destructor`
    };
    Uses uses(std::uint64_t start) const;
    static bool reads_callers_frame(const std::vector<Assembly32::Line>& body);   // `callers_frame`
    static bool through_segments(const std::vector<Assembly32::Line>& body);      // `segments`
    static void registers_kept(const std::vector<Assembly32::Line>& body, Uses& out);   // `puts` and `keeps`
    static void registers_taken(const std::vector<Assembly32::Line>& body, Uses& out);   // `takes` and `leaves_to`
    void values_read(const std::vector<Assembly32::Line>& body, Uses& out) const;   // `reads` and `leaves`, of a function's lines
    // Whether it takes a number off the floating-point stack that it did not put there: what C calls it with is on the other stack.
    bool takes_floats(std::uint64_t start) const;
    // The functions at `wanted` ({start: the symbol others call it by}) as one source. `middles`: places inside them that data points at, each public as
    // _codebreaker_at_<address>. `function` gives another function's symbol, `data` a place of the data as `symbol+distance`.
    struct Object {
        std::string source;
        std::vector<std::string> link;                      // the linker's lines for its imports
        std::map<std::uint64_t, std::string> symbols;       // the functions in it
        std::map<std::uint64_t, std::string> refused;       // {start: why it is not in it}

    };
    // `kept`: a code section that keeps its name, for a module that looks for it (KERNEL32 gives the memory of its `_INIT` back once it has started).
    struct Section {
        std::string name;
        std::uint64_t from = 0, to = 0;
    };
    // `before_data`: a place near the end of the code, counted from the data behind it (COMCTL32's toolbar reads `[message*4 + table - 409h*4]`, an address
    // in the middle of another function; as that function's it read what is there). Its second argument says whether no table can begin at the place, however far
    // the data is: OPENGL32 counts from 8074h, a dialog of SHELL32 from 3730h.
    Object write(const std::map<std::uint64_t, std::string>& wanted, const std::set<std::uint64_t>& middles,
                 const std::function<std::optional<std::string>(std::uint64_t)>& function,
                 const std::function<std::optional<std::string>(std::uint64_t)>& data, const std::optional<Section>& kept = std::nullopt,
                 const std::function<std::optional<std::string>(std::uint64_t, bool)>& before_data = nullptr) const;

private:
    std::pair<std::size_t, std::size_t> lines(std::uint64_t start) const;
    void table_ends(std::size_t first, std::size_t end, Uses& out) const;
    bool no_table_at(std::uint64_t address) const;
    int section(std::uint64_t address) const;
    Assembly32 listing_;
    void set_apart();
    std::vector<Assembly32::Line> whole(std::uint64_t start) const;   // a function's lines, and those of its pieces that stand somewhere else
    std::vector<std::uint64_t> starts_;                               // the functions, and those pieces
    std::set<std::uint64_t> apart_;                                   // the pieces: seldom used code, which Microsoft moved behind all the functions
    Read bytes_;
    std::map<std::uint64_t, std::size_t> at_;   // address -> its label's line
};

// A code section the module looks for by its name, which stands among its data: KERNEL32 finds `_INIT` in its own header and gives its pages back
// when it has started. It does not look at the answer: without that section it gives back whatever pages its stack names.
std::optional<Pieces32::Section> section_found_by_name(const formats::pe::Image& pe);
// Whether the header declares (`#pragma aux name .. parm .. [ecx] [edx] value ..`) that a function takes an argument in that register.
bool takes_register(std::string_view header, std::string_view name, std::string_view in);
// The place a C text calls by its address (`func_0x63595914()`) where the module has no function of a name: linked, it would be an empty stand-in.
std::optional<std::uint64_t> calls_an_unknown_place(std::string_view text, const std::function<bool(std::uint64_t)>& is_function);
// The slot of the import address table that a C text calls as a function (`sub_001000()`): there is none.
std::optional<std::uint64_t> calls_an_import_slot(std::string_view text, std::uint64_t image_base, const std::function<bool(std::uint64_t)>& is_slot);
// Those of an object's names that only an empty stand-in has, `, ` between them.
std::string missing_of(const std::vector<std::string>& names, const std::vector<std::string>& absent);
// Whether a C text calls `name` with fewer arguments than `words`.
bool gives_fewer_than(std::string_view text, std::string_view name, std::uint32_t words);
// Whether a 32-bit function begins as one of Microsoft's 64-bit helpers does (_allmul, _aulldiv ..., with no name in the program): written as assembly, their
// result in EDX and EAX. C of one gives back the lower half alone.
bool long_arithmetic(std::optional<ByteView> code);
// What a program carries behind its last section, put behind the built one too, and the numbers of its resources that say where that begins and how long the
// file is moved along: an installer reads its archive from there. (Not the debugging records and signatures of the original.) -> how many bytes.
std::size_t carry_attached(const stdfs::path& built, const formats::pe::Image& original);
// The export table of a built library changed: each of these ordinals gives an address so many bytes further on. (The linker exports symbols alone, and a
// piece of data in the middle of a larger one has none.)
// The address of a library that has grown. Libraries are given addresses side by side, 64 KB apart at the least; one that runs into the next is loaded
// first and sends that one elsewhere, and OLE32 keeps the addresses of its own functions in memory every program shares. `others` are the places of the
// libraries it is shipped with (its own left out), `turn` its number among them. -> where it goes, or nullopt when it can stay.
struct Room {
    std::uint64_t base = 0, size = 0;
};
std::optional<std::uint64_t> another_place(const Room& original, std::uint64_t built_size, const std::vector<Room>& others, std::size_t turn);
// The same with the libraries beside `original` in its folder.
std::optional<std::uint64_t> another_place(const stdfs::path& original, const formats::pe::Image& pe, std::uint64_t built_size);
// Was the file linked /FIXED, by what its header says of it? It always lies at one address and has no relocations: of Windows 95's, KERNEL32 alone. What is
// rebuilt of it is linked the same way.
bool is_linked_fixed(std::uint16_t characteristics);
void move_exports(const stdfs::path& built, const std::map<std::uint32_t, std::uint32_t>& further);
// `source` as <stem>.asm in the folder, assembled into <stem>.obj by CodeBreaker's own assembler. -> "" or what it said.
std::string assemble32(const stdfs::path& folder, const std::string& stem, const std::string& source);

// An object of `n` bytes of INT 3 in code segment `seg`: a place kept where it was. -> its stem.
std::string write_filler(const Assembler& assembler, std::uint32_t seg, std::string_view stem, std::uint32_t n);

// {function name: the symbol its object defines and the object, relative to `folder`}: as the compiler decorates a C name -- _name
// (__cdecl, or __stdcall with an open argument list), _name@N (__stdcall), name_ (register arguments).
std::map<std::string, PublicSymbol> publics_of(const Services& services, const stdfs::path& folder,
                                               const std::map<std::string, std::string>& stems);

// ---- passes over the original's instructions (16-bit) ---------------------------------------------------------------------

// Where a function's instructions put a value in AX that it returns with: walking back from each return through its straight run of
// instructions, the first one writing AX (or a call: what the callee left there goes back to the caller as it came) -- one past the
// prologue's (`mov ax, ds` / `push ds; pop ax` / `mov ax, DGROUP` ahead of `mov ds, ax`), and not a `pop ax` (its own AX given back).
std::optional<std::uint32_t> result_in_ax(ByteView code, std::uint32_t start, std::uint32_t end);

// What the function at code[start, end) does that no C of ours says, or empty: CLI and STI, which the decompiled C leaves out without a word, and an answer in the
// carry from a routine called through a pointer (`call far [bp-6] / jnc`: DOS' vendor entry, which also takes its question in AX).
std::string beyond_c(ByteView code, std::uint32_t start, std::uint32_t end);
// Whether every fix-up the original makes to a place of its own is by the segment's number -- none through the entry table (a
// movable segment's), none a far pointer.
bool segment_number_fixups(const formats::ne::Module& ne);
// Whether the original leaves the offset of one of its own movable entries to the loader (source 5, through the entry table), as LINK 4 did.
bool entry_offset_fixups(const formats::ne::Module& ne);
// Why a self-loading module cannot have the data segment its link map shows: longer than the original's `room`, to which its start-up cuts it. Empty: it can.
std::string data_past_its_room(std::string_view map, std::uint32_t room);
// Whether a function's instructions load DS and do not put it back (`own_data_loads`: the `mov ax, imm` instructions that are fixed to the
// module's own data segment, whose `mov ds, ax` changes nothing for a caller that has it already).
bool leaves_ds(const std::vector<decompile::describe::Insn>& ins, const std::set<std::int64_t>& own_data_loads = {});
std::optional<bool> leaves_ds_on_a_way(ByteView code, std::uint32_t start, const std::set<std::int64_t>& own_data_loads = {});
// Whether DS was loaded from the module's own data segment before instruction `k` (see leaves_ds).
bool loads_own_ds_before(const std::vector<decompile::describe::Insn>& ins, std::size_t k, const std::set<std::int64_t>& own_data_loads);
// Where a self-loading KERNEL cuts its own code segment after start-up: GlobalReAlloc of CS to `mov cx, size`.
std::optional<std::uint32_t> resident_limit_of(ByteView code);
// Whether a body's C reads the AX it came with only to hand it back as its result (a loop that may not run: no argument).
bool ax_only_handed_back(std::string_view body);
// Functions whose C cannot say what the original passes or returns in a register: {name: why}.
// (`unread`: the functions whose DX no caller reads)
std::string past_its_array(const std::string& text);
std::map<std::string, std::string> registers_c_cannot_carry(const formats::ne::Module& ne, const Segments& segs, const Places& at, const std::set<std::string>& unread,
                                                            const std::map<std::string, std::string>& texts);
// Where a function calls through a pointer in its module's data with AX, BX, CX or DX loaded and not read by itself: arguments no C passes (MOUSE.DRV's ENABLE:
// `mov ax, 3` / `mov cx, [bp+8]` / `mov dx, [bp+6]` / `call far [0]`, the mouse's VxD. Its C called with what the registers held, and Windows 95 restarted at its
// first start instead of finishing its setup).
std::optional<std::uint32_t> loaded_for_a_call(const std::vector<decompile::describe::Insn>& ins);
// The functions that make such a call, or load AX from their frame just before a far call through a pointer in their frame (a VxD's API entry).
std::set<std::string> register_argument_calls(const formats::ne::Module& ne, const Places& at);
// Where a function makes a call with DS not the segment it runs on but one it loaded -- the stack's, or a far pointer's by LDS; none where it makes no such call.
std::optional<std::uint32_t> calls_on_another_ds(const std::vector<decompile::describe::Insn>& ins);
// ... of the module's functions: {name: the call's offset}.
std::map<std::string, std::uint32_t> other_ds_calls(const formats::ne::Module& ne, const Places& at);

// ---- packing the functions rebuilt from C into the holes of a frame -----------------------------------------------------------

struct HoleSpec {
    std::uint32_t lo = 0, hi = 0;
    std::optional<std::string> name;   // the function rebuilt from C whose place it is
};
struct Bin {
    std::uint32_t lo = 0, hi = 0;
    std::vector<std::pair<std::uint32_t, std::string>> objects;   // (pad, name)
    std::uint32_t used = 0;
};
struct Packed {
    std::vector<Bin> bins;
    std::vector<std::string> no_room_far, no_room_near;
};
// Each function in its own hole first, when it fits; the rest packed into what room is left (near ones first, then the biggest).
// `size`: bytes of code of each; `aside`: far ones sent elsewhere first; `limit`: where the segment's resident part ends -- a
// function from below it goes only into a hole that ends below it too (KERNEL keeps only the first A940h bytes of its segment 1).
Packed pack_holes(const std::vector<HoleSpec>& holes, const OrderedMap<std::string, std::uint32_t>& size,
                  const std::set<std::string>& near, const std::set<std::string>& aside, std::optional<std::uint32_t> limit,
                  bool word_aligned = true, bool joined = false, const std::set<std::string>& pinned = {});
// A function in `pinned` starts where it started, or a jump to it stands there: the object kJumpMark + its name, of kJumpBytes.
inline constexpr std::string_view kJumpText = "=";
inline const std::string kJumpMark{kJumpText};
inline constexpr std::uint32_t kJumpBytes = 3;
// The holes' starts that stand as a word in the bytes of a frame that are no instruction followed as code (`known`: which are, from `start` on).
std::set<std::uint32_t> places_in_data(ByteView blob, const std::vector<bool>& known, std::uint32_t start, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& holes);

// ---- assembly in a 16-bit module -----------------------------------------------------------------------------------------------

// A piece of assembly and the instructions kept as text for it.
struct Piece {
    std::unique_ptr<asm16::Function> f;
    std::set<std::uint32_t> good;
    std::optional<std::string> assembled;   // "" when it assembled back to the original's bytes, else why not
};

using ElsewhereFn = std::function<std::optional<std::string>(const std::string&)>;   // the stem of a far function's copy beside its segment
// The functions of a segment that read its data, compiled for the data in its original's places. -> {function: stem}, or nullopt when it can not be so.
using ReadInPlaceFn = std::function<std::optional<std::map<std::string, std::string>>(std::uint32_t segment, const CodeDataInPlace&)>;
using PieceAssembler = std::function<std::string(const std::string& stem, Piece&, std::uint32_t lo, std::uint32_t hi)>;

// The frame of a segment with assembly in it in the order the linker is to lay it out. -> the object stems, or nullopt.
std::optional<std::vector<std::string>> frame_pieces(Built& b, Piece& piece, std::uint32_t seg, std::map<std::string, std::string>& stems,
                                                     const stdfs::path& folder, const Assembler& assembler,
                                                     const PieceAssembler& assemble_piece, const ElsewhereFn& elsewhere, const ReadInPlaceFn& read_in_place);

// Record a function as built from assembly (`stem`).
void note_assembled(Built& b, const std::string& name, std::map<std::string, std::string>& stems, const std::string& stem);

struct AssemblyJob {
    const Services& services;
    Built& b;
    const formats::ne::Module& ne;
    const Places& at;
    const Segments& segs;
    std::map<std::string, std::string>& stems;
    const std::map<std::string, PublicSymbol>& publics;
    const stdfs::path& folder;
    const Assembler& assembler;
    const std::map<std::int64_t, Bytes>& carried;
    const std::set<std::string>& forced;
    const ElsewhereFn& elsewhere;
    const ReadInPlaceFn& read_in_place;
};
// The assembly of the module's own instructions where C does not do (build/asm16): each code segment's lead-in -- what is before its
// first function, often a variable the code reads through CS -- linked first into the segment so that it stays where it was; and each
// rejected function, instead of a stand-in, when it can be written so and assembles back to the original's bytes.
// -> {import symbol without its underscore: the import} they need.
std::map<std::string, asm16::Import> assemble16(AssemblyJob& job);

// ---- the gate -----------------------------------------------------------------------------------------------------------------

// The keys the gate's verdicts are kept by: what each is made of (the original module, the checker's tools, the header, the function's
// text, what the description says of it and what it calls).
std::map<std::string, std::string> gate_keys(const Services& services, const stdfs::path& module, const std::vector<std::string>& names,
                                             const decompile::c_text::Module16& m);

// A function's C with its far pointers volatile, loaded where they are used; nothing where it has none.
std::optional<std::string> late_pointers(const std::string& text);

// What Built::gated says of a function whose C the check gave no verdict for: it is rebuilt from its instructions as one that differs is.
inline constexpr std::string_view kNotJudged = "its C could not be judged: ";
inline constexpr std::string_view kAcrossTheEnd = "a near call to it or in it would reach only across the end of its segment's 64K";
// Whether that is why a function is not C: there is no place for it, whatever its C does.
bool is_without_room(std::string_view why);

// How much of the original ran on the inputs a function was found the same on. Not told: none of it.
struct Checked {
    std::string name;
    std::uint64_t ran = 0, instructions = 0;
    double share() const { return instructions == 0 ? 0.0 : static_cast<double>(ran) / static_cast<double>(instructions); }
    bool arguments_unknown = false;   // a call through a pointer ran, but what it hands its callee could not be compared
    bool whole() const { return instructions != 0 && ran >= instructions && !arguments_unknown; }
};
// Built::checked, the least run first; the same share by name.
std::vector<Checked> least_run_first(const std::map<std::string, std::string>& checked);

// A 32-bit header's globals that are slots of the original's table of imports, read as numbers (the address of a variable of MFC's, or of a function to
// call later): the linker's own slot, by its name `__imp_` and the import's symbol. Their numbers in the file are the addresses of the Microsoft build it was
// bound to (MSRATING: GetSystemDirectoryA called there, and our KERNEL32 has something else at that place).
struct ImportSlots {
    std::string header;                      // with the slots named
    std::string declarations;                // of those names
    std::vector<std::string> linker_lines;   // the imports they stand for
};
ImportSlots name_import_slots(std::string header, const std::vector<formats::pe::Import>& imports);

}  // namespace cb::build::module::internal

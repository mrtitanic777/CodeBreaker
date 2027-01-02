// decompile/c_text_win16.cpp -- a 16-bit Windows module made compilable: what the module says of each function that its C is
// written with (read from the function's own instructions), each function written by the C back end, and what the module decides
// over all of them -- near or far, the globals, the selectors used as values, the data read through CS, the declarations.
#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

#include "core/error.hpp"
#include "core/intmath.hpp"
#include "core/json.hpp"
#include "core/parallel.hpp"
#include "core/text.hpp"
#include "decompile/c_text_internal.hpp"
#include "decompile/conventions.hpp"
#include "decompile/farptr16.hpp"
#include "l2/memory.hpp"

namespace cb::decompile::c_text {

namespace {

// ---- reading a function's instructions -------------------------------------------------------------------------------------

// code[a:b], the way a range past either end gives what is there.
ByteView w16_slice(ByteView code, std::int64_t a, std::int64_t b) {
    const std::int64_t n = static_cast<std::int64_t>(code.size());
    a = std::clamp<std::int64_t>(a, 0, n);
    b = std::clamp<std::int64_t>(b, a, n);
    return code.subspan(static_cast<std::size_t>(a), static_cast<std::size_t>(b - a));
}

// A number as the disassembler writes one: `0x1c` or `28`.
std::optional<std::int64_t> w16_number(std::string_view s) {
    if (s.starts_with("0x")) return text::parse_int<std::int64_t>(s.substr(2), 16);
    return text::parse_int<std::int64_t>(s, 10);
}

bool w16_word_char(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

// `<reg>, ptr [bp + <n>]`, whole: (reg, n).
std::optional<std::pair<std::string, std::int64_t>> w16_les_operand(std::string_view op) {
    const std::size_t comma = op.find(", ptr [bp + ");
    if (comma == std::string_view::npos || !op.ends_with("]") || comma == 0) return std::nullopt;
    const std::string_view reg = op.substr(0, comma);
    if (!std::all_of(reg.begin(), reg.end(), w16_word_char)) return std::nullopt;
    const std::size_t from = comma + 12;
    const auto n = w16_number(op.substr(from, op.size() - 1 - from));
    if (!n) return std::nullopt;
    return std::make_pair(std::string(reg), *n);
}

// How wide the original reads through the far pointer it takes as argument n: `les reg, [bp+N]`, then the first `es:[reg...]`
// through it. -> {a<n>: bytes}
std::map<std::string, std::int64_t> w16_far_argument_widths(ByteView code, std::int64_t start, std::int64_t end, bool far_fn) {
    const std::int64_t first = far_fn ? 6 : 4;   // (the first argument above the return address)
    std::map<std::string, std::int64_t> out;
    std::map<std::string, std::string> held;
    for (const describe::Insn& ins : describe::decode16(w16_slice(code, start, end), start, false)) {
        if (ins.mn == "les") {
            if (const auto operand = w16_les_operand(ins.op_str)) {
                const std::int64_t n = floor_div<std::int64_t>(operand->second - first, 2) + 1;
                if (n >= 1) held[operand->first] = "a" + std::to_string(n);
                continue;
            }
        }
        std::vector<std::string> registers;
        for (const auto& [reg, arg] : held) registers.push_back(reg);
        for (const std::string& reg : registers) {
            // `(byte|word|dword) ptr es:[<reg>` and then the end of the word
            std::size_t best = std::string::npos;
            std::int64_t width = 0;
            struct Width {
                const char* name;
                std::int64_t bytes;
            };
            constexpr Width kWidths[] = {{"byte", 1}, {"word", 2}, {"dword", 4}};
            for (const auto& [name, bytes] : kWidths) {
                const std::string needle = std::string(name) + " ptr es:[" + reg;
                for (std::size_t at = ins.op_str.find(needle); at != std::string::npos; at = ins.op_str.find(needle, at + 1)) {
                    const std::size_t after = at + needle.size();
                    if (after < ins.op_str.size() && w16_word_char(ins.op_str[after])) continue;
                    if (at < best) {
                        best = at;
                        width = bytes;
                    }
                    break;
                }
            }
            if (best != std::string::npos) {
                out.try_emplace(held.at(reg), width);
                held.erase(reg);
                continue;
            }
            // the register set again (`reg ,` at the start of the operands), or gone
            const std::string_view ops = text::ltrim(ins.op_str);
            const bool set_again = ops.starts_with(reg) && text::ltrim(ops.substr(reg.size())).starts_with(",");
            if (set_again || ins.mn == "call" || ins.mn == "lcall" || ins.mn == "ret" || ins.mn == "retf") held.erase(reg);
        }
    }
    return out;
}

// The offsets from BP of the argument words a function loads as far pointers: `les bx, [bp+6]` takes the word at +6 as an offset
// and the one above it as its segment.
std::set<std::int64_t> w16_far_loads(ByteView code, std::int64_t start, std::int64_t end) {
    std::set<std::int64_t> found;
    for (const describe::Insn& ins : describe::decode16(w16_slice(code, start, end), start, false)) {
        if (ins.mn != "les" && ins.mn != "lds") continue;
        const std::size_t at = ins.op_str.find("[bp + ");
        const std::size_t close = ins.op_str.find(']', at == std::string::npos ? 0 : at);
        if (at == std::string::npos || close == std::string::npos) continue;
        if (const auto n = w16_number(std::string_view(ins.op_str).substr(at + 6, close - at - 6))) found.insert(*n);
    }
    return found;
}

// Whether a function's prologue loads DS with its own data segment: `mov ax, DGROUP` then `mov ds, ax`, among its first instructions
// (before or after `enter`/`push bp`, saves).
bool w16_loads_dgroup(ByteView code, std::int64_t off, std::int64_t dgroup) {
    bool loaded = false;
    for (const describe::Insn& i : describe::decode16(w16_slice(code, off, off + 24), off, false)) {
        if (i.mn == "mov" && i.op_str == std::format("ax, 0x{:x}", dgroup)) {
            loaded = true;
        } else if (i.mn == "mov" && i.op_str == "ds, ax") {
            return loaded;
        } else if (!(i.mn == "push" || i.mn == "enter" || i.mn == "inc" || i.mn == "nop" || i.mn == "sub" || (i.mn == "mov" && i.op_str == "bp, sp"))) {
            return false;
        }
    }
    return false;
}

// Whether a function reaches its own data segment through ES alone (`mov bx, DGROUP` / `mov es, bx` / `and word ptr es:[44h], ...`) and never
// takes DS for anything: it works whatever DS its caller has. Its C reads the same data through DS, so it has to load DS itself (DIBENG's
// DIB_EndAccess, which the display drivers call with their own DS, tested and wrote the driver's data instead). One that calls a near function is
// left alone: that one may get its DS from the caller.
bool w16_reaches_dgroup_by_es(ByteView code, std::int64_t off, std::int64_t end, std::int64_t dgroup) {
    std::set<std::string> holding;   // the registers that hold the data segment's number
    bool reached = false;
    std::size_t pushes = 0, pops = 0;   // of DS: saved once and given back at each way out (pushed and not popped it is an argument)
    for (const describe::Insn& i : describe::decode16(w16_slice(code, off, end), off, false)) {
        const std::string& ops = i.op_str;
        const std::size_t comma = ops.find(", ");
        const std::string to = ops.substr(0, comma), from = comma == std::string::npos ? std::string() : ops.substr(comma + 2);
        if (i.mn == "call" || to == "ds" || from == "ds") {
            if (i.mn == "push") ++pushes;
            else if (i.mn == "pop") ++pops;
            else return false;
            continue;
        }
        if (const std::size_t at = ops.find('['); at != std::string::npos && i.mn != "lea") {
            const bool own_segment = at > 0 && ops[at - 1] == ':' && ops.find("ds:[") == std::string::npos;
            if (!own_segment && !ops.substr(at).starts_with("[bp")) return false;
        }
        if (i.mn == "mov" && from == std::format("0x{:x}", dgroup)) holding.insert(to);
        else if (i.mn == "mov" && to == "es" && holding.contains(from)) reached = true;
        else holding.erase(to);
    }
    return reached && pushes <= 1 && pops >= pushes;
}

// Does the function at `off` set up BP as its frame -- Windows' far prologue, `push bp / mov bp, sp`, or `enter`?
bool w16_keeps_frame(ByteView code, std::int64_t off) {
    const ByteView head = w16_slice(code, off, off + 3);
    auto is = [&](std::initializer_list<std::uint8_t> bytes) { return std::equal(head.begin(), head.end(), bytes.begin(), bytes.end()); };
    return describe::windows_far_prologue(code, off) || is({0x55, 0x8b, 0xec}) || is({0x55, 0x89, 0xe5}) || (!head.empty() && head[0] == 0xC8);
}

// ---- what the back end reports, as the library's documents ----------------------------------------------------------------

// One function to be written: the tuple (va, distance, model, seg, off, end, dgroup, known, by_selector, callee_pops, shared)
struct Item16 {
    Va va = 0;
    std::optional<std::string> distance, model;
    std::int64_t seg = 0, off = 0, end = 0;
    std::optional<Va> dgroup;
    std::optional<FunctionNotes> known;
    bool by_selector = false;
    bool framed_export = false;   // (framed by the far helper with the Windows prologue: describe::framed_by_windows_prologue)
    bool callee_pops = false;
    std::shared_ptr<const std::set<std::string>> register_callees;
    bool stack_apart = false;
    SelectorImports selector_values;
    OrderedMap<std::string, std::string> extra;   // what the module decided of it since ("frame_slots" ...): plans by key
    std::map<std::int64_t, std::string> code_places;   // ... and where its numbers are the code segment's data
    std::shared_ptr<const globals16::Table> ds_globals;   // the module's data-segment globals by name
    std::shared_ptr<const globals16::Arrays> ds_arrays;   // ... and its arrays
    std::shared_ptr<const structs16::Structs> structs;    // ... and the structures behind its tables
    std::shared_ptr<const structs16::ParamTypes> param_types;   // the SDK's parameter types of the imports called by prototype
    std::shared_ptr<const std::map<std::string, std::string>> result_types;   // the SDK's result types of the imports
    std::int64_t ds_size = 0;
    std::shared_ptr<const std::map<std::string, std::string>> import_names;   // {import symbol: its real name}
    std::shared_ptr<const calls16::Signatures> pascal_calls;                  // the imports called in the SDK's order
    std::shared_ptr<const calls16::ConstantName> constant_names;              // the SDK's names for the numbers they are called with
    std::shared_ptr<const calls16::Signatures> sdk_declared;                  // every import the SDK declares a Pascal function
    std::shared_ptr<const std::set<std::string>> called_inside;               // the functions the module's own code calls
    std::shared_ptr<const std::function<std::optional<std::string>(std::string_view, std::int64_t)>> result_names;   // ... and returns
};

// What writing one function came to: its text (none where the back end declines), its flags in the module, its notes as the back end
// may have changed them, and what its passes found for the module.
struct Written16 {
    Va va = 0;
    std::optional<std::string> text;
    std::set<std::string> flags;
    FunctionNotes known;
    ModuleFacts found;
    std::string open;   // what its L2 leaves open about memory: no C is written from a guess (docs/design/l2.md, "Reads and writes")
};

// One function's C written from its L2 document by the C back end, with what the module says of it (module_facts16).
Written16 w16_write(Services& services, const SegmentImages& images, const std::optional<SegmentImages>& asm_images, const Item16& item) {
    Written16 w;
    w.va = item.va;
    FunctionNotes known = item.known ? *item.known : FunctionNotes();
    const std::int64_t* returned = known.pointers.find("return");
    const bool far_return = returned != nullptr && *returned == 4;
    std::optional<ByteView> code;
    if (const auto it = images.find(item.seg); it != images.end()) code = ByteView(it->second);
    ModuleFacts facts = module_facts16(code, item.off, item.end, item.distance, item.model, item.dgroup, far_return, item.seg);
    if (item.framed_export) facts.exported = true;
    facts.selector_structs = item.by_selector;
    facts.callee_pops = item.callee_pops;
    if (item.register_callees) facts.register_callees = *item.register_callees;
    facts.stack_apart = item.stack_apart;
    facts.without_notes = true;   // (the module's C: no notes above a function)
    facts.selector_values = item.selector_values;
    facts.plans = item.extra;
    facts.code_places = item.code_places;
    facts.ds_globals = item.ds_globals;
    facts.ds_arrays = item.ds_arrays;
    facts.structs = item.structs;
    facts.param_types = item.param_types;
    facts.result_types = item.result_types;
    facts.ds_size = item.ds_size;
    facts.import_names = item.import_names;
    facts.pascal_calls = item.pascal_calls;
    facts.constant_names = item.constant_names;
    facts.sdk_declared = item.sdk_declared;
    facts.called_inside = item.called_inside;
    facts.result_names = item.result_names;
    if (known.l2 != nullptr && !known.placed) {   // (as the machine code gave it: a pass's own nodes carry what the pass made them from)
        const translate::l2::MemoryFacts memory = translate::l2::memory_facts(known.l2);
        if (!memory.open.empty()) {
            w.open = std::format("{} of its {} reads and writes: {}", memory.open.size(), memory.reads + memory.writes, translate::l2::to_text(memory.open.front().open));
            w.known = std::move(known);
            return w;
        }
    }
    w.text = services.c_from_l2(std::nullopt, known, asm_images, &facts);
    if (known.from_l2) {
        w.found = facts;
        w.found.path = ModuleFacts::Path::Win16;
        // (the facts it was given, when the back end wrote it: flags() reads those)
        const translate::ctree::Given given = given_of(facts);
        w.flags = services.library().flags(internal::document_json(known), facts.left ? &given : nullptr);
    }
    w.known = std::move(known);
    return w;
}

const std::string kNoL2 = "it has no L2";

}  // namespace

std::optional<std::string> text_of_segment(ByteView segment, std::int64_t at) {
    const auto start = static_cast<std::size_t>(at);
    if (at < 0 || start >= segment.size() || (start != 0 && segment[start - 1] != 0)) return std::nullopt;
    std::string out;
    for (std::size_t p = start; p < segment.size(); ++p) {
        const std::uint8_t c = segment[p];
        if (c == 0) return out.empty() && at == 0 ? std::nullopt : std::optional(out);
        if (!((c >= 0x20 && c < 0x7F) || c == '\t' || c == '\r' || c == '\n')) return std::nullopt;
        out += static_cast<char>(c);
    }
    return std::nullopt;
}

std::string with_named_texts(std::string text, const std::map<std::int64_t, ByteView>& segments, std::set<std::pair<std::int64_t, std::int64_t>>& named) {
    static constexpr std::string_view kBefore = "((uint2)((uint4)(void __far *)codebreaker_segment_", kAfter = " >> 16))";
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    for (std::size_t at = text.find(kBefore); at != std::string::npos; at = text.find(kBefore, at + 1)) {
        std::size_t p = at + kBefore.size();
        const std::size_t digits = p;
        while (p < text.size() && std::isdigit(static_cast<unsigned char>(text[p])) != 0) ++p;
        const auto number = text::parse_int<std::int64_t>(std::string_view(text).substr(digits, p - digits), 10);
        if (!number || !std::string_view(text).substr(p).starts_with(kAfter)) continue;
        const auto segment = segments.find(*number);
        if (segment == segments.end()) continue;
        const std::size_t end = p + kAfter.size();
        // the number: behind the segment in a far pointer, else before it
        std::size_t from = 0, to = 0;
        if (std::string_view(text).substr(0, at).ends_with("MK_FP(") || std::string_view(text).substr(0, at).ends_with("CONCAT22(")) {
            from = end;
            if (from >= text.size() || text[from] != ',') continue;
            ++from;
            while (from < text.size() && text[from] == ' ') ++from;
            to = from;
            while (to < text.size() && word(text[to])) ++to;
            if (to >= text.size() || text[to] != ')') continue;
        } else {
            if (at == 0 || text[at - 1] != ',') continue;
            to = at - 1;
            from = to;
            while (from > 0 && word(text[from - 1])) --from;
            if (from == 0 || (text[from - 1] != '(' && text[from - 1] != ',')) continue;
        }
        const std::string_view written = std::string_view(text).substr(from, to - from);
        const auto offset = written.starts_with("0x") ? text::parse_int<std::int64_t>(written.substr(2), 16) : text::parse_int<std::int64_t>(written, 10);
        if (!offset || !text_of_segment(segment->second, *offset)) continue;
        named.emplace(*number, *offset);
        const std::string name = std::format("text_{}_{:04x}", *number, *offset);
        text.replace(from, to - from, name);
        if (from < at) at = at + name.size() - (to - from);
    }
    return text;
}

// ---- what the module says of a function ----------------------------------------------------------------------------------

ModuleFacts module_facts16(std::optional<ByteView> code, std::int64_t off, std::int64_t end, const std::optional<std::string>& distance,
                           const std::optional<std::string>& model, const std::optional<Va>& dgroup, bool far_return,
                           const std::optional<std::int64_t>& seg) {
    ModuleFacts f;
    f.path = ModuleFacts::Path::Win16;
    f.have_code = code.has_value();
    f.distance = distance;
    f.model = model;
    f.far_return = far_return;
    if (seg) f.selector = core16::selector(*seg);
    if (code) {
        f.widths_far = w16_far_argument_widths(*code, off, end, true);
        f.widths_near = w16_far_argument_widths(*code, off, end, false);
        f.loads = w16_far_loads(*code, off, end);
        const ByteView head = w16_slice(*code, off, off + 3);
        auto is = [&](std::initializer_list<std::uint8_t> bytes) { return std::equal(head.begin(), head.end(), bytes.begin(), bytes.end()); };
        f.exported = is({0x8c, 0xd8, 0x90}) || is({0x1e, 0x58, 0x90});   // mov ax, ds / nop (either encoding)
        f.loadds = dgroup && (w16_loads_dgroup(*code, off, *dgroup) || w16_reaches_dgroup_by_es(*code, off, end, *dgroup));
    }
    return f;
}

// ---- the module ----------------------------------------------------------------------------------------------------------

namespace {

constexpr Va kFirstInstruction = 3;   // the bytes of `mov ax, DGROUP`, which Windows writes over an exported function's first three

// A 16-bit module being made compilable: each step of compilable16 reads what the steps before it decided, and adds what it decides, to these.
struct Compile16 {
    Services& services;
    const std::filesystem::path& module;
    const Policy& policy;
    const translate::native_l2::Library& library;
    Decompiled16 dec;
    OrderedMap<std::string, std::string> texts;
    std::map<Va, std::string> by_va;
    describe::NeDescription& d;
    Module16 m;
    std::map<Va, std::int64_t> sizes;
    std::vector<StructNote> struct_notes;      // the structures the decompiler recovered
    std::vector<std::string> selector_structs; // ... and those a segment holds
    bool by_selector = false;                  // (with structures)
    std::map<Va, std::int64_t> elems;          // ... a pointer's -> bytes of what it points at
    std::map<Va, std::int64_t> ends;
    std::map<std::string, std::optional<std::string>> distance;
    std::map<std::string, std::string> model_of;
    std::vector<std::vector<std::string>> functions_said;
    std::optional<Va> dgroup;
    SegmentImages images;
    std::optional<SegmentImages> asm_images;
    std::set<Va> callee_pops;
    std::shared_ptr<const globals16::Table> ds_globals;
    std::shared_ptr<const globals16::Arrays> ds_arrays;
    std::int64_t ds_size = 0;
    std::shared_ptr<const std::map<std::string, std::string>> import_names;
    std::shared_ptr<const calls16::Signatures> pascal_calls;
    std::shared_ptr<const calls16::Signatures> sdk_declared;
    std::shared_ptr<const std::set<std::string>> called_inside;
    std::shared_ptr<const structs16::ParamTypes> param_types;
    std::shared_ptr<const std::map<std::string, std::string>> result_types;
    std::shared_ptr<const structs16::Structs> structs;
    std::shared_ptr<const calls16::ConstantName> constant_names;
    std::shared_ptr<const std::function<std::optional<std::string>(std::string_view, std::int64_t)>> result_names;
    std::vector<Item16> items;
    std::vector<Written16> written;
    std::map<std::string, std::set<std::string>> flags_of;
    std::map<std::string, ModuleFacts> found_of;
    translate::ctree::Plans plan;   // what the module decides for each function from what writing them all found
    std::map<std::string, std::map<std::int64_t, std::string>> code_places;   // ... of its numbers that are code segment data
    internal::CodeData cd;
    SharedSelectorStructs shared;
    std::set<std::int64_t> data_bytes;   // (the data segment's bytes a far address was written as: g_01e0)
    std::set<std::int64_t> other_data;
    std::map<Va, std::string> byte_functions;   // (whose first instruction some function reads as bytes)
    std::vector<NamesUsed> used;
    std::set<std::string> called;
    std::vector<std::string> macros;
    std::set<std::pair<std::int64_t, std::int64_t>> text_names;   // the texts of other data segments the functions name: segment, offset
    std::vector<std::string> decls;
    std::vector<std::string> intrinsics;

    Compile16(Services& s, const std::filesystem::path& module_path, const std::optional<std::filesystem::path>& outdir, const Policy& p)
        : services(s), module(module_path), policy(p), library(s.library()), dec(s.decompile16(module_path, outdir)), texts(std::move(dec.texts)),
          by_va(std::move(dec.by_va)), d(*dec.description) {}

    // The module's functions as the description places them: where each stops, near or far, and the model each is written in.
    void describe_functions();
    // Each function's C is written from its L2 document by the C back end, with what the module says of it (the back end's passes on the tree, its heading as the description and its instructions give it).
    void read_assembly();
    // The functions whose calls through pointers remove nothing themselves: the callee does.
    void find_callee_pops();
    // The data segment's globals and their arrays.
    void decide_globals();
    // The imports the SDK declares as Pascal functions, called the SDK's way where every call of the module fits the prototype.
    void decide_imports();
    // The structures behind the data segment's tables of handles, and the names the calls are written with.
    void decide_structs();
    // What the module says that every function is written with.
    void make_items();
    // Every function written; the imports a call did not fit are then called as before, and the functions written again.
    void write_functions();
    // What writing each function found; a function the C back end could not write stays a function of the module.
    void collect_written();
    // A function the decompiler could not make stays a function of the module: a body that says so.
    void stub_unmade();
    // Helpers that work in their caller's frame: its places passed to them (backends/c.caller_frame_plan).
    void plan_frames();
    // The module's own segments as values, where the function's code holds a loader fix-up for one.
    void plan_segments();
    // The data a function reads through CS from beside its code: by name, in its own code segment.
    void plan_code_data();
    // The structures of global selectors: one for the module where every function's fields agree, else each function's own.
    void plan_selector_structs();
    // The functions the plan names, written again with it.
    void write_planned();
    // Each function's text, flags and notes into the module, and the sizes of the globals the functions name.
    void collect_texts();
    // What the functions name and call, as each was written (backends/c._names_used), and the imports among them.
    void collect_imports();
    // The globals the decompiler names by address, as macros: in the data segment, in another segment, or through a selector.
    void declare_globals();
    // The segments, the imports used for their value, the SDK's constants and the imports as declarations.
    void declare_imports();
    // Each function declared: with its parameters where every call agrees with its definition.
    void declare_functions();
    // The helpers the code calls, which the module defines.
    void collect_intrinsics();
    // The module's header: the helpers, the macros, the records something written still names, the declarations.
    void write_header();
    void plan_update(const std::string& name, const OrderedMap<std::string, std::string>& extra);
    Module16 run();
};

// The module's functions as the description places them: where each stops, near or far, and the model each is written in.
void Compile16::describe_functions() {
    // the module made: one L2 Module, each function a MethodDecl with its C, and what the 16-bit build needs said of the module
    // beside it
    m.made = translate::l2::Made(text::lower(module.filename().string()), "");
    m.description = dec.description;
    m.arena = dec.arena;
    for (const auto& [va, place] : d.where_map) m.where.emplace(va, place);
    by_selector = services.recovers_structures(d) && policy.selector_structs;   // (with structures)
    std::map<std::int64_t, std::vector<std::pair<std::int64_t, Va>>> starts;   // where each function's code stops: at the next one
    for (const auto& [va, place] : d.where_map) starts[place.seg].emplace_back(place.off, va);
    for (auto& [seg, list] : starts) {
        std::sort(list.begin(), list.end());
        const auto image = d.images.find(seg);
        const std::int64_t image_size = image == d.images.end() ? 0 : static_cast<std::int64_t>(image->second.size());
        for (std::size_t k = 0; k < list.size(); ++k) ends[list[k].second] = k + 1 < list.size() ? list[k + 1].first : image_size;
    }
    // each function's model as the description gives it: near or far is how it returns, and the C must say it (the decompiler leaves
    // the convention out of a head whose result is a pointer -- and in the medium model an unmarked function is far)
    functions_said = d.records({"F"});
    for (const std::vector<std::string>& parts : functions_said) {
        if (parts.size() <= 4) continue;
        distance[parts[2]] = parts[4].ends_with("far") ? std::optional<std::string>("far") : parts[4].ends_with("near") ? std::optional<std::string>("near") : std::nullopt;
        if (conventions::mentions(parts[4], conventions::Convention::Stdcall) || conventions::mentions(parts[4], conventions::Convention::Cdecl)) model_of[parts[2]] = parts[4];
    }
    if (d.data_segment != 0) dgroup = core16::selector(d.data_segment);
    images = d.images;
}

// Each function's C is written from its L2 document by the C back end, with what the module says of it (the back end's passes on the tree, its heading as the description and its instructions give it).
void Compile16::read_assembly() {
    // Each function's C written from its L2 document by the C back end, with what the module says of it (the back end's passes on the
    // tree, its heading as the description and its instructions give it)
    if (services.tree_images()) asm_images = services.segment_images(d);
}

// The functions whose calls through pointers remove nothing themselves: the callee does.
void Compile16::find_callee_pops() {
    // the functions whose calls through pointers remove nothing themselves: the callee does (the arguments are listed in stack order, so
    // __stdcall lays them out as the original pushed them). Each call is kept by its own place -- the function the description named
    // for it may since have been found to be two: the call belongs to the one that holds it, of every function the module will have
    // (those the decompiler could not make among them)
    std::vector<Va> sites;
    for (const std::vector<std::string>& parts : d.records({"O"}))
        if (parts.size() > 4 && parts[4].starts_with("__stdcall")) sites.push_back(*text::parse_int<Va>(parts[1], 16));
    std::set<Va> start_set;
    for (const auto& [va, name] : by_va) start_set.insert(va);
    for (const std::vector<std::string>& parts : functions_said) {
        const Va va = *text::parse_int<Va>(parts[1], 16);
        if (!by_va.contains(va) && !texts.contains(parts[2]) && d.where_map.contains(va)) start_set.insert(va);
    }
    const std::vector<Va> all_starts(start_set.begin(), start_set.end());
    for (const Va site : sites) {
        const auto after = std::upper_bound(all_starts.begin(), all_starts.end(), site);
        if (after == all_starts.begin()) continue;
        const Va start = *(after - 1);
        if ((start >> 16) == (site >> 16)) callee_pops.insert(start);
    }
}

// The data segment's globals and their arrays.
void Compile16::decide_globals() {
    // the data segment's globals: each offset every function reads and writes as one type is a variable (globals16)
    if (const auto data = d.images.find(d.data_segment); d.data_segment != 0 && data != d.images.end()) {
        globals16::Uses uses;
        for (const auto& [va, name] : by_va)
            if (const auto it = d.notes.find(name); it != d.notes.end() && it->second.l2 != nullptr)
                globals16::collect(translate::l2::to_json(*it->second.l2), uses);
        ds_globals = std::make_shared<const globals16::Table>(globals16::decide(uses, static_cast<std::int64_t>(data->second.size())));
        // ... and its arrays: g_0010[i]
        globals16::TableUses tables;
        for (const auto& [va, name] : by_va)
            if (const auto it = d.notes.find(name); it != d.notes.end() && it->second.l2 != nullptr)
                globals16::collect_tables(translate::l2::to_json(*it->second.l2), tables);
        ds_size = static_cast<std::int64_t>(data->second.size());
        ds_arrays = std::make_shared<const globals16::Arrays>(globals16::decide_tables(tables, ds_size, *ds_globals));
    }
}

// The imports the SDK declares as Pascal functions, called the SDK's way where every call of the module fits the prototype.
void Compile16::decide_imports() {
    import_names = std::make_shared<const std::map<std::string, std::string>>(d.import_names);
    // the imports the SDK declares as Pascal functions, called the SDK's way where every call of the module fits the prototype (calls16)
    {
        std::set<std::string> called_by_name;
        for (const auto& [va, name] : by_va)
            if (const auto it = d.notes.find(name); it != d.notes.end() && it->second.l2 != nullptr)
                farptr16::callees(translate::l2::to_json(*it->second.l2), called_by_name);
        called_inside = std::make_shared<const std::set<std::string>>(std::move(called_by_name));
    }
    {
        std::set<std::string> by_value;
        for (const auto& [va, import] : d.selector_imports) by_value.insert(import.symbol);
        calls16::Signatures known;
        for (const auto& [symbol, declared] : d.import_declared)
            if (!declared.varargs && !d.caller_cleaned.contains(symbol) && !by_value.contains(symbol))
                if (std::optional<calls16::Signature> sig = calls16::signature(declared.parameters)) known.emplace(symbol, std::move(*sig));
        calls16::Uses uses;
        if (!known.empty())
            for (const auto& [va, name] : by_va)
                if (const auto it = d.notes.find(name); it != d.notes.end() && it->second.l2 != nullptr) {
                    Json doc = translate::l2::to_json(*it->second.l2);
                    farptr16::merge_parameters(doc, &known, called_inside.get());   // (as the function will be written: its far pointer parameters one)
                    calls16::collect(doc, known, uses);
                }
        sdk_declared = std::make_shared<const calls16::Signatures>(known);
        pascal_calls = std::make_shared<const calls16::Signatures>(calls16::decide(known, uses));
    }
    // (the prototypes' parameter types of the imports called the SDK's way, which the calls are then in the order of)
    if (pascal_calls) {
        structs16::ParamTypes params;
        for (const auto& [symbol, sig] : *pascal_calls)
            if (const auto declared_at = d.import_declared.find(symbol); declared_at != d.import_declared.end()) {
                std::vector<std::string> types;
                for (const auto& [type, pname] : declared_at->second.parameters) types.push_back(type);
                params.emplace(symbol, std::move(types));
            }
        param_types = std::make_shared<const structs16::ParamTypes>(std::move(params));
    }
    {   // (the result types the SDK declares the imports with, whatever order they are called in: locals16::types)
        std::map<std::string, std::string> results;
        for (const auto& [symbol, declared] : d.import_declared)
            if (!declared.returns.empty()) results.emplace(symbol, declared.returns);
        result_types = std::make_shared<const std::map<std::string, std::string>>(std::move(results));
    }
}

// The structures behind the data segment's tables of handles, and the names the calls are written with.
void Compile16::decide_structs() {
    // the structures behind the data segment's tables of handles, from each function as it will be written up to them (structs16)
    if (ds_arrays && !ds_arrays->empty()) {
        structs16::Uses fields;
        const structs16::ParamTypes params = param_types ? *param_types : structs16::ParamTypes();
        for (const auto& [va, name] : by_va)
            if (const auto it = d.notes.find(name); it != d.notes.end() && it->second.l2 != nullptr) {
                Json doc = translate::l2::to_json(*it->second.l2);
                if (ds_globals) {
                    globals16::fold_pointers(doc);
                    globals16::name(doc, *ds_globals);
                }
                globals16::name_tables(doc, *ds_arrays, ds_size);
                farptr16::merge_parameters(doc, sdk_declared.get(), called_inside.get());
                calls16::order(doc, *pascal_calls);   // (as the function will be written: the calls in the SDK's order)
                farptr16::join(doc);
                structs16::collect(doc, d.import_names, fields, &params);
            }
        structs = std::make_shared<const structs16::Structs>(structs16::decide(fields));
    }
    constant_names =
        d.constant_of ? std::make_shared<const calls16::ConstantName>(d.constant_of) : nullptr;
    result_names =
        d.result_of ? std::make_shared<const std::function<std::optional<std::string>(std::string_view, std::int64_t)>>(d.result_of) : nullptr;
}

// What the module says that every function is written with.
void Compile16::make_items() {
    auto register_callees = std::make_shared<std::set<std::string>>();
    for (const std::vector<std::string>& parts : d.records({"F"}))
        if (parts.size() > 4 && parts[4].starts_with("__fastcall16")) register_callees->insert(parts[2]);
    for (const auto& [va, name] : by_va) {
        const SegOff place = d.where_map.at(va);
        Item16 item;
        item.va = va;
        if (const auto it = distance.find(name); it != distance.end()) item.distance = it->second;
        if (const auto it = model_of.find(name); it != model_of.end()) item.model = it->second;
        item.seg = place.seg;
        item.off = place.off;
        item.end = ends.contains(va) ? ends[va] : item.off;
        item.dgroup = dgroup;
        if (const auto it = d.notes.find(name); it != d.notes.end()) item.known = it->second;
        item.by_selector = by_selector;
        if (const auto it = d.segment_bytes.find(place.seg); it != d.segment_bytes.end()) item.framed_export = describe::framed_by_windows_prologue(it->second, place.off);
        item.callee_pops = callee_pops.contains(va);
        item.register_callees = register_callees;
        item.stack_apart = d.library;
        item.selector_values = d.selector_imports;   // what the module says that every function is written with: its imports used for their value
        item.ds_globals = ds_globals;
        item.ds_arrays = ds_arrays;
        item.structs = structs;
        item.param_types = param_types;
        item.result_types = result_types;
        item.ds_size = ds_size;
        item.import_names = import_names;
        item.pascal_calls = pascal_calls;
        item.constant_names = constant_names;
        item.sdk_declared = sdk_declared;
        item.called_inside = called_inside;
        item.result_names = result_names;
        items.push_back(std::move(item));
    }
}

// Every function written; the imports a call did not fit are then called as before, and the functions written again.
void Compile16::write_functions() {
    written = std::vector<Written16>(items.size());
    parallel::parallel_for(items.size(), [&](std::size_t i) { written[i] = w16_write(services, images, asm_images, items[i]); });
    {
        // (an import a call did not fit, as the function's tree came to be written, is called as before by every function: written again)
        std::set<std::string> misfits;
        for (const Written16& w : written) misfits.insert(w.found.pascal_misfits.begin(), w.found.pascal_misfits.end());
        if (!misfits.empty()) {
            calls16::Signatures fewer = *pascal_calls;
            for (const std::string& s : misfits) fewer.erase(s);
            pascal_calls = std::make_shared<const calls16::Signatures>(std::move(fewer));
            for (Item16& item : items) item.pascal_calls = pascal_calls;
            if (param_types) {   // (and their parameters' types are no more the order the calls are written in)
                structs16::ParamTypes fewer_types = *param_types;
                for (const std::string& s : misfits) fewer_types.erase(s);
                param_types = std::make_shared<const structs16::ParamTypes>(std::move(fewer_types));
                for (Item16& item : items) item.param_types = param_types;
            }
            parallel::parallel_for(items.size(), [&](std::size_t i) { written[i] = w16_write(services, images, asm_images, items[i]); });
        }
    }
}

// What writing each function found; a function the C back end could not write stays a function of the module.
void Compile16::collect_written() {
    // A function the decompiler could not make stays a function of the module: a body that says so, which the build replaces by the
    // function's own instructions where it was written in assembly, and otherwise reports as not rebuilt (failed). So is one whose C
    // the back end could not write from its L2 -- an Unsupported node, where the core's PrintL2 has no node yet (GDI's sub_22_0B96).
    const std::map<Va, std::string> first_by_va = by_va;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const Va va = items[i].va;
        const std::string& name = first_by_va.at(va);
        Written16& wr = written[i];
        for (const Interrupt& in : wr.found.interrupts) m.interrupts.insert(in);
        found_of[name] = wr.found;
        d.notes[name] = wr.known;
        if (!wr.text) {
            m.failed[name] = !wr.open.empty() ? wr.open : wr.known.l2 != nullptr ? "its C could not be written from L2" : kNoL2;
            texts.erase(name);
            by_va.erase(va);
        } else {
            texts.insert_or_assign(name, *wr.text);
            flags_of[name] = wr.flags;
        }
    }
}

// A function the decompiler could not make stays a function of the module: a body that says so.
void Compile16::stub_unmade() {
    for (const std::vector<std::string>& parts : functions_said) {
        const Va va = *text::parse_int<Va>(parts[1], 16);
        const std::string& name = parts[2];
        if (by_va.contains(va) || texts.contains(name) || !d.where_map.contains(va)) continue;
        const std::string model = (parts.size() > 4 && parts[4] != "inline") ? parts[4] : "__cdecl16near";
        const SegOff place = d.where_map.at(va);
        std::optional<ByteView> code;
        if (const auto it = images.find(place.seg); it != images.end()) code = ByteView(it->second);
        ModuleFacts facts = module_facts16(code, place.off, ends.contains(va) ? ends[va] : place.off, std::nullopt, std::nullopt, dgroup, false, place.seg);
        if (const auto it = d.segment_bytes.find(place.seg); it != d.segment_bytes.end() && describe::framed_by_windows_prologue(it->second, place.off)) facts.exported = true;
        const std::optional<conventions::Parsed> parsed = conventions::parse(model);
        const bool far = parsed && parsed->distance == conventions::Distance::Far &&
                         (parsed->convention == conventions::Convention::Stdcall || parsed->convention == conventions::Convention::Cdecl);
        std::vector<std::string> words{model};
        if (far && facts.exported) words.push_back("__export");
        if (facts.loadds) words.push_back("__loadds");
        texts.insert_or_assign(name, "xunknown2 " + text::join(words, " ") + " " + name + "()\n{\n  /* the decompiler could not make this function */\n  return 0;\n}");
        const std::string head = "xunknown2 " + text::join(words, " ") + " " + name;   // (its heading, as the back end reports one)
        ModuleFacts found;
        Heading h;
        h.params = Heading::Params{head, {}};
        h.declaration = head + "();";
        h.fastcall = conventions::mentions(head, conventions::Convention::Fastcall);
        found.heading = h;
        found_of[name] = found;
        std::set<std::string> flags;
        if (far && facts.exported) flags.insert("exported_prologue");
        // (its distance alone: NETDI's segment of strings, read as code, is one that takes registers -- far all the same)
        if (!parsed || parsed->distance != conventions::Distance::Far) flags.insert("near");
        flags_of[name] = flags;
        by_va[va] = name;
        m.failed.try_emplace(name, "the decompiler could not make it");
    }
}

// Helpers that work in their caller's frame: its places passed to them (backends/c.caller_frame_plan).
void Compile16::plan_frames() {
    // helpers that work in their caller's frame: its places passed to them -- what the module decides from what writing each function
    // found (backends/c.caller_frame_plan), and the functions it names written again with it
    OrderedMap<std::string, bool> frames;
    for (const auto& [va, name] : by_va) {
        bool keeps = false;
        if (const auto place = d.where_map.find(va); place != d.where_map.end()) {
            const auto image = d.images.find(place->second.seg);
            keeps = image != d.images.end() && w16_keeps_frame(image->second, place->second.off);
        }
        frames.insert_or_assign(name, keeps);
    }
    OrderedMap<std::string, std::optional<std::string>> reports;
    for (const auto& [name, text] : texts) {
        const auto f = found_of.find(name);
        const std::string* frame = f == found_of.end() ? nullptr : f->second.plans.find("frame");
        reports.insert_or_assign(name, frame != nullptr ? std::optional<std::string>(*frame) : std::nullopt);
    }
    plan = library.caller_frame_plan(reports, frames);
}

// One function's entry of the plan: what the module decides for it, from what writing them all found.
void Compile16::plan_update(const std::string& name, const OrderedMap<std::string, std::string>& extra) {
    OrderedMap<std::string, std::string>& current = plan[name];
    for (const auto& [key, value] : extra) current.insert_or_assign(key, value);
}

// The module's own segments as values, where the function's code holds a loader fix-up for one.
void Compile16::plan_segments() {
    // ... and the module's own segments as values, where the function's code holds a loader fix-up for one (backends/c._segment_values:
    // which function is far is known once each is written)
    {
        translate::ctree::SegmentPlanInput in;
        for (const auto& [va, name] : by_va) in.functions.emplace_back(va, name);
        for (const auto& [name, flags] : flags_of)
            if (flags.contains("near")) in.near.insert(name);
        for (const auto& [va, place] : d.where_map) in.where.emplace(va, std::pair{place.seg, place.off});
        for (const auto& [seg, list] : internal::selector_sites(module)) in.sites.emplace(seg, list);
        for (const auto& [seg, length] : d.code) in.code.push_back(seg);
        in.data_segment = d.data_segment;
        for (const auto& [seg, list] : in.sites) {
            const auto image = d.images.find(seg);
            if (image == d.images.end()) continue;
            std::map<std::int64_t, std::int64_t> function_at;   // offset -> address
            for (const auto& [va, place] : d.where_map)
                if (place.seg == seg) function_at.emplace(place.off, va);
            std::set<std::int64_t> sets_ds;
            for (const auto& [at, target] : list) {
                const auto after = function_at.upper_bound(at);
                if (target != d.data_segment || after == function_at.begin()) continue;
                const Bytes& code = image->second;
                const std::int64_t va = std::prev(after)->second;
                // mov ax, DGROUP / mov ds, ax
                const auto k = static_cast<std::size_t>(at);
                if (k >= 1 && k + 3 < code.size() && code[k - 1] == 0xB8 && code[k + 2] == 0x8E && code[k + 3] == 0xD8) sets_ds.insert(va);
                else in.data_as_value.insert(va);
            }
            for (const std::int64_t va : sets_ds) in.data_as_value.erase(va);
        }
        for (const auto& [seg, bytes] : d.images)
            if (!d.code.contains(seg) && seg != d.data_segment) in.other_data.insert(seg);
        in.first_selector = core16::kFirstSelector;
        for (const auto& [name, extra] : library.segment_plan(in)) plan_update(name, extra);
    }
}

// The data a function reads through CS from beside its code: by name, in its own code segment.
void Compile16::plan_code_data() {
    // ... and the data a function reads through CS from beside its code: by name, in its own code segment (backends/c._code_segment_reads
    // finds the numbers, code_segment_data lays it out)
    if (policy.code_data) {
        std::vector<std::pair<std::string, const CodeReads*>> read_reports;
        std::map<std::string, std::optional<SegOff>> where16;
        for (const auto& [va, name] : by_va) {
            const auto f = found_of.find(name);
            read_reports.emplace_back(name, f != found_of.end() && f->second.code_reads ? &*f->second.code_reads : nullptr);
            const auto place = d.where_map.find(va);
            where16[name] = place == d.where_map.end() ? std::nullopt : std::optional<SegOff>(place->second);
        }
        cd = internal::code_segment_data(read_reports, where16, d, module);
    }
    for (const auto& [name, places] : cd.plan) {   // (the functions written again with them)
        code_places[name] = places;
        plan[name];
    }
}

// The structures of global selectors: one for the module where every function's fields agree, else each function's own.
void Compile16::plan_selector_structs() {
    // ... and the structures of global selectors: one for the module where every function's fields agree, else each function's own --
    // its uses then written by that name (backends/c._selector_structs, given "selector_renames")
    std::map<std::string, std::map<std::string, std::map<std::int64_t, std::string>>> shared_selectors;
    for (const auto& [va, name] : by_va) {
        const auto f = found_of.find(name);
        if (f == found_of.end()) continue;
        for (const auto& [structure, per] : f->second.selector_shared)
            for (const auto& [function, fields] : per) shared_selectors[structure][function] = fields;   // (.update)
    }
    shared = shared_selector_structs(library, shared_selectors);
    for (const auto& [function, names] : shared.renames) {
        Json renames = Json::object();
        for (const auto& [name, own] : names) renames[name] = own;
        plan_update(function, OrderedMap<std::string, std::string>{{"selector_renames", renames.dump()}});
    }
}

// The functions the plan names, written again with it.
void Compile16::write_planned() {
    std::map<std::string, const Item16*> item_of;
    for (const Item16& item : items)
        if (const auto it = by_va.find(item.va); it != by_va.end()) item_of[it->second] = &item;
    for (const auto& [name, extra] : plan) {
        const auto it = item_of.find(name);
        if (it == item_of.end()) continue;
        Item16 again = *it->second;
        again.extra.clear();
        const auto places = code_places.find(name);
        again.code_places = places != code_places.end() ? places->second : std::map<std::int64_t, std::string>();
        for (const auto& [key, value] : extra) again.extra.insert_or_assign(key, value);   // dict(shared, **extra)
        if (const auto notes = d.notes.find(name); notes != d.notes.end() && again.known) again.known->l2 = notes->second.l2;
        Written16 wr = w16_write(services, images, asm_images, again);
        if (!wr.text) continue;
        texts.insert_or_assign(name, *wr.text);
        found_of[name] = wr.found;
        d.notes[name] = wr.known;
    }
}

// Each function's text, flags and notes into the module, and the sizes of the globals the functions name.
void Compile16::collect_texts() {
    const std::vector<Va> final_vas = [&] {
        std::vector<Va> v;
        for (const auto& [va, name] : by_va) v.push_back(va);
        return v;
    }();
    for (const Va va : final_vas) {
        const auto known = d.notes.find(by_va.at(va));
        if (known == d.notes.end()) continue;
        for (const core16::GlobalNote& g : known->second.globals) {
            const auto have = sizes.find(g.address);
            sizes[g.address] = g.bytes <= 4 ? std::max<std::int64_t>(have == sizes.end() ? 0 : have->second, g.bytes) : (have == sizes.end() ? 2 : have->second);
            if (g.elem == 1 || g.elem == 2 || g.elem == 4) elems[g.address] = g.elem;
        }
    }
    std::set<std::string> read_as_bytes;
    std::map<std::int64_t, ByteView> beside;   // (the module's other data segments, whose texts are named)
    for (const auto& [seg, bytes] : d.images)
        if (!d.code.contains(seg) && seg != d.data_segment) beside.emplace(seg, bytes);
    for (const Va va : final_vas) {
        const std::string& name = by_va.at(va);
        std::map<Va, std::int64_t> own;   // {a global: the bytes of it this function uses}
        if (const auto known = d.notes.find(name); known != d.notes.end())
            for (const core16::GlobalNote& g : known->second.globals) own[g.address] = std::max<std::int64_t>(own[g.address], g.bytes);
        // (a word of a long another function uses whole: passed as the long it is declared as, COMPOBJ's CallObjectInWOW pushed four bytes for two)
        const auto narrower = [&](std::string_view prefix, std::uint32_t address) -> std::optional<std::string> {
            const auto used_here = own.find(address);
            if (used_here == own.end() || used_here->second <= 0 || used_here->second >= sizes.at(address) || prefix == "pc") return std::nullopt;
            const bool near = (address >> 16) == 0 || core16::where(address).seg == static_cast<std::uint32_t>(d.data_segment);
            return internal::global_type16(prefix, used_here->second, std::nullopt) + (near ? " *" : " __far *");
        };
        const std::string plain = with_split_parameters(with_interrupt_local(std::string(text::trim(texts.at(name)))));
        const std::string body = with_named_texts(with_narrower_globals(
            with_function_bytes(plain, [&](std::string_view word) { return texts.contains(std::string(word)); }, read_as_bytes), narrower), beside, text_names);
        const auto f = found_of.find(name);
        const ModuleFacts found = f != found_of.end() ? f->second : ModuleFacts();
        const FunctionNotes known = d.notes.contains(name) ? d.notes.at(name) : FunctionNotes();
        struct_notes.insert(struct_notes.end(), known.structs.begin(), known.structs.end());
        if (const auto fl = flags_of.find(name); fl != flags_of.end()) {
            for (const std::string& flag : fl->second) {
                if (flag == "near") m.near.insert(name);
                else if (flag == "wide") m.wide.insert(name);
                else if (flag == "novalue") m.novalue.insert(name);
                else if (flag == "exported_prologue") m.exported_prologue.insert(name);
                else throw InternalError("the C back end reports a flag the module has no place for: " + flag);
            }
        }
        selector_structs.insert(selector_structs.end(), found.selector_decls.begin(), found.selector_decls.end());
        m.made.add(name, body, static_cast<std::uint64_t>(va));
        if (!found.local_names.empty()) m.local_names[name] = found.local_names;
        if (!found.local_types.empty()) m.local_types[name] = found.local_types;
        data_bytes.insert(found.data_bytes_named.begin(), found.data_bytes_named.end());
        for (const std::string& c : found.constants_named)
            if (const auto v = d.constant_value ? d.constant_value(c) : std::nullopt) m.constants[c] = *v;
        // (an import's value used bare is the import: backends/c._selector_imports)
        for (const auto& [import, how] : found.selector_imports) m.selector_imports[import] = how;
    }
    for (const Va va : final_vas)
        if (read_as_bytes.contains(by_va.at(va))) byte_functions[va] = by_va.at(va);
    for (const auto& [seg, bytes] : d.images)
        if (!d.code.contains(seg) && seg != d.data_segment) other_data.insert(seg);
    m.code_data = cd.defs;
    m.code_reads = cd.report;
}

// What the functions name and call, as each was written (backends/c._names_used), and the imports among them.
void Compile16::collect_imports() {
    // what the functions name and call, as each was written (backends/c._names_used)
    for (const std::string& n : m.made.order()) {
        const auto f = found_of.find(n);
        used.push_back(f != found_of.end() && f->second.names ? *f->second.names : NamesUsed());
    }
    for (const NamesUsed& u : used) called.insert(u.called.begin(), u.called.end());
    const OrderedMap<std::string, std::string> made_texts = m.made.texts();
    for (const std::string& name : d.imports) {
        if (!called.contains(name) || made_texts.contains(name)) continue;
        if (const auto named = d.named_imports.find(name); named != d.named_imports.end()) m.named_imports.insert(*named);
        else if (const auto split = internal::split_import_symbol(name)) m.imports[name] = *split;
    }
}

// The globals the decompiler names by address, as macros: in the data segment, in another segment, or through a selector.
void Compile16::declare_globals() {
    for (const auto& [seg, offset] : text_names) {
        std::string shown;
        for (const char c : text_of_segment(d.images.at(seg), offset).value_or("")) shown += c == '\t' ? "\\t" : c == '\r' ? "\\r" : c == '\n' ? "\\n" : std::string(1, c);
        for (std::size_t p = shown.find("*/"); p != std::string::npos; p = shown.find("*/", p)) shown.replace(p, 2, "* /");
        macros.push_back(std::format("#define text_{0}_{1:04x} ((uint2)(uint4)(void __far *)(codebreaker_segment_{0} + 0x{1:x}))  /* \"{2}\" */", seg, offset, shown));
    }
    // Globals the decompiler names by address. In the data segment: an offset through DS, as in the original. In another segment (constants
    // kept beside the code, a second data segment): the module carries that segment's bytes, and the global is a place in them.
    if (ds_globals)
        for (const auto& [offset, g] : *ds_globals)
            macros.push_back("#define " + g.name + " (*(" + globals16::c_type(json::parse(g.type)) + " *)0x" +
                             text::signed_hex(offset) + ")");
    if (structs)
        for (const auto& [table, st] : *structs) macros.push_back(structs16::declaration(st));
    if (ds_arrays)
        for (const auto& [offset, a] : *ds_arrays)   // (an array: the place it starts, indexed)
            macros.push_back("#define " + a.name + " ((" + globals16::c_type(json::parse(a.elem)) + " *)0x" + text::signed_hex(offset) + ")");
    const OrderedMap<std::string, std::string> made_c = m.made.texts();
    for (const std::string& name : m.made.order()) {   // (its selector, where a function takes it as a number: segment_plan)
        const std::string* text = made_c.find(name);
        if (text == nullptr || text->find("codebreaker_data_segment()") == std::string::npos) continue;
        // (by a name of its own: the file that holds the data declares codebreaker_data as what it is)
        macros.push_back("extern uint1 codebreaker_data_start[];\n#pragma aux codebreaker_data_start \"_codebreaker_data\";");
        macros.push_back("uint2 codebreaker_data_segment(void);\n#pragma aux codebreaker_data_segment = \"mov ax,seg codebreaker_data_start\" value [ax] modify exact [ax];");
        break;
    }
    for (const std::int64_t offset : data_bytes)   // (bytes of it a far address points at: the place they start)
        if (!(ds_globals && ds_globals->contains(offset)) && !(ds_arrays && ds_arrays->contains(offset)))
            macros.push_back(std::format("#define g_{:04x} ((uint1 __far *)MK_FP(codebreaker_ds(), 0x{}))", offset, text::signed_hex(offset)));
    for (const std::int64_t seg : other_data) {   // (a segment's selector used as a value)
        if (std::any_of(used.begin(), used.end(), [&](const NamesUsed& u) { return u.segments.contains(seg); })) m.segments[seg] = d.images.at(seg);
    }
    // a global the code calls through holds a function pointer -- near or far by its size
    std::set<std::string> called_through;
    std::set<std::pair<std::string, std::string>> globals_used;
    for (const NamesUsed& u : used) {
        called_through.insert(u.called_through.begin(), u.called_through.end());
        globals_used.insert(u.globals.begin(), u.globals.end());
    }
    const OrderedMap<std::uint64_t, std::string> made_by_va = m.made.by_va();
    for (const auto& [prefix, addr] : globals_used) {
        const Va va = *text::parse_int<Va>(addr, 16);
        const SegOff place = core16::where(va);
        const std::int64_t size = sizes.contains(va) ? sizes[va] : 2;
        std::string ty = internal::global_type16(prefix, size, elems.contains(va) ? std::optional<std::int64_t>(elems[va]) : std::nullopt);
        const std::string key = prefix + "Ram" + addr;
        if (called_through.contains(key)) ty = size == 4 ? "code __far *" : "code __near *";
        const auto selector_import = d.selector_imports.find(va >> 16);
        const auto beside = byte_functions.lower_bound(va);   // (the operand of an instruction read as bytes: in the function, where the build puts it)
        const auto patched = beside == byte_functions.begin() ? byte_functions.end() : std::prev(beside);
        if (patched != byte_functions.end() && va - patched->first < kFirstInstruction) {
            macros.push_back(std::format("#define {} (*({} __far *)((uint1 __far *){} + {}))", key, ty, patched->second, va - patched->first));
        } else if (place.seg == static_cast<std::uint32_t>(d.data_segment) || (va >> 16) == 0) {
            // (segment 0: an address the core folded to a constant -- a table index after it copied a shared tail, LZEXPAND's sub_11_00AB
            // `cRam00000095` -- an offset through DS like the rest; it was declared nowhere and the C did not compile)
            macros.push_back("#define " + key + " (*(" + ty + " *)0x" + text::signed_hex((va >> 16) == 0 ? (va & 0xFFFF) : place.off) + ")");
        } else if ((va >> 16) == 0x40) {
            // through the selector 0040h itself: the BIOS's data, which Windows keeps at that selector
            macros.push_back("#define " + key + " (*(" + ty + " __far *)MK_FP(0x40, 0x" + text::signed_hex(va & 0xFFFF) + "))");
            m.bios_data = true;
        } else if (selector_import != d.selector_imports.end()) {
            // a place in a segment the module gets as an import (KERNEL's __0040H: the BIOS data): the import's selector, which the loader
            // fills in, and the offset
            const describe::SelectorImport& import = selector_import->second;
            const bool segment = import.use == describe::SelectorUse::Segment;
            m.selector_imports[import.symbol] = segment ? "segment" : "offset";
            macros.push_back("#define " + key + " (*(" + ty + " __far *)MK_FP(" + (segment ? "FP_SEG" : "FP_OFF") + "(&" + import.symbol + "), 0x" + text::signed_hex(va & 0xFFFF) + "))");
        } else {
            bool far_in_seg = false;
            std::optional<std::string> far_name;
            if (d.code.contains(place.seg)) {
                for (const auto& [v, n] : made_by_va) {
                    const auto where = m.where.find(static_cast<Va>(v));
                    if (where != m.where.end() && where->second.seg == place.seg && !m.near.contains(n)) {
                        far_in_seg = true;
                        if (!far_name || n < *far_name) far_name = n;
                    }
                }
            }
            const auto image = d.images.find(place.seg);
            if (far_in_seg) {
                // in one of the module's code segments (a variable kept beside the code): that segment itself, by the selector of a far
                // function in it -- not a copy of its bytes, which the code there would never see written
                macros.push_back("#define " + key + " (*(" + ty + " __far *)(((uint4)(uint2)((uint4)(void __far *)&" + *far_name + " >> 16) << 16) | 0x" +
                                 text::signed_hex(place.off) + "))");
            } else if (image != d.images.end() && place.off < image->second.size()) {
                m.segments[place.seg] = image->second;
                macros.push_back("#define " + key + " (*(" + ty + " __far *)(codebreaker_segment_" + std::to_string(place.seg) + " + 0x" + text::signed_hex(place.off) + "))");
            }
        }
    }
}

// The segments, the imports used for their value, the SDK's constants and the imports as declarations.
void Compile16::declare_imports() {
    // (data.c, compiled with CODEBREAKER_DATA, defines these segments with their pointers in place: the declaration as bytes is for the code)
    for (const auto& [n, bytes] : m.segments)
        decls.push_back("#ifndef CODEBREAKER_DATA\nextern uint1 __based(__segname(\"CODEBREAKER_SEGMENT_" + std::to_string(n) + "\")) codebreaker_segment_" +
                        std::to_string(n) + "[];\n#endif");
    if (!m.selector_imports.empty()) {   // imports used for their value
        decls.push_back("#define MK_FP(s, o) ((void __far *)(((uint4)(uint2)(s) << 16) | (uint2)(o)))");
        decls.push_back("#define FP_SEG(p) ((uint2)((uint4)(void __far *)(p) >> 16))");
        decls.push_back("#define FP_OFF(p) ((uint2)(uint4)(void __far *)(p))");
        // (one that is called too is the function it is, whose address is as good: SETUPX's 33:20F2 stores USER.471's, lstrcmpi, which 91 of its functions call)
        for (const auto& [n, how] : m.selector_imports)
            if (!called.contains(n)) {
                decls.push_back("extern uint1 __far " + n + ";  /* an import: its " + how + " is the value */");
                m.value_imports.insert(n);
            }
        for (const auto& [n, how] : m.selector_imports)
            if (const auto split = internal::split_import_symbol(n)) m.imports[n] = *split;
    }
    for (const auto& [name, value] : m.constants)   // (the SDK's constants the calls are written with: calls16)
        decls.push_back(value >= 0x80000000u ? std::format("#ifndef {0}\n#define {0} (-{1})\n#endif", name, 0x100000000ULL - value)
                                             : std::format("#ifndef {0}\n#define {0} 0x{1:x}\n#endif", name, value));
    for (const auto& [nm, import] : m.imports) {
        if (m.selector_imports.contains(nm) && !called.contains(nm)) continue;
        if (const auto sig = pascal_calls->find(nm); sig != pascal_calls->end()) {   // (called the SDK's way: calls16)
            decls.push_back(calls16::declaration(nm, sig->second));
            m.pascal_imports.insert(nm);
            if (const auto declared = d.import_declared.find(nm); declared != d.import_declared.end()) {
                std::vector<std::string> types;
                for (const auto& [type, pname] : declared->second.parameters) types.push_back(type);
                m.import_sdk[nm] = {declared->second.returns, std::move(types)};
            }
        } else {
            // (one that leaves its arguments to the caller said so: called as one that removes them, each call left them on the stack, and a
            // function with no BP frame to take SP back from returned to one of them -- 15 of SUWIN's, by SETUPX.132)
            decls.push_back(std::string("extern uint4 __far ") + (d.caller_cleaned.contains(nm) ? "__cdecl " : "__stdcall ") + nm + "();");
        }
    }
    for (const auto& [nm, import] : m.named_imports)
        decls.push_back(std::string("extern uint4 __far ") + (d.caller_cleaned.contains(nm) ? "__cdecl " : "__stdcall ") + nm + "();");
}

// Each function declared: with its parameters where every call agrees with its definition.
void Compile16::declare_functions() {
    // each function declared: with its parameters where every call agrees with its definition (backends/c.prototypes, from each one's
    // heading and calls as the back end wrote them)
    const std::vector<std::string> order_now = m.made.order();
    std::vector<std::pair<std::string, const Heading*>> headings_given;
    std::map<std::string, const Heading*> headings;
    for (const std::string& n : order_now) {
        const auto f = found_of.find(n);
        if (f != found_of.end() && f->second.heading) {
            headings[n] = &*f->second.heading;
            headings_given.emplace_back(n, &*f->second.heading);
        } else {
            headings_given.emplace_back(n, nullptr);
        }
    }
    OrderedMap<std::string, std::string> agreed;
    if (policy.prototypes) agreed = library.prototypes(headings_given);
    for (const auto& [name, declaration] : agreed) m.prototyped.insert(name);
    // (each function's declaration with its argument list left open, from its heading as the back end wrote it from L2: the module's
    // public header declares its exports with them -- build/module)
    for (const std::string& n : order_now) {
        CB_ASSERT(headings.contains(n), "a function of the module has no heading from the back end: " + n);
        m.declarations[n] = headings.at(n)->declaration;
    }
    for (const std::string& n : order_now) {
        const std::string* a = agreed.find(n);
        decls.push_back(a != nullptr && !a->empty() ? *a : headings.at(n)->declaration);
    }
    std::map<std::string, std::string> registers;   // {a function that takes arguments in registers: "_ax_bx", where it does not take all three}
    for (const std::string& line : d.lines) {
        const std::vector<std::string_view> parts = text::split(line, '\t');
        if (parts.size() < 7 || parts[0] != "F" || !parts[4].starts_with("__fastcall16")) continue;
        std::string which;
        for (const std::string_view a : text::split(parts[6], ','))
            if (a == "ax" || a == "dx" || a == "bx") which += "_" + std::string(a);
        if (which != "_ax_dx_bx") registers[std::string(parts[2])] = which;
    }
    for (const std::string& n : order_now)
        if (headings.at(n)->fastcall)
            decls.push_back("#ifdef __WATCOMC__\n#pragma aux (codebreaker_fastcall" + (registers.contains(n) ? registers.at(n) : std::string()) + ") " + n + ";\n#endif");
        else if (conventions::mentions(headings.at(n)->declaration, conventions::Convention::LongShift))
            decls.push_back("#ifdef __WATCOMC__\n#pragma aux (codebreaker_lshift) " + n + ";\n#endif");
}

// The helpers the code calls, which the module defines.
void Compile16::collect_intrinsics() {
    std::vector<std::string> intrinsic_names;
    for (const auto& [name, c] : intrinsics16()) intrinsic_names.push_back(name);
    std::sort(intrinsic_names.begin(), intrinsic_names.end());
    for (const std::string& n : intrinsic_names)
        if (called.contains(n)) intrinsics.push_back(intrinsics16().at(n));
    for (const std::string& h : interrupt_helpers(m.interrupts)) intrinsics.push_back(h);
    const bool any_mk_fp = std::any_of(used.begin(), used.end(), [](const NamesUsed& u) { return u.mk_fp; });
    if ((any_mk_fp || m.bios_data) && m.selector_imports.empty())
        intrinsics.push_back("#define MK_FP(s, o) ((void __far *)(((uint4)(uint2)(s) << 16) | (uint2)(o)))");
    if (m.selector_imports.empty() && (called.contains("FP_SEG") || called.contains("FP_OFF"))) {   // (a far pointer's words: farptr16)
        intrinsics.push_back("#define FP_SEG(p) ((uint2)((uint4)(void __far *)(p) >> 16))");
        intrinsics.push_back("#define FP_OFF(p) ((uint2)(uint4)(void __far *)(p))");
    }
    selector_structs.insert(selector_structs.end(), shared.declarations.begin(), shared.declarations.end());
    if (!selector_structs.empty()) intrinsics.push_back(std::string(seg_ptr()));
}

// The module's header: the helpers, the macros, the records something written still names, the declarations.
void Compile16::write_header() {
    std::vector<std::string> all = intrinsics;
    all.insert(all.end(), macros.begin(), macros.end());
    {
        // the decompiler's records that something written still names (a function's record its fields were folded out of -- LZSeek's
        // s_LZSEEK_iVar5 once structs16 made its pointer the module's structure -- is named by nothing)
        std::set<std::string> named;
        const auto names_in = [&](std::string_view text) {
            for (std::size_t i = 0; i < text.size();) {
                const auto word = [&](char c) { return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
                if (!word(text[i])) {
                    ++i;
                    continue;
                }
                std::size_t j = i;
                while (j < text.size() && word(text[j])) ++j;
                named.emplace(text.substr(i, j - i));
                i = j;
            }
        };
        for (const auto& [n, body] : m.made.texts()) names_in(body);
        for (const std::vector<std::string>* part : {&intrinsics, &macros, &selector_structs, &cd.decls, &decls})
            for (const std::string& x : *part) names_in(x);
        std::vector<StructNote> kept;
        for (const StructNote& s : struct_notes)
            if (named.contains(s.name)) kept.push_back(s);
        // (and a record another kept one is declared with: its fields' types)
        for (bool more = true; more;) {
            more = false;
            for (const StructNote& s : kept)
                for (const core16::StructField& f : s.fields) names_in(f.type);
            for (const StructNote& s : struct_notes)
                if (named.contains(s.name) && std::none_of(kept.begin(), kept.end(), [&](const StructNote& k) { return k.name == s.name; })) {
                    kept.push_back(s);
                    more = true;
                }
        }
        // (in the order the decompiler found them)
        std::vector<StructNote> ordered;
        for (const StructNote& s : struct_notes)
            if (named.contains(s.name)) ordered.push_back(s);
        for (const std::string& x : internal::struct_decls(ordered, header16(), true)) all.push_back(x);
    }
    all.insert(all.end(), selector_structs.begin(), selector_structs.end());
    all.insert(all.end(), cd.decls.begin(), cd.decls.end());
    all.insert(all.end(), decls.begin(), decls.end());
    m.made.set_header(std::string(header16()) + "\n" + text::join(all, "\n") + "\n");
}

Module16 Compile16::run() {
    describe_functions();
    read_assembly();
    find_callee_pops();
    decide_globals();
    decide_imports();
    decide_structs();
    make_items();
    write_functions();
    collect_written();
    stub_unmade();
    plan_frames();
    plan_segments();
    plan_code_data();
    plan_selector_structs();
    write_planned();
    collect_texts();
    collect_imports();
    declare_globals();
    declare_imports();
    declare_functions();
    collect_intrinsics();
    write_header();
    return std::move(m);
}

}  // namespace

Module16 compilable16(Services& services, const std::filesystem::path& module, const std::optional<std::filesystem::path>& outdir, const Policy& policy) {
    Compile16 compile(services, module, outdir, policy);
    return compile.run();
}

namespace internal {
std::set<std::int64_t> far_loads16(ByteView code, std::int64_t start, std::int64_t end) { return w16_far_loads(code, start, end); }
bool loads_dgroup16(ByteView code, std::int64_t off, std::int64_t dgroup) { return w16_loads_dgroup(code, off, dgroup); }
}  // namespace internal

}  // namespace cb::decompile::c_text

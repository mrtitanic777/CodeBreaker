// build/module_build32.cpp -- link a 32-bit Windows module (a PE image) from its reconstruction.
//
// Every function is compiled on its own against the module's header, the module's data is C laid out as the original has it (build/data),
// and the linker is told the original's base, subsystem, imports (by name, by ordinal, or by a name C cannot spell) and exports.

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <set>

#include "build/l2cc/measure.hpp"
#include "build/library_routines32.hpp"
#include "build/module_internal.hpp"
#include "build/own_front.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include <nlohmann/json.hpp>

#include "core/json.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "decompile/try_frames.hpp"
#include "formats/detect.hpp"
#include "formats/omf.hpp"
#include "formats/pe.hpp"
#include "formats/pe_functions.hpp"
#include "l2/l2.hpp"
#include "l2/native_l2.hpp"
#include "symbols/cpp_eh.hpp"

namespace cb::build::module {

std::optional<internal::Pieces32::Section> internal::section_found_by_name(const formats::pe::Image& pe) {
    const std::uint64_t base = pe.header().image_base;
    for (const formats::pe::Section& named : pe.sections()) {
        if (!named.is_code() || named.name.size() < 2 || named.name[0] != '_') continue;
        for (const formats::pe::Section& of : pe.sections()) {
            if (of.is_code() || (of.characteristics & 0x80000000u) == 0) continue;   // (IMAGE_SCN_MEM_WRITE)
            const ByteView bytes = pe.section_data(of);
            const std::string_view all(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            const std::size_t k = all.find(named.name);
            if (k != std::string_view::npos && k + named.name.size() < all.size() && all[k + named.name.size()] == 0)
                return Pieces32::Section{named.name, base + named.virtual_address, base + named.virtual_address + std::max(named.virtual_size, named.raw_size)};
        }
    }
    return std::nullopt;
}

using namespace internal;

namespace ct = decompile::c_text;

namespace {

// CB_L2CC_MEASURE=1: each function compiled again through L2 (build/l2cc/measure.hpp) beside what the build compiled -- its tree
// against the build's final text, with the build's header and options; the counts in <folder>/l2cc.txt. Nothing the build makes changes.
void measure_through_l2_32(const std::string& module, const ct::Compilable32& m, functions::FunctionBuilder& builder,
                           const std::map<std::string, std::string>& stems, const std::string& header, const Env& env, const stdfs::path& folder,
                           const std::map<std::string, std::map<std::string, std::string, std::less<>>>& words) {
    const translate::native_l2::Library lib = translate::native_l2::Library::builtin();
    constexpr std::string_view include = "#include \"m.h\"\n\n";
    std::vector<l2cc::BuiltFunction> functions;
    for (const auto& [name, stem] : stems) {
        const std::optional<functions::MadeObject> made = builder.made(folder / (stem + ".obj"));
        if (!made || !made->text.starts_with(include)) continue;   // (not a function's own compile)
        l2cc::BuiltFunction f;
        f.name = name;
        f.text = made->text.substr(include.size());
        f.flags = made->flags;
        if (const auto w = words.find(name); w != words.end()) f.words = w->second;   // (the addresses the build relocated)
        if (const std::string* t = m.texts.find(name)) f.passed_text = *t;
        if (const auto it = m.docs.find(name); it != m.docs.end() && it->second != nullptr) {
            try {
                f.tree_text = lib.function(translate::l2::to_json(*it->second));
                f.tree = it->second;
            } catch (const std::exception&) {
            }
        }
        functions.push_back(std::move(f));
    }
    const stdfs::path scratch = folder / "l2cc";
    const l2cc::Measured measured = l2cc::measure(x86cc::Target::i386, header, functions, scratch, env, {});
    const std::string text = l2cc::report(module, measured);
    fs::write_text(folder / "l2cc.txt", text);
    std::fputs(text.c_str(), stderr);
    if (measured.differing.empty() && !env::flag("CB_L2CC_KEEP")) {
        std::error_code ec;
        stdfs::remove_all(scratch, ec);
    }
}

// What the decompiler writes for a value nothing in the function gave: a register its caller left, the stack's own address, an exception frame's place.
// (Not `in_EAX`: a function with nothing to return gives back what was there.)
bool says_less_than_the_code(std::string_view text) {
    static const Regex unset(R"(\b(?:in_(?!EAX\b)[A-Z]\w*|unaff_\w+|extraout_\w+|_?register0x\w+|_?unique0x\w+|_?stack0x\w+)\b|)"
                             R"(\b(?:builtin_\w+|swi|in|out|segment|LOCK|UNLOCK|cpuid\w*|SegmentLimit|TaskRegister|\w+DescriptorTableRegister|rdtsc|rdmsr|wrmsr|clts|invlpg|swap_bytes|)"
                             R"(f2xm1|from_bcd|to_bcd|fcos|fsin|ffree|fldenv|fpatan|fptan|fscale|extract_significand|extract_exponent|log2)\()");   // (`swi(20h)`: an instruction with no C)
    return unset.search(text).has_value();
}

// Whether a function is given arguments it is known not to take: `push fmt / push buf / call __p__iob / add eax, 40h / push eax / call fprintf` is written as
// `fprintf(__p__iob(buf, fmt) + 0x40)`, and the pushed ones are gone when the second call reads them (JVIEW's messages).
bool gives_what_is_not_taken(std::string_view text) {
    static const Regex given(R"(\b(?:__p_\w+|_errno|__doserrno|GetLastError|GetTickCount|GetVersion|GetCommandLine[AW]|GetProcessHeap|GetCurrent(?:Thread|Process)(?:Id)?|)"
                             R"(GetDesktopWindow|GetFocus|GetActiveWindow|GetCapture|GetMessagePos|GetMessageTime|GetACP|GetOEMCP|CoUninitialize|OleUninitialize)\((?!\)|void\))|)"
                             R"(\bv?[fs]w?printf\([^,;]*\);)");
    return given.search(text).has_value();
}

// The imports a 32-bit module's thunks to 16-bit code use: they read their caller's own frame and registers.
bool thunk_helper(std::string_view name) {
    return name.find("MapLS") != std::string_view::npos || name.find("MapSL") != std::string_view::npos || name.find("_IP_EBP_") != std::string_view::npos || name.find("Thunk") != std::string_view::npos ||
           name.starts_with("FT_") || name.starts_with("MapHInst") || name.find("_alloca") != std::string_view::npos || name.find("_chkstk") != std::string_view::npos ||
           name.find("_except_handler") != std::string_view::npos || // (KERNEL32's by number: 38 AllocMappedBuffer, 39 FreeMappedBuffer, 40 OT_32ThkLSF, 42 LogApiThkLSF, 44 LogApiThkSL, 45 Common32ThkLS, 47 LogCBThkSL,
           // 51 W32S_BackTo32 -- all given their arguments in registers or in their caller's frame)
           name == "#38" || name == "#39" || name == "#40" || name == "#42" || name == "#44" || name == "#47" || name == "#51" || name == "#17" || name == "#33" || name == "#34" || name == "#35" || name == "#36" || name == "#37" || name == "#45";
}

// {function: the symbol its declaration in the header gives it} of the named ones, asked of the compiler: an object that points at each.
std::map<std::string, std::string> decorated(const std::set<std::string>& names, const std::function<std::string(const std::string&, const std::string&)>& extra,
                                             const functions::FunctionBuilder& builder, const stdfs::path& folder) {
    std::map<std::string, std::string> out;
    if (names.empty()) return out;
    std::string c = "void *codebreaker_names[] = {\n";
    for (const std::string& n : names) c += "  (void *)" + n + ",\n";
    if (!extra("names", c + "};\n").empty()) return out;
    for (const std::string& symbol : formats::omf::externs(builder.object(folder / "names.obj")))
        for (const std::string& n : {functions::plain_symbol(symbol), symbol.starts_with("_") ? symbol.substr(1, symbol.find('@') - 1) : symbol})
            if (names.contains(n)) out[n] = symbol;
    return out;
}

}  // namespace

bool internal::long_arithmetic(std::optional<ByteView> code) {
    using namespace std::string_view_literals;
    static constexpr std::array kBeginnings = {
        "\x8B\x44\x24\x08\x8B\x4C\x24\x10\x0B\xC8\x8B\x4C\x24\x0C\x75\x09\x8B\x44\x24\x04\xF7\xE1\xC2\x10"sv,   // _allmul
        "\x53\x56\x8B\x44\x24\x18\x0B\xC0\x75\x18\x8B\x4C\x24\x14"sv,                                       // _aulldiv
        "\x53\x8B\x44\x24\x14\x0B\xC0\x75\x18\x8B\x4C\x24\x10"sv,                                           // _aullrem
        "\x57\x56\x53\x33\xFF\x8B\x44\x24\x14\x0B\xC0\x7D\x14"sv,                                           // _alldiv
        "\x53\x57\x33\xFF\x8B\x44\x24\x10\x0B\xC0\x7D\x14"sv,                                               // _allrem
        "\x80\xF9\x40\x73\x15\x80\xF9\x20\x73\x06\x0F\xA5"sv,                                               // _allshl
        "\x80\xF9\x40\x73\x16\x80\xF9\x20\x73\x06\x0F\xAD"sv,                                               // _allshr
        "\x80\xF9\x40\x73\x15\x80\xF9\x20\x73\x06\x0F\xAD"sv,                                               // _aullshr
    };
    if (!code) return false;
    const std::string_view bytes(reinterpret_cast<const char*>(code->data()), code->size());
    return std::ranges::any_of(kBeginnings, [&](std::string_view beginning) { return bytes.starts_with(beginning); });
}

static constexpr std::uint32_t kShared = 0x10000000, kWritable = 0x80000000;   // of a section's characteristics

// Windows 95 loads a module into the memory every process sees (0x80000000 and up: USER32, GDI32, ADVAPI32 ...) only when nothing it writes is a
// process's own; one with a section that is goes elsewhere, in each process again. -> whether the original is such a module.
static bool shares_all_it_writes(const formats::pe::Image& pe) {
    bool any = false;
    for (const formats::pe::Section& s : pe.sections()) {
        if ((s.characteristics & kWritable) == 0) continue;
        if ((s.characteristics & kShared) == 0) return false;
        any = true;
    }
    return any;
}

// The linked image's import section marked shared: the linker makes it itself, writable, and has no directive for it.
static bool in_a_code_section(const formats::pe::Image& pe, std::uint64_t address) {
    return std::ranges::any_of(pe.sections(), [&](const formats::pe::Section& x) {
        const std::uint64_t first = pe.header().image_base + x.virtual_address;
        return x.is_code() && address >= first && address < first + std::max(x.virtual_size, x.raw_size);
    });
}

static void share_imports(const stdfs::path& image) {
    Bytes bytes = fs::read_file(image);
    const formats::pe::Image pe = formats::pe::Image::parse(bytes);
    std::size_t row = pe.header().e_lfanew + 24 + pe.header().opt_size;
    for (const formats::pe::Section& s : pe.sections()) {
        if (s.name == ".idata") bytes.at(row + 39) |= static_cast<std::uint8_t>(kShared >> 24);
        row += 40;
    }
    fs::write_file(image, bytes);
}

std::optional<stdfs::path> ModuleBuilder::build32(Built& b, const stdfs::path& original, const ct::Compilable32& prepared, const stdfs::path& folder) const {
    const Services& s = services_;
    const toolchain::watcom::OpenWatcom& ow = s.open_watcom;
    const stdfs::path wcc = ow.cc(toolchain::watcom::Target::Win32), wlink = ow.tool("wlink");
    if (wcc.empty()) throw UsageError("OpenWatcom's 32-bit compiler is not set up (settings.json: openwatcom)");
    const Env env = ow.environment(toolchain::watcom::Target::Win32);
    const functions::Compiler cc{wcc, env};
    functions::FunctionBuilder& builder = *s.builder;
    builder.keep_in_memory(cc, folder);
    const struct Release {
        functions::FunctionBuilder& builder;
        const stdfs::path& folder;
        ~Release() { builder.release_memory(folder); }
    } released{builder, folder};
    std::vector<std::string> cflags = functions::cflags32();
    cflags.push_back("-e=20");
    const formats::pe::Image pe = formats::pe::Image::open(original);
    const std::uint64_t image_base = pe.optional_header().image_base;
    const definitions::Interface iface = s.interface_of(original);

    std::vector<std::uint64_t> starts = s.functions32 ? s.functions32(original) : std::vector<std::uint64_t>();   // every function the lane carves
    const std::map<std::uint64_t, std::string> slots = begin_in_the_import_table(pe, prepared, starts);
    std::optional<ct::Compilable32> without_slots;
    if (!slots.empty()) leave_out(slots, without_slots.emplace(prepared), starts);
    const ct::Compilable32& m = without_slots ? *without_slots : prepared;
    b.no_functions.clear();
    for (const auto& [address, name] : slots)
        if (!name.empty()) b.no_functions.push_back(name);
    b.functions -= std::min(b.functions, slots.size());

    std::map<std::string, std::uint64_t> va;   // the inverse of by_va
    for (const auto& [address, name] : m.by_va) va[name] = static_cast<std::uint64_t>(address);
    std::vector<std::string> placed;
    for (const std::string& n : m.order) {
        if (va.contains(n)) placed.push_back(n);
    }
    b.with_text = placed.size();
    std::map<std::uint64_t, std::string> at;
    for (const std::string& n : placed) at[va.at(n)] = n;
    // ---- what is linked as the module's own instructions (module_asm32.cpp): {start: why}. A function C says less of than its code, one the module's
    // thunks to 16-bit code are made of, one with an exception frame, one something points into the middle of; and, below, what the compiler rejects.
    std::map<std::uint64_t, std::string> by_code;
    const std::vector<std::uint64_t> address_words = formats::pe_functions::address_words(pe);
    std::set<std::uint64_t> middles;   // the places inside them the data points at
    std::set<std::uint64_t> past;      // the ends of tables between the functions, which are places in code and yet no code is meant
    std::optional<Pieces32> pieces;
    if (s.assembly32 && !env::flag("CB_NO_ASM32") && !address_words.empty()) {
        try {
            pieces.emplace(s.assembly32(original), starts, [&pe, image_base](std::uint64_t a, std::uint64_t n) { return pe.read_rva(a - image_base, n); });
        } catch (const std::exception& e) {   // isolation boundary: the writer of the whole module
            b.assembly_refused["(the module)"] = e.what();
        }
        if (pieces && pieces->empty()) pieces.reset();
    }
    decompile::data::ReadOnly read_only;
    if (pieces) {
        std::map<std::string, std::string> slot_names;
        std::map<std::uint64_t, std::string> leaving;   // (see Services::unproven32)
        // A function written with `__try` goes on in its handlers, and behind them: starts to the search for functions, and pieces of their own here. What
        // they name it names, and a way from one of its pieces to another is none to another function.
        std::map<std::uint64_t, std::set<std::uint64_t>> own_pieces;
        for (const auto& [start, name] : at)
            if (const std::string* const text = m.texts.find(name); text != nullptr && text->find("__try {") != std::string::npos)
                for (const auto place : decompile::tries::inside(pe, static_cast<ct::Va>(start)))
                    if (std::ranges::binary_search(starts, static_cast<std::uint64_t>(place))) own_pieces[start].insert(static_cast<std::uint64_t>(place));
        const auto uses_of = [&](std::uint64_t start) {
            Pieces32::Uses all = pieces->uses(start);
            const auto own = own_pieces.find(start);
            // (and those of the function it runs on into: MSPAINT's CPBDoc::ReportSaveLoadException is `cmp [..], 0` in front of one that calls MFC's with the
            // object still in ECX. Its C put an argument there, and a file that is not there was not reported)
            std::vector<std::uint64_t> pieces_of_it;
            if (own != own_pieces.end()) pieces_of_it.assign(own->second.begin(), own->second.end());
            for (std::optional<std::uint64_t> on = all.runs_on; on && *on != start && std::ranges::find(pieces_of_it, *on) == pieces_of_it.end() && pieces_of_it.size() < 64; on = pieces->uses(*on).runs_on)
                pieces_of_it.push_back(*on);
            for (const std::uint64_t piece : pieces_of_it) {
                Pieces32::Uses more = pieces->uses(piece);
                for (const auto set : {&Pieces32::Uses::branches, &Pieces32::Uses::data, &Pieces32::Uses::given_to, &Pieces32::Uses::pushed_to, &Pieces32::Uses::past, &Pieces32::Uses::hands_eax,
                                       &Pieces32::Uses::entered, &Pieces32::Uses::wide, &Pieces32::Uses::gives_flags, &Pieces32::Uses::reads, &Pieces32::Uses::leaves, &Pieces32::Uses::passes})
                    (all.*set).merge(more.*set);
                for (const auto set : {&Pieces32::Uses::imports, &Pieces32::Uses::given, &Pieces32::Uses::pushed}) (all.*set).merge(more.*set);
                for (const auto flag : {&Pieces32::Uses::object, &Pieces32::Uses::pointer, &Pieces32::Uses::frame_chain, &Pieces32::Uses::segments, &Pieces32::Uses::flags}) all.*flag = all.*flag || more.*flag;
                all.puts |= more.puts;
                all.keeps |= more.keeps;
                for (const auto& [called, words] : more.cleaned) {
                    const auto [known, first] = all.cleaned.try_emplace(called, words);
                    if (!first) known->second = std::min(known->second, words);
                }
                all.ends.merge(more.ends);
                all.hands_number.merge(more.hands_number);
            }
            if (own == own_pieces.end()) return all;
            const auto inside = [&](std::uint64_t a) {
                const auto in = pieces->holder(a);
                return in && (own->second.contains(*in) || (*in == start && a != start));
            };
            for (const auto set : {&Pieces32::Uses::branches, &Pieces32::Uses::given_to, &Pieces32::Uses::pushed_to, &Pieces32::Uses::hands_eax, &Pieces32::Uses::wide, &Pieces32::Uses::gives_flags,
                                   &Pieces32::Uses::reads, &Pieces32::Uses::leaves, &Pieces32::Uses::passes})
                std::erase_if(all.*set, inside);
            std::erase_if(all.hands_number, [&](const auto& h) { return inside(h.first); });
            return all;
        };
        for (const std::uint64_t start : starts) {
            const Pieces32::Uses uses = uses_of(start);
            const auto name = at.find(start);
            const std::string* text = name == at.end() ? nullptr : m.texts.find(name->second);
            if (text == nullptr) by_code[start] = "no C was made for it";
            else if (uses.frame_chain && text->find("__try {") == std::string::npos) by_code[start] = "it has an exception frame";
            else if (uses.stub && text->find("(void)") != std::string::npos) by_code[start] = "an import's stub, whose arguments nothing says";
            else if (std::ranges::any_of(uses.imports, [&](const std::string& i) { return thunk_helper(pieces->import_name(i)); })) by_code[start] = "a thunk to 16-bit code";
            else if (says_less_than_the_code(*text)) by_code[start] = "its C reads what nothing gave";
            else if (gives_what_is_not_taken(*text)) by_code[start] = "it gives arguments to a function that takes none: they are the next call's";
            else if (text->find("((int4 (*)())") != std::string::npos || text->find("((int4 (__cdecl *)())") != std::string::npos)   // (MFC30 calls memset through a stub of no known arguments: such a call leaves them on the stack)
                by_code[start] = "it gives arguments to a function said to take none, and nothing says who takes them off the stack";
            if (!uses.ends.empty()) by_code.try_emplace(start, "a table it walks ends where code begins");
            past.insert(uses.past.begin(), uses.past.end());
            for (const std::uint64_t a : uses.data)
                if (!std::ranges::binary_search(starts, a) && (!pieces->code(a) || !pieces->holder(a))) read_only.wanted.insert(a);
        }
        std::optional<std::set<std::string>> only_c = b.only_c;
        if (const std::optional<std::string> keep_c = env_value("CB_ASM_KEEP_C"); keep_c && !only_c)
            for (only_c.emplace(); const std::string_view name : text::split(*keep_c, ',')) only_c->emplace(name);
        if (only_c) {
            for (const std::uint64_t start : starts)
                if (const auto name = at.find(start); name == at.end() || !only_c->contains(name->second)) by_code.try_emplace(start, "asked for (CB_ASM_KEEP_C)");
        } else if (env_value("CB_ASM_ONLY") == "all") {
            for (const std::uint64_t start : starts) by_code.try_emplace(start, "asked for (CB_ASM_ONLY)");
        } else if (s.unproven32 && !env::flag("CB_NO_GATE"))
            for (const auto& [start, why] : s.unproven32(original))
                if (std::ranges::binary_search(starts, start)) (why == Services::kLeavesAValue ? leaving : by_code).try_emplace(start, why);
        // A function whose C gives nothing left something in EAX in the original. It stays the original's where that may be read: by a caller, by the caller
        // of one that ends with it there, or by whoever has the address of either.
        if (!leaving.empty()) {
            std::set<std::uint64_t> read;
            for (const definitions::Export& e : iface.exports)
                if (const auto* address = std::get_if<std::uint64_t>(&e.address)) read.insert(*address);
            for (const std::uint64_t rva : address_words)
                if (const auto word = pe.read_rva(rva, 4); word && word->size() == 4) read.insert((*word)[0] | ((*word)[1] << 8) | ((*word)[2] << 16) | (static_cast<std::uint64_t>((*word)[3]) << 24));
            for (const std::uint64_t start : starts) {
                const Pieces32::Uses uses = uses_of(start);
                read.insert(uses.reads.begin(), uses.reads.end());
            }
            for (std::vector<std::uint64_t> left(read.begin(), read.end()); !left.empty();) {
                const std::uint64_t function = left.back();
                left.pop_back();
                if (!std::ranges::binary_search(starts, function)) continue;
                if (const auto it = leaving.find(function); it != leaving.end()) by_code.try_emplace(function, it->second);
                for (const std::uint64_t to : uses_of(function).leaves)
                    if (read.insert(to).second) left.push_back(to);
            }
        }
        // (a call of such a stub: `call sub_0016E0` where that is `jmp [KERNEL32!SMapLS_IP_EBP_8]`)
        std::set<std::uint64_t> helpers;
        for (const std::uint64_t start : starts) {
            const Pieces32::Uses uses = uses_of(start);
            if (uses.stub) by_code.try_emplace(start, "an import's stub: one jump");   // (as C it is a call, whose own work goes over the registers the import is given)
            if (uses.object) by_code.try_emplace(start, "it calls a virtual method, which takes its object in a register");
            if (const auto name = at.find(start); uses.pointer && name != at.end())   // (one that is given EDX itself may hand it on as it came)
                if (const std::size_t p = m.preamble.find("#pragma aux " + name->second + " "); p != std::string::npos && std::string_view(m.preamble).substr(p, m.preamble.find('\n', p) - p).find(" parm") != std::string_view::npos &&
                    std::string_view(m.preamble).substr(p, m.preamble.find(" value", p) - p).find("[edx]") != std::string_view::npos)
                    by_code.try_emplace(start, "it is given registers and calls through a pointer, which may take them as well");
            if (uses.segments) by_code.try_emplace(start, "it loads a segment register");
            if (internal::long_arithmetic(pe.read_rva(start - image_base, 24))) by_code.try_emplace(start, "the compiler's 64-bit arithmetic, written as assembly: its result is in EDX and EAX");
            if (uses.stub && std::ranges::any_of(uses.imports, [&](const std::string& i) { return thunk_helper(pieces->import_name(i)); })) helpers.insert(start);
        }
        for (const std::uint64_t start : starts) {
            const Pieces32::Uses uses = uses_of(start);
            if (std::ranges::any_of(uses.branches, [&](std::uint64_t a) { return helpers.contains(a); })) by_code.try_emplace(start, "a thunk to 16-bit code");
            if (!uses.hands_eax.empty()) by_code.try_emplace(start, "it hands a value on in EAX");
            for (const std::uint64_t to : uses.hands_eax) by_code.try_emplace(to, "it is handed a value in EAX");
            for (const auto& [to, in] : uses.hands_number) {   // (one whose C is declared to take that register has the number as an argument)
                if (const auto name = at.find(to); name != at.end() && takes_register(m.preamble, name->second, in == 'd' ? "[edx]" : "[ecx]")) continue;
                by_code.try_emplace(start, "it hands a number on in ECX or EDX");
                by_code.try_emplace(to, "it is handed a number in ECX or EDX");
            }
            for (const std::uint64_t to : uses.entered) by_code.try_emplace(to, "it is entered in the middle, a distance from its beginning");
        }
        // A function that reads ECX or EDX as its caller left them, where no declaration says so: C that calls it leaves there what it happens to have. MSHTML's
        // sub_0302C0 takes its object in ECX and ends in a jump through a table; its caller's C called it without one, and typing in a form on a page ended Internet
        // Explorer. One that leaves the register to such a function takes it as well.
        static const Regex unsaid_cx(R"(\bin_(?:E?CX|C[LH])\b)"), unsaid_dx(R"(\bin_(?:E?DX|D[LH])\b)");
        std::map<std::uint64_t, unsigned> taken;   // {function: ECX and EDX, bits 1 and 2}
        std::vector<std::uint64_t> takers;
        const auto undeclared = [&](std::uint64_t function, unsigned bits) {
            const auto name = at.find(function);
            if (name == at.end()) return bits;
            if ((bits & 1) != 0 && takes_register(m.preamble, name->second, "[ecx]")) bits &= ~1U;
            if ((bits & 2) != 0 && takes_register(m.preamble, name->second, "[edx]")) bits &= ~2U;
            return bits;
        };
        std::map<std::uint64_t, std::vector<std::uint64_t>> callers;
        for (const std::uint64_t start : starts) {
            const Pieces32::Uses uses = uses_of(start);
            for (const std::uint64_t to : uses.branches) callers[to].push_back(start);
            const auto name = at.find(start);
            const std::string* const text = name == at.end() ? nullptr : m.texts.find(name->second);
            unsigned bits = uses.stub ? 0U : uses.takes;   // (its C, where it has one, says what of that is an argument: memmove reads any EDX)
            if (text != nullptr) bits = (unsaid_cx.test(*text) ? 1U : 0U) | (unsaid_dx.test(*text) ? 2U : 0U);
            if (bits = undeclared(start, bits); bits != 0) taken[start] = bits, takers.push_back(start);
        }
        while (!takers.empty()) {
            const std::uint64_t function = takers.back();
            takers.pop_back();
            for (const std::uint64_t caller : callers[function]) {
                by_code.try_emplace(caller, "it calls a function that takes a register its declaration does not say");
                const auto uses = uses_of(caller).leaves_to;
                const auto left = uses.find(function);
                if (left == uses.end()) continue;
                const unsigned more = undeclared(caller, left->second & taken[function]) & ~taken[caller];
                if (more != 0) taken[caller] |= more, takers.push_back(caller);
            }
        }
        // A C function gives EBX, ESI and EDI back as they were, and takes it that what it calls does. One of KERNEL32's gives the number of a drive in EBX: as C
        // it gave none, every drive was one of the network's, and Windows 95 kept the short names of its folders. So such a function stays assembly, and what
        // calls it as well; where that does not keep the register either, its callers with it.
        std::map<std::uint64_t, std::pair<unsigned, unsigned>> registers;   // {function: (what is not as it was when it ends, what it keeps)}
        std::map<std::uint64_t, std::vector<std::uint64_t>> called_by;
        std::vector<std::uint64_t> changed;
        std::set<std::uint64_t> of_a_frame;
        std::set<std::uint64_t> handlers;   // (inside a function, whose registers they are)
        for (const auto& [function, places] : own_pieces) handlers.insert(places.begin(), places.end());
        for (const std::uint64_t start : starts) {
            if (handlers.contains(start)) continue;
            const Pieces32::Uses uses = uses_of(start);
            // What a function calls to destroy its objects, as it ends or an exception goes through it, finds them in the function's own frame. As C it has a frame
            // of its own: MSPAINT's gave each destructor whatever was in ECX, and Cancel in a dialog ended Windows 95.
            if (uses.callers_frame) by_code.try_emplace(start, "it uses its caller's frame"), of_a_frame.insert(start);
            registers[start] = {uses.puts & ~uses.keeps, uses.keeps};
            if (registers[start].first != 0) changed.push_back(start);
            for (const std::uint64_t to : uses.branches) called_by[to].push_back(start);
        }
        for (const std::uint64_t piece : of_a_frame)
            for (const std::uint64_t caller : called_by[piece]) by_code.try_emplace(caller, "it calls a piece of it that uses its frame");
        while (!changed.empty()) {
            const std::uint64_t function = changed.back();
            changed.pop_back();
            by_code.try_emplace(function, "it does not give EBX, ESI or EDI back as it was");
            for (const std::uint64_t caller : called_by[function]) {
                by_code.try_emplace(caller, "it calls one that does not give EBX, ESI or EDI back as it was");
                auto& [left, kept] = registers[caller];
                const unsigned now = left | (registers[function].first & ~kept);
                if (now == left) continue;
                left = now;
                changed.push_back(caller);
            }
        }
        // (KERNEL32 multiplies and subtracts 64 bits in functions of its own. As C they gave 32: every time of a file was off by the time zone's upper half)
        const auto gives_64 = [&](std::uint64_t function) {
            const auto name = at.find(function);
            const std::string* text = name == at.end() ? nullptr : m.texts.find(name->second);
            if (text == nullptr) return false;
            static const Regex wide(R"((?:^|\n)(?:int8|uint8|undefined8|xunknown8|__int64|unsigned __int64)\s)");
            return wide.test(*text);
        };
        // (KERNEL32's sub_0046F4 calls through a table and goes on by the zero flag that comes back: C gave USER a pointer to nothing)
        for (const std::uint64_t start : starts) {
            const Pieces32::Uses uses = uses_of(start);
            if (uses.flags) by_code.try_emplace(start, "it goes by the flags a function it calls leaves");
            for (std::uint64_t to : uses.gives_flags) {
                static constexpr const char* kWhy = "its caller goes by the flags it leaves";
                if (std::ranges::binary_search(starts, to)) {
                    by_code.try_emplace(to, kWhy);
                    continue;
                }
                for (; to >= image_base; to += 4) {   // (a table: as long as it names functions)
                    const std::optional<ByteView> word = pe.read_rva(to - image_base, 4);
                    if (!word || word->size() < 4) break;
                    const std::uint64_t function = (*word)[0] | std::uint64_t((*word)[1]) << 8 | std::uint64_t((*word)[2]) << 16 | std::uint64_t((*word)[3]) << 24;
                    if (!std::ranges::binary_search(starts, function)) break;
                    by_code.try_emplace(function, kWhy);
                }
            }
        }
        std::set<std::uint64_t> wide;
        for (const std::uint64_t start : starts)
            for (const std::uint64_t to : uses_of(start).wide) {
                if (gives_64(to)) continue;
                wide.insert(to);
                by_code.try_emplace(start, "it uses the upper half of a function's 64 bits, which its C has as 32");
            }
        for (std::vector<std::uint64_t> left(wide.begin(), wide.end()); !left.empty();) {
            const std::uint64_t function = left.back();
            left.pop_back();
            by_code.try_emplace(function, "its caller reads EDX as it left it, and its C says 32 bits");
            for (const std::uint64_t to : uses_of(function).passes)
                if (!gives_64(to) && wide.insert(to).second) left.push_back(to);
        }
        // What the module takes off the stack behind a call says how many arguments that function has at least: C that gives it fewer lost one (CS3KIT opened
        // its own file with two of four, MSVCRT40's iswpunct asked iswctype for no kind).
        std::map<std::uint64_t, std::uint32_t> takes;
        for (const std::uint64_t start : starts)
            for (const auto& [called, words] : uses_of(start).cleaned) {
                const auto [known, first] = takes.try_emplace(called, words);
                if (!first) known->second = std::min(known->second, words);
            }
        for (const std::uint64_t start : starts) {
            const auto name = at.find(start);
            const std::string* const text = name == at.end() ? nullptr : m.texts.find(name->second);
            if (text == nullptr) continue;
            for (const std::uint64_t called : uses_of(start).branches) {
                const auto words = takes.find(called);
                const auto its = at.find(called);
                if (words != takes.end() && its != at.end() && gives_fewer_than(*text, its->second, words->second))
                    by_code.try_emplace(start, std::format("it gives {} fewer arguments than the module does", its->second));
            }
        }
        // A library's method takes its object in ECX, and C has no word for that: `mov ecx, text / jmp [MFC30's constructor of CString]` was a call without
        // one in FONTVIEW. The name says which it is; of an import by number, that ECX was given a value for it.
        static const Regex method(R"(^\?.*@@[A-Z]AE)");
        std::set<std::uint64_t> unsaid;   // (stubs of an import by number that nothing says the arguments of: their callers' C has none)
        std::map<std::uint64_t, std::string> stubs;
        for (const std::uint64_t start : starts)
            if (const Pieces32::Uses uses = uses_of(start); uses.stub && uses.imports.size() == 1) {
                stubs[start] = pieces->import_name(*uses.imports.begin());
                const auto name = at.find(start);
                const std::string* const text = name == at.end() ? nullptr : m.texts.find(name->second);
                if ((stubs[start].empty() || stubs[start][0] == '#') && text != nullptr && text->find("(void)") != std::string::npos) unsaid.insert(start);
            }
        // (one known by its name, whose C says no arguments either: right for GetLastError, but OLE32 pushes two for wcscpy's stub, and MFC30's for memset's)
        std::set<std::uint64_t> untold;
        for (const auto& [start, import] : stubs)
            if (const auto name = at.find(start); name != at.end())
                if (const std::string* const text = m.texts.find(name->second); text != nullptr && text->find("(void)") != std::string::npos) untold.insert(start);
        for (const std::uint64_t start : starts) {
            const Pieces32::Uses uses = uses_of(start);
            const auto name = at.find(start);
            const std::string* const text = name == at.end() ? nullptr : m.texts.find(name->second);
            if (text == nullptr) continue;
            if (std::ranges::any_of(uses.pushed_to, [&](std::uint64_t a) { return untold.contains(a); }) ||
                std::ranges::any_of(uses.pushed, [&](const std::string& i) {
                    const std::string import = pieces->import_name(i);
                    const std::size_t called = import.empty() ? std::string::npos : text->find(import + "()");
                    return called != std::string::npos && (called == 0 || (!std::isalnum(static_cast<unsigned char>((*text)[called - 1])) && (*text)[called - 1] != '_'));
                }))
                by_code.try_emplace(start, "it pushes arguments for an import its C gives none");
        }
        for (const std::uint64_t start : starts) {
            const Pieces32::Uses uses = uses_of(start);
            const auto is_method = [&](const std::string& name) { return method.search(name).has_value(); };
            const bool object = std::ranges::any_of(uses.imports, [&](const std::string& i) { return is_method(pieces->import_name(i)); }) ||
                                std::ranges::any_of(uses.branches, [&](std::uint64_t a) { const auto s = stubs.find(a); return s != stubs.end() && is_method(s->second); }) ||
                                std::ranges::any_of(uses.given, [&](const std::string& i) { return pieces->import_name(i).empty(); }) ||
                                std::ranges::any_of(uses.given_to, [&](std::uint64_t a) { const auto s = stubs.find(a); return s != stubs.end() && s->second.empty(); });   // (no name: a number)
            if (object) by_code.try_emplace(start, "it calls a library's method, which takes its object in a register");
            if (std::ranges::any_of(uses.branches, [&](std::uint64_t a) { return unsaid.contains(a); })) by_code.try_emplace(start, "it calls an import whose arguments nothing says");
        }
        // The C library's _CIpow, _CIsin and _ftol take their numbers on the floating-point stack, which a call in C has no word for. (Where the decompiler
        // knows the call of _ftol, the C has a cast in its place.)
        static const Regex float_helper(R"(^_(?:CI[a-z]\w*|ftol\w*)$)"), called_without(R"(\b_ftol\w*\()");
        std::set<std::uint64_t> on_the_stack;
        for (const std::uint64_t start : starts) {
            const auto name = at.find(start);
            const auto stub = stubs.find(start);
            const std::string known = stub != stubs.end() ? stub->second : name != at.end() ? name->second : std::string();
            const bool floats = pieces->takes_floats(start);
            if (floats) by_code.try_emplace(start, "it takes its numbers on the floating-point stack");
            if (floats || (known.starts_with("_CI") && float_helper.test(known))) on_the_stack.insert(start);
            if (own_front::wanted() && name != at.end() && is_compilers_routine32("_" + name->second)) by_code.try_emplace(start, "a routine that the compiler itself calls (its C would call itself)");
        }
        for (const std::uint64_t start : starts) {
            const Pieces32::Uses uses = uses_of(start);
            const auto name = at.find(start);
            const std::string* const text = name == at.end() ? nullptr : m.texts.find(name->second);
            if (std::ranges::any_of(uses.branches, [&](std::uint64_t a) { return on_the_stack.contains(a); }) ||
                std::ranges::any_of(uses.imports, [&](const std::string& i) { return float_helper.test(pieces->import_name(i)); }) ||
                (text != nullptr && called_without.test(*text)))
                by_code.try_emplace(start, "it calls a function that takes its numbers on the floating-point stack");
        }
        // What reaches one of them with values in registers is one too: a jump into its middle (`mov cl, 2 / mov edx, 71000h / jmp` into the thunks'
        // common end), a call of one that reads registers its C says nothing set.
        // (The segment registers are nobody's to give: they hold the same everywhere, and one that loads them is one of these itself.)
        static const Regex given(R"(\b(?:in_(?!(?:EAX|[C-G]S|SS|[FG]S_OFFSET)\b)[A-Z]\w*|unaff_(?![FG]S_OFFSET\b)\w+)\b)");
        std::map<std::uint64_t, bool> reads;
        const auto reads_registers = [&](std::uint64_t start) {
            const auto [it, first] = reads.try_emplace(start, false);
            if (first)
                if (const auto name = at.find(start); name != at.end())
                    if (const std::string* text = m.texts.find(name->second)) it->second = given.search(*text).has_value();
            return it->second;
        };
        for (bool more = true; more;) {
            more = false;
            for (const std::uint64_t start : starts) {
                if (by_code.contains(start)) continue;
                for (const std::uint64_t a : uses_of(start).branches) {
                    const auto in = pieces->holder(a);
                    if (!in || !by_code.contains(*in) || (*in == a && !reads_registers(a))) continue;
                    by_code[start] = "it goes on into one of them, or gives it values in registers";
                    more = true;
                    break;
                }
            }
        }
        // (a table of pointers between two functions is no place inside one; what is a text the listing has said: it has no instruction there)
        std::set<std::uint64_t> sites;
        for (const std::uint64_t rva : address_words) sites.insert(image_base + rva);
        const auto in_code = [&](std::uint64_t address) {
            return std::ranges::any_of(pe.sections(), [&](const formats::pe::Section& x) {
                const std::uint64_t first = image_base + x.virtual_address;
                return address >= first && address < first + std::max(x.virtual_size, x.raw_size) && x.is_code();
            });
        };
        for (const std::uint64_t rva : address_words) {
            const std::uint64_t site = image_base + rva;
            const auto word = pe.read_rva(rva, 4);
            if (!word || word->size() < 4) continue;
            const std::uint64_t target = (*word)[0] | ((*word)[1] << 8) | ((*word)[2] << 16) | (static_cast<std::uint64_t>((*word)[3]) << 24);
            if (std::ranges::binary_search(starts, target)) {
                if (at.contains(target) || m.by_va.contains(static_cast<ct::Va>(target)) || !pieces->instruction(target)) continue;
                by_code.try_emplace(target, "no C was made for it");   // (nor a name: OLE32's tables name virtual methods nothing else does)
                middles.insert(target);
                continue;
            }
            const auto in = pieces->holder(target);
            if (!in || !pieces->instruction(target)) continue;
            // (a table in a data section is in no function, though the last of the code is the one before it: URLMON's exception tables)
            // (nor is one in front of the first function: KERNEL32's, which KRNL386 calls it through)
            const auto from = in_code(site) && !at.empty() && site >= at.begin()->first ? pieces->holder(site) : std::nullopt;
            if (from) {
                // (an instruction's own: the piece it is in brings the other. A table of a function's cases stays beside its instructions, and is
                // no more needed where the function is C)
                if (!pieces->in_table(site)) continue;
                // (a table another function reads is carried as data, whatever its own is: DDHELP's and ICCVID's code addresses)
                const auto carried = read_only.wanted.upper_bound(site);
                if (!by_code.contains(*from) && (carried == read_only.wanted.begin() || *std::prev(carried) < *from)) continue;
                if (*from == *in && pieces->code(target)) {
                    by_code.try_emplace(*in, "the data points into the middle of it");
                    middles.insert(target);
                    continue;
                }
            }
            // (nor is a text or a number behind the last function a place in that: SHDOCVW's table of names)
            if (sites.contains(target) || !pieces->code(target)) {
                read_only.wanted.insert(target);
                continue;
            }
            by_code.try_emplace(*in, "the data points into the middle of it");
            middles.insert(target);
        }
        // (an export no function was made at: its instructions are carried with the piece they are in -- VSWPF's VwStreamRead, one switch of 7 KB)
        for (const definitions::Export& e : iface.exports) {
            const auto* address = std::get_if<std::uint64_t>(&e.address);
            if (e.kind != definitions::ExportKind::Code || address == nullptr || at.contains(*address) || !in_code(*address)) continue;
            const auto in = std::ranges::binary_search(starts, *address) ? std::optional<std::uint64_t>(*address) : pieces->holder(*address);
            if (!in || !pieces->instruction(*address) || !pieces->code(*address)) continue;
            by_code.try_emplace(*in, "an export no C was made for is in it");
            middles.insert(*address);
        }
        for (const auto& [start, why] : by_code)
            if (!at.contains(start))
                if (const auto n = m.by_va.find(static_cast<ct::Va>(start)); n != m.by_va.end()) at[start] = n->second;
    }
    const auto extra = [&](const std::string& stem, const std::string& text) { return builder.compile(cc, cflags, folder, stem, text); };
    const decompile::data::FunctionAt32 at_get = [&](std::uint64_t address) -> std::optional<std::string> {
        if (middles.contains(address)) return std::format("codebreaker_at_{:x}", address);
        const auto it = at.find(address);
        return it == at.end() ? std::nullopt : std::optional<std::string>(it->second);
    };
    std::string middle_declarations;
    for (const std::uint64_t a : middles) middle_declarations += std::format("extern int __cdecl codebreaker_at_{:x}();\n", a);
    const std::string file_name = original.filename().string();

    // Exported data is cut out of its section as an object under its own name. That is tried first; if the compiler does not keep the pieces of a
    // section together, the sections are written whole and the data exports are reported missing.
    std::map<std::uint64_t, std::string> exported;
    for (const definitions::Export& e : iface.exports) {
        const auto* address = std::get_if<std::uint64_t>(&e.address);
        if (e.kind != definitions::ExportKind::Data || address == nullptr) continue;
        if (!e.has_name()) exported[*address] = std::format("ordinal_{}", e.ordinal);   // (MPR's thunk table is export 9, by its number alone)
        else if (text::is_identifier(*e.name) && !m.texts.contains(*e.name)) exported[*address] = *e.name;
    }
    std::string header = m.preamble;
    functions::Texts texts(m.texts.begin(), m.texts.end());
    std::optional<std::string> data_object;
    std::vector<std::map<std::uint64_t, std::string>> attempts;
    if (!exported.empty()) attempts.push_back(exported);
    attempts.emplace_back();
    std::shared_ptr<decompile::data::Data> d;
    std::vector<std::string> slot_lines;   // the imports whose slot the C reads as a number, for the linker
    std::map<std::string, std::map<std::string, std::string, std::less<>>> relocated_words;   // (by function: l2cc::BuiltFunction::words)
    // What the functions use that no data section holds: texts and tables the compiler kept beside the code (SHELL32's C used 1100 of them at the
    // original's addresses, where its image has something else).
    read_only.starts = starts;
    if (pieces) {   // (a table inside a function ends where its code goes on)
        std::vector<std::uint64_t> more = pieces->code_after_data();
        // (what stands in front of the first function is tables, though some read as instructions: facts about OLEAUT32's frames, a list of HLINK's)
        std::erase_if(more, [&](std::uint64_t a) { return !pieces->holder(a); });
        read_only.starts.insert(read_only.starts.end(), more.begin(), more.end());
        std::ranges::sort(read_only.starts);
    }
    // (an identifier a library exports from beside its code: AVIFIL32's, which nothing of its own names)
    if (pieces)
        for (const definitions::Export& e : iface.exports)
            if (const auto* address = std::get_if<std::uint64_t>(&e.address); address != nullptr && in_a_code_section(pe, *address) && !std::ranges::binary_search(starts, *address) && !pieces->code(*address))
                read_only.wanted.insert(*address);
    if (const decompile::data::Data plain = decompile::data::data32(pe, file_name, at_get); plain.movable) {
        const auto constants = decompile::data::address_constants(pe, starts);
        const auto want = [&](const decompile::data::Relocated& r) {
            for (const std::uint64_t a : r.lost)   // (instructions copied as bytes would jump beside where they mean: such a C function stays assembly)
                if (!pieces || !pieces->holder(a) || (!pieces->code(a) && !pieces->within_instruction(a) && !past.contains(a))) read_only.wanted.insert(a);
        };
        want(decompile::data::relocate_header(m.preamble, plain));
        for (const std::string& n : placed) {
            if (const auto addresses = constants.find(va.at(n)); addresses != constants.end())
                want(decompile::data::relocate_text(m.texts.at(n), addresses->second, plain, at_get));
        }
    }
    for (const auto& named : attempts) {
        // (what a carried table points at beside the code and nothing has -- an identifier that reads as instructions, MSSHRUI's -- is carried too)
        for (bool more = true; more;) {
            more = false;
            d = std::make_shared<decompile::data::Data>(decompile::data::data32(pe, file_name, at_get, named, &read_only));
            for (const decompile::data::Unresolved& u : d->unresolved)
                for (const formats::pe::Section& x : pe.sections())
                    if (x.is_code() && u.target >= image_base + x.virtual_address && u.target < image_base + x.virtual_address + x.raw_size && read_only.wanted.insert(u.target).second) more = true;
        }
        b.data = d;
        if (!d->movable) {
            b.data_error = "the module has no relocation table, so nothing says which numbers are addresses";
            exported.clear();
            break;
        }
        const decompile::data::Relocated relocated = decompile::data::relocate_header(m.preamble, *d);
        header = relocated.text + middle_declarations;
        b.lost_addresses = relocated.lost.size();   // globals that are in no carried section
        // An import's slot read as a number (the address of a variable of MFC's): the linker's own slot, by its name `__imp_` and the import's symbol.
        slot_lines.clear();
        for (const formats::pe::Import& i : pe.imports()) {
            const std::string place = std::format(")0x{:08x})", i.slot_va);
            if (i.name.empty() || header.find(place) == std::string::npos) continue;
            const std::string symbol = std::format("_codebreaker_slot_{}", slot_lines.size());
            header = text::replace_all(header, place, ")&_imp_" + symbol + ")") + "extern int _imp_" + symbol + ";\n";
            const std::string file = text::upper(i.dll.substr(0, i.dll.rfind('.')));
            slot_lines.push_back(i.name[0] == '#' ? std::format("import '{}' '{}'.{}", symbol, file, i.name.substr(1)) : std::format("import '{}' '{}'.'{}'", symbol, file, i.name));
            if (b.lost_addresses > 0) --b.lost_addresses;
        }
        fs::write_text(folder / "m.h", header);
        std::vector<std::string> data_flags(cflags.begin(), cflags.end());
        data_flags.push_back("-d" + std::string(decompile::data::kDefinesShared));
        const std::string why = builder.compile(cc, data_flags, folder, "data", d->source);
        if (!why.empty()) {
            b.data_error = "the data does not compile: " + why;
        } else if (decompile::data::layout_holds(builder.object(folder / "data.obj"), *d)) {
            data_object = "data.obj";
            exported = named;
            break;
        } else {
            b.data_error = "the compiler did not keep the pieces of a section together";
        }
    }
    std::string problems;
    if (data_object) {
        b.data_error.clear();
        const auto constants = decompile::data::address_constants(pe, starts);
        texts.clear();
        for (const std::string& n : placed) {
            const auto addresses = constants.find(va.at(n));
            const decompile::data::Relocated relocated = decompile::data::relocate_text(m.texts.at(n), addresses != constants.end() ? addresses->second : std::set<std::uint64_t>(), *d, at_get,
                                                                                              image_base + 0x1000, image_base + pe.optional_header().image_size);
            if (pieces && !relocated.lost.empty()) by_code.try_emplace(va.at(n), std::format("its C has the address {:x} as a number", relocated.lost.front()));
            texts[n] = relocated.text;
            if (!relocated.words.empty()) relocated_words[n] = relocated.words;
            b.lost_addresses += relocated.lost.size();
            for (const auto& address : relocated.lost) problems += std::format("unplaced\t{}\t{:x}\n", n, address);
        }
    } else {
        header = m.preamble;
        exported.clear();
    }
    // (CB_C_FROM=<folder>: as in a 16-bit build, <name>.c there is compiled in place of the function's own text)
    if (const std::optional<std::string> from = env::get("CB_C_FROM"); from && !from->empty())
        for (const std::string& n : placed)
            if (const stdfs::path given = stdfs::path(*from) / (n + ".c"); stdfs::exists(given)) texts[n] = fs::read_text(given);
    // (there is no such function to call: the instructions go through the slot)
    if (pieces && !slots.empty())
        for (const std::string& n : placed)
            if (names_one_of(texts.at(n), slots)) by_code.try_emplace(va.at(n), "its C names a slot of the import address table as a function");
    functions::Compiled compiled = builder.compile_all(cc, cflags, header, texts, placed, folder);
    b.refused = compiled.dropped;
    std::vector<std::string> asm_lines;
    bool has_front = false;   // (front.obj: a table at the module's very beginning)
    std::map<std::string, std::string> asm_symbols;   // {function: the symbol it is linked under} of those written as instructions
    if (pieces && data_object) {
        for (const auto& [name, why] : compiled.dropped) by_code.try_emplace(va.at(name), "the compiler rejects its C: " + why);
        std::set<std::string> declared;
        {
            static const Regex called(R"(\b([A-Za-z_]\w*)\s*\()");
            std::set<std::string> in_header;
            called.for_each_match(header, [&](const RegexMatch& c) { in_header.insert(std::string(c.group(1))); return true; });
            for (const auto& [address, name] : at)
                if (in_header.contains(name)) declared.insert(name);
        }
        const std::map<std::string, std::string> symbols = decorated(declared, extra, builder, folder);
        const auto function = [&](std::uint64_t address) -> std::optional<std::string> {
            const auto name = at.find(address);
            if (name == at.end()) return std::nullopt;
            const auto symbol = symbols.find(name->second);
            if (symbol != symbols.end()) return symbol->second;
            return by_code.contains(address) ? std::optional<std::string>("_" + name->second) : std::nullopt;
        };
        const auto data = [&](std::uint64_t address) -> std::optional<std::string> {
            for (const decompile::data::Part& p : d->parts)
                if (p.va <= address && address < p.va + p.size) return std::format("_{}+0x{:x}", p.symbol, address - p.va);
            const auto end_of = [&](bool apart) -> std::optional<std::string> {
                const decompile::data::Part* const p = d->ends_at(address, apart);
                return p != nullptr ? std::optional(std::format("_{}+0x{:x}", p->symbol, p->size)) : std::nullopt;
            };
            if (const auto end = end_of(false)) return end;
            // (a place no section reaches: the end of a table that is the last of its section, SAGE's, or `[table - one element + ecx]` of one that is
            // the first of the next, DPLAY's)
            static constexpr std::uint64_t kBeside = 0x1000;
            const formats::pe::Section* before = nullptr;
            for (const formats::pe::Section& s : pe.sections()) {
                const std::uint64_t from = image_base + s.virtual_address;
                if (address >= from && address < from + s.virtual_size) return std::nullopt;
                if (address >= from && (before == nullptr || s.virtual_address > before->virtual_address)) before = &s;
            }
            // (a table beside the code that is the last thing of its section: SYNCUI's menu was filled from there on to the data, and Explorer ended)
            if (const auto end = end_of(true)) return end;
            const auto beside = [&](bool after) -> std::optional<std::string> {
                const decompile::data::Part* best = nullptr;
                for (const decompile::data::Part& p : d->parts) {
                    if (p.apart || (after ? p.va <= address || p.va - address > kBeside : p.va + p.size > address || address - p.va - p.size > kBeside)) continue;
                    if (best == nullptr || (after ? p.va < best->va : p.va > best->va)) best = &p;
                }
                if (best == nullptr) return std::nullopt;
                return after ? std::format("_{}-0x{:x}", best->symbol, best->va - address) : std::format("_{}+0x{:x}", best->symbol, address - best->va);
            };
            const bool code = before != nullptr && (before->characteristics & 0x20u) != 0;   // (IMAGE_SCN_CNT_CODE)
            const auto place = beside(code);
            return place ? place : beside(!code);
        };
        std::map<std::uint64_t, std::string> wanted;
        for (const auto& [start, why] : by_code) wanted[start] = function(start).value_or(std::string());
        const std::optional<Pieces32::Section> kept = section_found_by_name(pe);
        const auto before_data = [&](std::uint64_t address) -> std::optional<std::string> {
            static constexpr std::uint64_t kBefore = 0x2000;   // (a window's own messages begin at 400h, so four bytes each at 1000h)
            const formats::pe::Section *in = nullptr, *next = nullptr;
            for (const formats::pe::Section& s : pe.sections()) {
                const std::uint64_t from = image_base + s.virtual_address;
                if (address >= from && address < from + s.virtual_size) in = &s;
                if (address < from && (next == nullptr || s.virtual_address < next->virtual_address)) next = &s;
            }
            if (in == nullptr || next == nullptr || !in->is_code() || next->is_code()) return std::nullopt;
            for (const decompile::data::Part& p : d->parts)
                if (p.va == image_base + next->virtual_address && p.va - address <= kBefore) return std::format("_{}-0x{:x}", p.symbol, p.va - address);
            return std::nullopt;
        };
        Pieces32::Object made = pieces->write(wanted, middles, function, data, kept, before_data);
        std::string failed = made.symbols.empty() ? std::string() : assemble32(folder, "asm", made.source);
        // (a jump whose short form does not reach any more: what lies between names something of another length here -- WINHLP32's)
        for (int rounds = 0; rounds < 32 && failed.find("short jump is out of range") != std::string::npos; ++rounds) {
            static const Regex far_off(R"(asm\.asm:(\d+): error: short jump is out of range)");
            std::set<std::size_t> at_lines;
            far_off.for_each_match(failed, [&](const RegexMatch& c) { at_lines.insert(text::parse_int<std::size_t>(c.group(1)).value_or(0)); return true; });
            std::string longer;
            std::size_t number = 0, changed = 0;
            for (const std::string_view line : text::split(made.source, '\n')) {
                if (number++ != 0) longer += '\n';
                const std::size_t cut = at_lines.contains(number) ? line.find(" short ") : std::string_view::npos;
                if (cut == std::string_view::npos) longer += line;
                else longer += std::string(line.substr(0, cut)) + " near " + std::string(line.substr(cut + 7)), ++changed;
            }
            if (changed == 0) break;
            made.source = std::move(longer);
            failed = assemble32(folder, "asm", made.source);
        }
        if (!failed.empty()) {
            b.assembly_refused["(the module)"] = failed;
        } else {
            asm_lines = made.link;
            const std::set<std::uint64_t> cleanups = symbols::cpp_eh::x86::cleanups(pe);
            for (const auto& [start, symbol] : made.symbols) {
                const auto name = at.find(start);
                if (name == at.end()) continue;
                asm_symbols[name->second] = symbol;
                compiled.stems.erase(name->second);
                compiled.dropped.erase(name->second);
                const auto why = by_code.find(start);
                std::string reason = why != by_code.end() ? why->second : "another of them goes on into it";
                if (cleanups.contains(start)) {
                    ++b.assembled_cleanups;
                    reason.insert(0, "the compiler's own, it cleans up after a C++ exception: ");
                }
                b.assembled[name->second] = std::move(reason);
            }
        }
        // The front of a module that always lies at one address, when it is a table and no function: another module reads it there by number
        // (KRNL386 calls KERNEL32 through the words at BFF71000h). It is linked first, so it stays the front.
        const auto sections = pe.sections();
        if (pe.base_relocs().empty() && !sections.empty() && sections.front().is_code() && !address_words.empty()) {
            const std::uint64_t from = image_base + sections.front().virtual_address;
            const auto first = at.lower_bound(from);
            const auto word = std::ranges::lower_bound(address_words, from - image_base);
            if (first != at.end() && first->first > from && word != address_words.end() && image_base + *word + 4 <= first->first) {
                const ByteView bytes = pe.section_data(sections.front());
                std::set<std::string> names;
                std::string body, why;
                for (std::uint64_t place = from; place < first->first;) {
                    const std::size_t k = static_cast<std::size_t>(place - from);
                    if (!std::ranges::binary_search(address_words, place - image_base)) {
                        body += std::format("    db 0x{:02x}\n", bytes[k]);
                        ++place;
                        continue;
                    }
                    const std::uint64_t target = bytes[k] | (bytes[k + 1] << 8) | (bytes[k + 2] << 16) | (static_cast<std::uint64_t>(bytes[k + 3]) << 24);
                    const auto under = made.symbols.find(target);
                    const auto name = failed.empty() && under != made.symbols.end() ? std::optional<std::string>(under->second)
                                      : failed.empty() && middles.contains(target)  ? std::optional<std::string>(std::format("_codebreaker_at_{:x}", target))
                                      : function(target)                            ? function(target)
                                                                                    : data(target);
                    if (!name) {
                        why = std::format("nothing of the build is at {:x}, which the front of the module names", target);
                        break;
                    }
                    names.insert(name->substr(0, name->find_first_of("+-")));
                    body += "    dd " + *name + "\n";
                    place += 4;
                }
                std::string front;
                for (const std::string& n : names) front += "extern " + n + "\n";
                front += "\nsegment _FRONT use32 class=CODE align=16\n" + body;
                if (why.empty()) why = assemble32(folder, "front", front);
                if (why.empty()) has_front = true;
                else b.assembly_refused["(the front)"] = why;
            }
        }
        for (const auto& [start, why] : made.refused) b.assembly_refused[at.contains(start) ? at.at(start) : std::format("{:x}", start)] = why;
    }
    const std::map<std::string, std::string>& stems = compiled.stems;
    if (env::flag("CB_L2CC_MEASURE")) measure_through_l2_32(b.name, m, builder, stems, header, env, folder, relocated_words);
    b.rejected = compiled.dropped;
    for (const auto& [name, why] : b.assembled) problems += std::format("assembled\t{}\t{}\n", name, why);
    for (const auto& [name, why] : b.assembly_refused) problems += std::format("refused\t{}\t{}\n", name, why);
    for (const auto& [name, why] : b.rejected) problems += std::format("rejected\t{}\t{}\n", name, why);
    if (d)
        for (const decompile::data::Unresolved& u : d->unresolved) problems += std::format("number\t{}\t{}\n", u.where, u.why);
    fs::write_text(folder / "problems.txt", problems);   // (what the counts of the report stand for, a line each)
    std::vector<std::string> objects;
    for (const std::string& n : placed) {
        if (const auto stem = stems.find(n); stem != stems.end()) objects.push_back(stem->second + ".obj");
    }
    if (data_object) objects.push_back(*data_object);
    std::map<std::string, PublicSymbol> publics = publics_of(s, folder, stems);
    for (const auto& [name, symbol] : asm_symbols) publics[name] = PublicSymbol{symbol, "asm.obj"};
    if (!asm_symbols.empty()) objects.push_back("asm.obj");
    std::optional<std::string> entry;
    if (pe.header().entry_rva != 0) entry = at_get(image_base + pe.header().entry_rva);
    std::optional<std::string> start;
    if (entry && publics.contains(*entry)) {
        start = publics.at(*entry).symbol;
        b.entry = *entry + ", the function at the original's entry point";
    } else if (pe.header().is_dll()) {
        const std::string why = extra("entry", "int __stdcall codebreaker_entry(int4 module, int4 reason, int4 reserved)\n{\n  return 1;\n}\n");
        if (!why.empty()) {   // the header itself does not compile
            b.error = "the module's header does not compile: " + why;
            return std::nullopt;
        }
        objects.push_back("entry.obj");
        start = "_codebreaker_entry@12";
        b.entry = pe.header().entry_rva != 0 ? "a stand-in that reports success (the original's entry point has no reconstruction)"
                                              : "a stand-in that reports success (the original has no entry point)";
    } else {
        b.entry = "NONE: the program's entry point has no reconstruction";
    }
    constexpr std::uint16_t kConsoleSubsystem = 3;
    std::vector<std::string> lines = {std::string("format windows nt") + (pe.header().is_dll() ? " dll" : ""),
                                      std::string("runtime ") + (pe.optional_header().subsystem == kConsoleSubsystem ? "console" : "windows") + "=4.0",
                                      "name m.dll",
                                      "option quiet, map, caseexact",
                                      std::format("option modname='{}'", iface.name),
                                      std::format("option offset=0x{:X}", image_base)};
    const bool has_library = !own_front::wanted();   // (else the routines our code calls are ours: library_routines32)
    if (has_library) {
        lines.push_back("libpath " + fs::to_text(ow.lib_dir(toolchain::watcom::Target::Win32)));
        lines.push_back("libpath " + fs::to_text(ow.lib_dir(toolchain::watcom::Target::Win32).parent_path()));   // (the libraries of floating point)
    }
    // The original's DOS part, where it is a program of its own and not the usual message: XCOPY32 and REGEDIT are used from DOS as well.
    constexpr std::uint32_t kMessageEnds = 0x200;
    const Bytes program = fs::read_file(original);
    if (const auto dos = formats::detect::dos_header(ByteView(program).first(std::min<std::size_t>(program.size(), 0x40))); dos && dos->new_header > kMessageEnds)
        if (const auto stub = write_dos_stub(original, folder)) {
            lines.push_back("option stub=" + *stub);
            lines.push_back("option stubverbatim");
        }
    // The stack and the heap a program asks for (a library has no stack of its own).
    const formats::pe::OptionalHeader& asked = pe.optional_header();
    if (!pe.header().is_dll() && asked.stack_reserve != 0) lines.push_back(std::format("option stack=0x{:x}", asked.stack_reserve));
    if (!pe.header().is_dll() && asked.stack_commit != 0) lines.push_back(std::format("commit stack=0x{:x}", asked.stack_commit));
    if (asked.heap_reserve != 0) lines.push_back(std::format("option heapsize=0x{:x}", asked.heap_reserve));
    if (asked.heap_commit != 0) lines.push_back(std::format("commit heap=0x{:x}", asked.heap_commit));
    if (start && !start->empty()) lines.push_back("option start=" + quote_symbol(*start));
    if (has_front) lines.push_back("file front.obj");
    for (const std::string& o : objects) lines.push_back("file " + o);
    if (data_object && std::ranges::any_of(d->parts, &decompile::data::Part::shared)) lines.push_back("segment " + std::string(decompile::data::kSharedSegment) + " shared");
    const bool all_shared = data_object && shares_all_it_writes(pe);
    if (all_shared) {
        lines.push_back("segment class 'DATA' shared");   // (not `segment type data`: wlink takes that for the code)
        lines.push_back("segment class 'BSS' shared");
    }
    if (!resources::read_module(original).resources.empty()) {
        b.resources = resources::rebuild(ow, original, folder);
        if (b.resources->link_res) lines.push_back("option resource=" + b.resources->link_res->filename().string());
    }
    // the functions the original imports by name, bound to the same DLL; then those by ordinal (an ordinal is written as a bare number: `'MOD'.'@17'`
    // would be read as "take directives from the file 17"). An import whose own name is not a C name -- `_Name@12`, a C++ name -- is in the C text
    // with every other character turned into `_`; it is bound back here.
    static const Regex ordinal_import(R"(_?([A-Za-z0-9]+)_ord_(\d+)(?:@\d+)?)");
    const auto imported_by_ordinal = [&](const std::string& module, std::uint32_t ordinal) {
        return std::any_of(iface.imports.begin(), iface.imports.end(), [&](const definitions::Import& i) {
            const auto* number = std::get_if<std::uint32_t>(&i.what);
            return i.module == module && number != nullptr && *number == ordinal;
        });
    };
    std::map<std::string, std::pair<std::string, std::string>> odd;   // C spelling -> (module, the name)
    for (const definitions::Import& i : iface.imports) {
        const auto* name = std::get_if<std::string>(&i.what);
        if (name != nullptr && !text::is_identifier(*name)) odd[text::sanitize_identifier(*name)] = {i.module, *name};
    }
    const std::set<std::string> import_names(m.imports.begin(), m.imports.end());
    std::set<std::string> seen;
    lines.insert(lines.end(), asm_lines.begin(), asm_lines.end());
    lines.insert(lines.end(), slot_lines.begin(), slot_lines.end());
    for (const std::string& o : objects) {
        const Bytes obj = builder.object(folder / o);
        std::vector<std::string> binds = s.import_lines32 ? s.import_lines32(obj, original, import_names) : std::vector<std::string>();
        for (const std::string& sym : formats::omf::externs(obj)) {
            if (const auto mm = ordinal_import.full_match(sym)) {
                const std::string module = text::upper(mm->group(1));
                const std::uint32_t ordinal = text::parse_int<std::uint32_t>(mm->group(2)).value_or(0);
                if (imported_by_ordinal(module, ordinal)) binds.push_back(std::format("import '{}' '{}'.{}", sym, module, ordinal));
            }
            std::string plain = sym.starts_with("_") ? sym.substr(1) : sym;
            if (const std::size_t at_sign = plain.rfind('@'); at_sign != std::string::npos && at_sign + 1 < plain.size() &&
                std::all_of(plain.begin() + static_cast<std::ptrdiff_t>(at_sign) + 1, plain.end(), [](char ch) { return ch >= '0' && ch <= '9'; }))
                plain.erase(at_sign);   // @\d+$
            if (const auto name = odd.find(plain); name != odd.end()) binds.push_back(std::format("import '{}' '{}'.'{}'", sym, name->second.first, name->second.second));
        }
        for (const std::string& line : binds) {
            if (!line.empty() && seen.insert(line).second) lines.push_back(line);
        }
    }
    // OpenWatcom's part of a `__try` unwinds the stack with the system's RtlUnwind: KERNEL32's, or the module's own where that is KERNEL32.
    const bool tries = std::ranges::any_of(at, [&](const auto& f) {
        const std::string* const text = by_code.contains(f.first) ? nullptr : m.texts.find(f.second);
        return text != nullptr && text->find("__try {") != std::string::npos;
    });
    if (tries && std::ranges::none_of(pe.exports(), [](const formats::pe::Export& e) { return e.name == "RtlUnwind"; })) lines.push_back("import '_RtlUnwind@16' 'KERNEL32'.'RtlUnwind'");
    // (a library whose file is no .DLL is asked for by its whole name: WINSPOOL.DRV)
    for (const formats::pe::Import& i : pe.imports()) {
        const std::string file = text::upper(i.dll);
        const std::size_t dot = file.rfind('.');
        if (dot == std::string::npos || file.substr(dot) == ".DLL") continue;
        for (std::string& line : lines) {
            if (!line.starts_with("import ")) continue;
            const std::string bare = " '" + file.substr(0, dot) + "'.", plain = " " + file.substr(0, dot) + ".";
            if (const std::size_t q = line.find(bare); q != std::string::npos) line.replace(q, bare.size(), " '" + file + "'.");
            else if (const std::size_t p = line.find(plain); p != std::string::npos) line.replace(p, plain.size(), " '" + file + "'.");
        }
    }
    // A piece of data with no symbol of its own -- its name is none of C's (MSVCRT40's `??_7exception@@6B@`), or its section is written whole -- is exported
    // as the object it lies in, and its place in that added when the module is linked: GUIDE.EXE did not start without MCM's g_GuidePID.
    std::map<std::uint32_t, std::uint32_t> further;
    const auto inside = [&](const definitions::Export& e, std::uint64_t address) -> std::optional<std::string> {
        if (!data_object) return std::nullopt;
        for (const decompile::data::Part& p : d->parts)
            if (p.va <= address && address < p.va + p.size) {
                further[static_cast<std::uint32_t>(e.ordinal)] = static_cast<std::uint32_t>(address - p.va);
                return "_" + p.symbol;
            }
        return std::nullopt;
    };
    const definitions::SymbolAt symbol_at = [&](const definitions::Export& e) -> std::optional<std::string> {
        const auto* address = std::get_if<std::uint64_t>(&e.address);
        const std::uint64_t addr = address != nullptr ? *address : 0;
        if (e.kind == definitions::ExportKind::Data) {
            const auto it = exported.find(addr);
            return it == exported.end() ? inside(e, addr) : std::optional<std::string>("_" + it->second);
        }
        const auto fn = at.find(addr);
        if (fn == at.end() && middles.contains(addr) && !b.assembly_refused.contains("(the module)")) return std::format("_codebreaker_at_{:x}", addr);
        if (fn == at.end() || !publics.contains(fn->second)) return inside(e, addr);
        return publics.at(fn->second).symbol;
    };
    {
        definitions::Directives directives = definitions::export_directives(iface, symbol_at);
        lines.insert(lines.end(), directives.lines.begin(), directives.lines.end());
        b.exports_missing = std::move(directives.missing);
    }
    if (functions::with_wincompiler()) {
        std::vector<Bytes> made;
        for (const std::string& o : objects) made.push_back(builder.object(folder / o));
        if (const std::set<std::string> wanted = library_routines32_missing(made, lines); !wanted.empty()) {
            fs::write_file(folder / "library.obj", library_routines32_object(wanted));
            lines.push_back("file library.obj");
            const auto system = pe.exports();
            library_routines32_import_lines(wanted, lines, [&](const std::string& name) { return std::ranges::any_of(system, [&](const formats::pe::Export& e) { return e.name == name; }); });
        }
    }
    for (std::string_view x : text::split(toolchain::watcom::kRuntimeLibrary, '\n')) {
        if (has_library && !text::trim(x).empty()) lines.emplace_back(text::trim(x));
    }
    const auto link = [&] {
        return link_resolving(b, builder, wlink, env, folder, lines, [&](const std::string& symbol) { return stand_in_from_header(header, symbol); }, extra);
    };
    std::optional<stdfs::path> image = link();
    if (const auto moved = image ? another_place(original, pe, formats::pe::Image::open(*image).optional_header().image_size) : std::nullopt) {
        std::ranges::replace(lines, std::format("option offset=0x{:X}", image_base), std::format("option offset=0x{:X}", *moved));
        b.absent.clear();
        image = link();
    }
    // (a program that calls a stand-in, or has 0 for its data, runs and does something else. The usual build still delivers it and says so in its report)
    if (own_front::wanted() && image) {
        if (const std::string missing = missing_parts(b); !missing.empty()) {
            b.error = missing + " (CB_OWN_FRONT=0 builds the module as before, with these parts missing)";
            return std::nullopt;
        }
    }
    if (image && all_shared) share_imports(*image);
    if (image) move_exports(*image, further);
    if (image) carry_attached(*image, pe);
    b.stand_in_addresses.clear();
    for (const auto& [name, why] : b.rejected) b.stand_in_addresses.insert(Address(va.at(name)));
    // (each export declared as the back end wrote its function's heading from L2: m.declarations, as the 16-bit build does -- not read back off the
    // text; a function with no C has none)
    const std::string base = text::lower(original.stem().string());
    fs::write_text(folder / (base + ".def"), definitions::definition_file(iface, file_name));
    fs::write_text(folder / (base + "_public.h"), definitions::public_header(iface, file_name, [&](const definitions::Export& e) -> std::optional<std::string> {
        const auto* address = std::get_if<std::uint64_t>(&e.address);
        const auto fn = at.find(address != nullptr ? *address : 0);
        if (fn == at.end()) return std::nullopt;
        const auto declared = m.declarations.find(fn->second);
        return declared == m.declarations.end() ? std::nullopt : std::optional<std::string>(declared->second);
    }));
    // the module as one L2 tree, whatever each function came back as (docs/design/l2.md, "One tree for a whole module")
    b.l2_arena = std::make_shared<Arena>();
    b.l2 = module_document32(*b.l2_arena, b.name, m);
    json::save(folder / "module.l2.json", translate::l2::to_json(*b.l2), json::Style::PythonCompatible);
    return image;
}

}  // namespace cb::build::module

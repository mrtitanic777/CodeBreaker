// build/module_build16.cpp -- link a 16-bit Windows module (an NE image) from its reconstruction.
//
// Each function is compiled into a code segment named for the original segment it came from; the module's data is C (build/data), the
// functions that cannot be C are assembly (module_asm16), and the linker is told the original's segments, options and exports. A
// function the compiler rejects, or whose segment does not fit, becomes a stand-in and the module is linked again.

#include <algorithm>
#include <cstdio>
#include <format>
#include <map>
#include <set>

#include "base/cache.hpp"
#include "build/l2cc/measure.hpp"
#include "build/long_routines16.hpp"
#include "build/lost_segment.hpp"
#include "build/own_front.hpp"
#include "build/module_internal.hpp"
#include "build/source_form.hpp"
#include "build/x86link/x86link.hpp"
#include "decompile/calls16.hpp"
#include "decompile/period16.hpp"
#include "base/config.hpp"
#include "core/crypto.hpp"
#include "toolchain/msc6.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include <nlohmann/json.hpp>

#include "core/json.hpp"
#include "core/parallel.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "core/ascii.hpp"
#include "decompile/describe.hpp"
#include "formats/omf.hpp"
#include "symbols/prototypes.hpp"
#include "symbols/windows_declarations.hpp"
#include "l2/l2.hpp"
#include "l2/native_l2.hpp"

namespace cb::build::module {

using namespace internal;

namespace {

namespace desc = decompile::describe;
namespace ct = decompile::c_text;

// The linker's options for a segment as the original's flags say it was loaded: {flag bit, when set, when clear}.
struct SegmentOption {
    std::uint16_t bit;
    const char* set;
    const char* clear;
};
constexpr SegmentOption kSegmentOptions[] = {{0x40, "preload", "loadoncall"}, {0x10, "moveable", "fixed"}, {0x1000, "discardable", ""}, {0x20, "shared", "nonshared"}};

// A name of the first `n` characters... of a call's text: how many arguments the call at `open` (the index of its `(`) passes.
std::size_t count_call_arguments(std::string_view text, std::size_t open) {
    std::size_t depth = 0, arguments = 0;
    bool any = false;
    char quote = 0;
    for (std::size_t i = open; i < text.size(); ++i) {
        const char c = text[i];
        if (quote != 0) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
            any = true;
        } else if (c == '(' || c == '[' || c == '{') {
            if (++depth > 1) any = true;
        } else if (c == ')' || c == ']' || c == '}') {
            if (--depth == 0) return any ? arguments + 1 : 0;
        } else if (c == ',' && depth == 1) {
            ++arguments;
        } else if (!text::is_space(c)) {
            any = true;
        }
    }
    return any ? arguments + 1 : 0;
}

std::string escape_regex(std::string_view s) {
    std::string out;
    for (char c : s) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_')) out += '\\';
        out += c;
    }
    return out;
}

bool is_hex_lower(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }
using cb::text::is_word;

// A call the decompiler left as an address (`func_0x6e001000`) goes to the function reconstructed at that address -- when `lookup` says
// it can be reached; every other is left as it was.
std::string name_addressed_calls(std::string_view text, const std::function<std::optional<std::string>(std::uint64_t)>& lookup) {
    constexpr std::string_view kPrefix = "func_0x";
    std::string out;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t found = text.find(kPrefix, at);
        if (found == std::string_view::npos) break;
        const std::size_t digits = found + kPrefix.size();
        const bool boundary_before = found == 0 || !is_word(text[found - 1]);
        const bool eight = digits + 8 <= text.size() && std::all_of(text.begin() + static_cast<std::ptrdiff_t>(digits), text.begin() + static_cast<std::ptrdiff_t>(digits + 8), is_hex_lower);
        const bool boundary_after = digits + 8 >= text.size() || !is_word(text[digits + 8]);
        out.append(text.substr(at, found - at));
        if (boundary_before && eight && boundary_after) {
            const auto va = text::parse_int<std::uint64_t>(text.substr(digits, 8), 16);
            const std::optional<std::string> target = va ? lookup(*va) : std::nullopt;
            out += target ? *target : std::string(text.substr(found, kPrefix.size() + 8));
            at = digits + 8;
        } else {
            out += kPrefix;
            at = digits;
        }
    }
    out.append(text.substr(at));
    return out;
}

// What the build of one 16-bit module holds from step to step.
struct Ctx16 {
    const Services& services;
    Built& b;
    const stdfs::path& path;
    const ct::Module16& m;
    const stdfs::path& folder;
    formats::ne::Module ne;
    functions::Compiler cc;
    stdfs::path wlink, wasm;
    Env env;
    Segments segs;
    OrderedMap<std::uint64_t, std::string> by_va;
    OrderedMap<std::string, std::string> mtexts;   // the module's texts
    std::string mheader;
    Places at;
    std::vector<std::string> order;
    std::vector<std::string> cflags;               // the module's options, without the segment's
    std::map<std::string, std::string> stems;      // {name: object stem}
    std::map<std::uint32_t, std::vector<std::string>> by_segment;
    std::map<std::string, std::uint32_t> segment_of;
    std::map<std::string, std::string> texts;      // each function's text, its calls by address named
    // what the build's text passes wrote in place of a word of each function's text (`func_0x00011234` named, `in_AX` as 0), for
    // compiling the function's tree as the build compiled its text (CB_L2CC_MEASURE=1: l2cc::BuiltFunction::words)
    std::map<std::string, std::map<std::string, std::string, std::less<>>> words;
    std::map<std::int64_t, Bytes> carried;         // every data segment of the module the build carries
    std::uint32_t autodata = 0;
    std::set<std::string> forced;                  // functions rebuilt from their instructions
    std::map<std::string, PublicSymbol> publics;
    definitions::Interface iface;

    functions::FunctionBuilder& builder() const { return *services.builder; }
    void evidence(const std::string& n, const std::string& text) const {
        if (const auto it = b.origins.find(n); it != b.origins.end()) it->second.evidence.push_back(text);
    }
    // The compiler for code the build adds beside the functions: an entry stand-in, the interrupt routines, stand-ins.
    std::string extra(const std::string& stem, const std::string& text) const {
        std::vector<std::string> flags = cflags;
        flags.push_back("-nc=XCODE");
        if (stem == "data") flags.push_back("-dCODEBREAKER_DATA");   // (data.c defines the segments it declares)
        return builder().compile(cc, flags, folder, stem, text);
    }
    std::vector<std::string> flags_for(std::uint32_t seg) const {
        std::vector<std::string> flags = cflags;
        flags.push_back(std::format("-nt=CODE{}", seg));
        return flags;
    }
    // The functions the original framed by Windows 1.x's frame helper (`call helper / db locals, arguments` at their start), each with the
    // switch that frames its C by the same helper (x86cc's -zfh: its link symbol). The far helper's `mov ax, ds / nop` is an export the
    // loader patches to load the library's DS: Windows 1.01 USER's functions framed by USER_FARFRAME (1:889F, its export 300), compiled
    // with prologues of their own, ran on their callers' DS, and Windows hung at the MS-DOS Executive's hourglass.
    functions::ExtraFlags helper_framed() const {
        functions::ExtraFlags out;
        std::map<std::uint32_t, std::vector<std::int64_t>> calls;   // segment -> the places that call its helper
        for (const auto& [place, name] : at) {
            const auto sg = segs.find(place.seg);
            if (sg == segs.end() || sg->second.is_data()) continue;
            auto known = calls.find(place.seg);
            if (known == calls.end()) known = calls.emplace(place.seg, decompile::describe::frame_helper_calls(segment_bytes(sg->second))).first;
            if (!std::binary_search(known->second.begin(), known->second.end(), static_cast<std::int64_t>(place.off))) continue;
            const ByteView code = segment_bytes(sg->second);
            const std::int64_t helper = (static_cast<std::int64_t>(place.off) + 3 + static_cast<std::int16_t>(code[place.off + 1] | (code[place.off + 2] << 8))) & 0xFFFF;
            const auto h = at.find(Place{place.seg, static_cast<std::uint32_t>(helper)});
            if (h != at.end()) out[name] = {"-zfh=_" + h->second};
        }
        return out;
    }
    // The switches of single functions. Today's compiler gives every far function the entry for Windows; WinCompiler those whose original has it.
    functions::ExtraFlags of_functions() const {
        functions::ExtraFlags out = helper_framed();
        if (!functions::with_wincompiler()) return out;
        for (const auto& [place, name] : at) {
            const auto sg = segs.find(place.seg);
            if (sg == segs.end() || sg->second.is_data()) continue;
            const ByteView code = segment_bytes(sg->second);
            if (decompile::describe::windows_far_prologue(code, place.off) || decompile::describe::loader_gives_data(code, place.off)) out[name].push_back("-zW");
        }
        return out;
    }
    // Those and its segment's, for a function compiled a second time: to stand beside its segment, or by the header of data left at its place.
    std::vector<std::string> flags_again(std::vector<std::string> flags, const std::string& name) const {
        if (!switches_of) switches_of = of_functions();
        if (const auto it = switches_of->find(name); it != switches_of->end()) flags.insert(flags.end(), it->second.begin(), it->second.end());
        return flags;
    }
    mutable std::optional<functions::ExtraFlags> switches_of;   // (asked for once)
    // What tells the own compiler which functions are the library's setjmp: in the C they have the names of their places. (Its variables a
    // function that calls one has in memory: they hold when it comes back a second time.)
    std::string returning_twice() const {
        std::string out;
        if (!own_front::wanted()) return out;
        for (const auto& [place, name] : at) {
            const auto sg = segs.find(place.seg);
            if (sg == segs.end() || sg->second.is_data()) continue;
            if (decompile::describe::is_setjmp(segment_bytes(sg->second), place.off)) out += std::format("#pragma returns_twice({})\n", name);
        }
        return out;
    }
    ByteView segment_bytes(const formats::ne::Segment& s) const {
        const ByteView file = ne.data();
        const std::size_t from = std::min<std::size_t>(s.file_offset, file.size());
        return file.subspan(from, std::min<std::size_t>(s.length, file.size() - from));
    }
};

// A function with a path that returns without setting AX leaves AX as it came in: the source had a path with no value, and no caller reads one.
// The decompiler writes it `return in_AX;` with `in_AX` declared and never set. When that is all `in_AX` is in the text, the path returns 0 (an
// unspecified result) and the declaration goes -- no register parameter is invented; the gate then says, per function, whether it matters.
std::string unspecified_entry_result(std::string text) {
    const std::string_view name = "in_AX";
    const auto word_at = [&](std::size_t at) {
        const auto is_word = [](char ch) { return ch == '_' || (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'); };
        return (at == 0 || !is_word(text[at - 1])) && (at + name.size() >= text.size() || !is_word(text[at + name.size()]));
    };
    std::vector<std::size_t> uses;
    for (std::size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
        if (word_at(at)) uses.push_back(at);
    }
    if (uses.size() < 2) return text;   // (a declaration and at least one return)
    std::size_t declared = std::string::npos;
    std::vector<std::size_t> returns;
    for (const std::size_t at : uses) {
        const std::size_t line = text.rfind('\n', at);
        const std::string before = text.substr(line == std::string::npos ? 0 : line + 1, at - (line == std::string::npos ? 0 : line + 1));
        const std::string after = text.substr(at + name.size(), text.find('\n', at) == std::string::npos ? std::string::npos : text.find('\n', at) - at - name.size());
        if (after == ";" && declared == std::string::npos && text::trim(before).find(' ') == std::string::npos && !text::trim(before).empty()) {
            declared = line == std::string::npos ? 0 : line;
        } else if (text::trim(before) == "return" && after == ";") {
            returns.push_back(at);
        } else {
            return text;   // (read or set some other way)
        }
    }
    if (declared == std::string::npos || returns.empty() || returns.size() + 1 != uses.size()) return text;
    for (auto it = returns.rbegin(); it != returns.rend(); ++it)
        text.replace(*it, name.size() + 1, "0; /* the original left AX as it came in: no caller reads it */");
    // (the declaration's line: from its newline to the next)
    const std::size_t dl_end = text.find('\n', declared + 1);
    if (dl_end != std::string::npos) text.erase(declared, dl_end - declared);
    return text;
}

// CB_L2CC_MEASURE=1: each function compiled again through L2 (build/l2cc/measure.hpp) beside what the build compiled -- its tree
// against the build's final text, with the build's header and options; the counts in <folder>/l2cc.txt. Nothing the build makes changes.
void measure_through_l2(const Ctx16& c) {
    const translate::native_l2::Library lib = translate::native_l2::Library::builtin();
    std::vector<l2cc::BuiltFunction> functions;
    for (const auto& [name, stem] : c.stems) {
        const std::optional<functions::MadeObject> made = c.builder().made(c.folder / (stem + ".obj"));
        l2cc::BuiltFunction f;
        f.name = name;
        if (const auto it = c.m.description->notes.find(name); it != c.m.description->notes.end()) {
            f.tree = it->second.l2;
            if (const auto& w = it->second.written; w != nullptr && w->tree != nullptr) {   // (the tree as written from, and its marks)
                f.tree = w->tree;
                f.handed = &w->handed;
            }
        }
        if (!made || !made->text.starts_with("#include \"m.h\"\n\n")) continue;   // (not a function's own compile)
        f.text = made->text.substr(std::string_view("#include \"m.h\"\n\n").size());
        f.flags = made->flags;
        f.stand_in = c.b.rejected.contains(name);   // (its text did not compile: the build compiled a stand-in in its place)
        if (const auto w = c.words.find(name); w != c.words.end()) f.words = w->second;
        if (const std::string* t = c.mtexts.find(name)) f.passed_text = decompile::period16::text(*t);
        if (f.tree != nullptr) {
            try {
                f.tree_text = decompile::period16::text(lib.function(translate::l2::to_json(*f.tree)));
            } catch (const std::exception&) {
                f.tree = nullptr;   // (the back end does not write the tree alone)
            }
        }
        functions.push_back(std::move(f));
    }
    const stdfs::path scratch = c.folder / "l2cc";
    const l2cc::Measured m = l2cc::measure(x86cc::Target::i86, c.mheader, functions, scratch, c.cc.env, {.period16 = true});
    const std::string text = l2cc::report(c.b.name, m);
    fs::write_text(c.folder / "l2cc.txt", text);
    std::fputs(text.c_str(), stderr);
    if (m.differing.empty() && !env::flag("CB_L2CC_KEEP")) {
        std::error_code ec;
        stdfs::remove_all(scratch, ec);
    }
}

// Compile each function into the code segment it came from.
void compile_functions(Ctx16& c) {
    Built& b = c.b;
    for (const auto& [place, name] : c.at) {
        c.by_segment[place.seg].push_back(name);
        c.segment_of[name] = place.seg;
    }
    // (Windows 1.x and 2.x: a far function the original does not export -- its entry only a way into a movable segment -- is not exported by ours
    // either: their loader rewrites an exported function's prologue to take DS from AX, as an instance thunk sets it, and the module's own far
    // calls to it come with AX holding anything -- Windows 1.01 CALENDAR's sub_9_0116, called with AX = 10h)
    std::set<Place> exported;
    for (const formats::ne::Entry& e : c.ne.entries())
        if (e.kind != formats::ne::Entry::Kind::Unused && (e.flags & 1)) exported.insert(Place{e.segment, e.offset});
    std::map<std::uint32_t, std::set<std::pair<std::uint16_t, std::uint16_t>>> near_pointers;   // {segment: the near pointers it keeps in the data}
    // A call the decompiler left as an address goes to the function reconstructed at that address -- when it can be reached from this segment.
    for (const auto& [name, seg] : c.segment_of) {
        c.texts[name] = name_addressed_calls(c.mtexts.at(name), [&](std::uint64_t va) -> std::optional<std::string> {
            const std::string* target = c.by_va.find(va);
            if (target == nullptr) return std::nullopt;
            const auto where = c.segment_of.find(*target);
            if (!c.m.near.contains(*target) || (where != c.segment_of.end() && where->second == seg)) {
                c.words[name][std::format("func_0x{:08x}", va)] = *target;
                return *target;
            }
            return std::nullopt;
        });
        // (in protected mode too: a copy in the frame is lost with what is written past a small buffer beside it, where the original pushed the register -- SYSDETMG's
        // 3:75F2, SUWIN's 3:082E)
        if (const auto own = std::find_if(c.at.begin(), c.at.end(), [&](const auto& kv) { return kv.second == name; }); own != c.at.end())
            if (const auto code = c.segs.find(own->first.seg); code != c.segs.end() && !code->second.is_data())
                if (const auto asks = decompile::describe::driver_service(c.segment_bytes(code->second), own->first.off)) c.texts[name] = service_asked(c.texts[name], asks->number);
        c.texts[name] = frame_for_stack_reads(second_halves_reloaded(read_segments_where_used(c.texts[name])));
        // (`mov ax, ds / nop / .. / mov ds, ax` does nothing until Windows rewrites it, which it does for an exported function only. Marked __export, one the
        // original keeps to itself was exported by the linker: DEFRAG's 2:00C4 then had its `mov ax, ds` blanked out, and loaded DS with what AX held)
        if (c.texts[name].find(" __export ") != std::string::npos) {
            const auto own = std::find_if(c.at.begin(), c.at.end(), [&](const auto& kv) { return kv.second == name; });
            if (own != c.at.end() && !exported.contains(own->first)) not_exported(c.texts[name], c.mheader, name);
        }
        // A function's address stored as two plain words (a window class built on the stack) goes to the function where it lands. On by default (proved by
        // the all-15 and install regressions: USER's BEAR306 and sub_25_0429 came right); CB_FN_PTR_STORES=0 turns it off.
        const bool fn_ptr_stores = env::flag("CB_FN_PTR_STORES", true);
        if (fn_ptr_stores) {
            c.texts[name] = name_function_pointer_stores(c.texts[name], [&](std::uint64_t va) -> std::optional<std::string> {
                const std::string* target = c.by_va.find(va);
                if (target == nullptr || c.m.near.contains(*target) || !c.segment_of.contains(*target)) return std::nullopt;
                return *target;
            });
        }
        if (fn_ptr_stores) {   // (and where the selector is already the segment of a function: the offset beside it)
            c.texts[name] = name_function_offsets_beside_selectors(c.texts[name], [&](const std::string& anchor, std::uint64_t offset) -> std::optional<std::string> {
                const auto home = c.segment_of.find(anchor);
                if (home == c.segment_of.end()) return std::nullopt;
                const auto at = c.at.find(Place{static_cast<std::uint32_t>(home->second), static_cast<std::uint32_t>(offset)});
                if (at == c.at.end() || c.m.near.contains(at->second) || !c.segment_of.contains(at->second)) return std::nullopt;
                return at->second;
            });
            // (and a far pointer made of its own segment, or another function's, and the offset where a far function of that segment begins)
            if (const auto home = c.segment_of.find(name); home != c.segment_of.end()) {
                const auto function_at = [&](std::string_view anchor, std::uint64_t offset) -> std::optional<std::string> {
                    const auto seg = anchor.empty() ? c.segment_of.find(name) : c.segment_of.find(std::string(anchor));
                    if (seg == c.segment_of.end()) return std::nullopt;
                    const auto at = c.at.find(Place{static_cast<std::uint32_t>(seg->second), static_cast<std::uint32_t>(offset)});
                    if (at == c.at.end() || c.m.near.contains(at->second) || !c.segment_of.contains(at->second)) return std::nullopt;
                    return at->second;
                };
                c.texts[name] = name_function_numbers(name_segment_function_pointers(c.texts[name], function_at), function_at);
                c.texts[name] = keep_parameter_block(std::move(c.texts[name]));
                // (and a near function's, kept in a word the segment calls through)
                const std::uint32_t own = static_cast<std::uint32_t>(home->second);
                if (!near_pointers.contains(own)) near_pointers[own] = desc::near_pointer_targets(c.segment_bytes(c.segs.at(home->second)));
                if (const auto& kept = near_pointers.at(own); !kept.empty())
                    c.texts[name] = name_near_pointers(c.texts[name], [&](std::uint16_t word, std::uint16_t offset) -> std::optional<std::string> {
                        const auto at = kept.contains({word, offset}) ? c.at.find(Place{own, offset}) : c.at.end();
                        return at == c.at.end() || !c.segment_of.contains(at->second) ? std::nullopt : std::optional<std::string>(at->second);
                    });
            }
        }
        {
            const std::size_t before = c.texts[name].size();
            c.texts[name] = unspecified_entry_result(std::move(c.texts[name]));
            if (c.texts[name].size() != before) c.words[name]["in_AX"] = "0";   // (its returns: the declaration goes with the head's text)
        }
        // (CB_BISECT=<name>:<hex>,<hex>[:<default>]: a window procedure of five words answers only those messages (its fourth word) with its own C; every other
        // goes to `<default>` (sub_1_5D4F, the DefWindowProc-like call of USER's wndprocs) with the same arguments. For finding which message's C breaks a
        // boot: run with a set, and halve it. The function is not run beside the original by the gate (module_build.cpp), whose answer it would differ from.)
        if (const std::optional<std::string> bisect = env_value("CB_BISECT")) {
            const std::vector<std::string_view> parts = text::split(*bisect, ':');
            if (parts.size() >= 2 && parts[0] == name) {
                std::string test;
                for (const std::string_view m : text::split(parts[1], ',')) {
                    if (m.empty()) continue;
                    test += std::string(test.empty() ? "" : " && ") + "a4 != 0x" + std::string(m);
                }
                if (test.empty()) test = "a4 != 0x7FFE";
                const std::string fallback = parts.size() > 2 ? std::string(parts[2]) : "sub_1_5D4F";
                std::string& t = c.texts[name];
                const std::size_t open = t.find('{');
                const std::size_t blank = open == std::string::npos ? std::string::npos : t.find("\n\n", open);   // (the blank line after the declarations)
                if (blank != std::string::npos) t.insert(blank + 2, "  if (" + test + ") return " + fallback + "(a1,a2,a3,a4,a5);\n");
            }
        }
    }
    // (CB_C_FROM=<folder>: a function whose <name>.c is there is compiled from that text, not the decompiler's: a fix tried by hand in one build, or a body
    // known to be wrong handed to the gate to see that it is caught. The text is the function alone, as the build's sNN/fNNNN.c holds it, without its #include)
    if (const std::optional<std::string> from = env_value("CB_C_FROM"))
        for (auto& [name, t] : c.texts)
            if (const stdfs::path given = stdfs::path(*from) / (name + ".c"); stdfs::exists(given)) t = fs::read_text(given);
    std::vector<functions::Group> groups;
    for (const auto& [seg, names] : c.by_segment) groups.push_back({c.flags_for(seg), names, c.folder / std::format("s{:02d}", seg)});
    const std::vector<functions::Compiled> compiled =
        c.builder().compile_groups(c.cc, c.mheader, functions::Texts(c.texts.begin(), c.texts.end()), groups, std::nullopt, c.of_functions());
    std::size_t i = 0;
    for (const auto& [seg, names] : c.by_segment) {
        const functions::Compiled& done = compiled[i++];
        for (const auto& [name, stem] : done.stems) c.stems[name] = std::format("s{:02d}/{}", seg, stem);
        for (const auto& [name, why] : done.dropped) {
            b.rejected.insert_or_assign(name, why);
            if (done.stems.contains(name)) continue;
            // (its own first lines do not compile either: a stand-in with the header's declaration. The original's instructions take the place of
            // a function that has an object, and a call of one that has none cannot be linked)
            const std::optional<std::string> text = stand_in_from_header(c.mheader, "_" + name);
            const std::string file = std::format("f{:04d}", std::ranges::find(names, name) - names.begin());
            if (text && c.builder().compile(c.cc, c.flags_for(seg), c.folder / std::format("s{:02d}", seg), file, *text).empty())
                c.stems[name] = std::format("s{:02d}/{}", seg, file);
        }
    }
    fs::write_text(c.folder / "m.h", c.mheader);   // for what is compiled beside the functions
    if (env::flag("CB_L2CC_MEASURE")) measure_through_l2(c);
}

// The tables of near code pointers in the module's data.
decompile::describe::NearCodeTables near_tables(const Ctx16& c) {
    std::set<core16::SegOff> starts;
    for (const auto& [place, name] : c.at) starts.insert({place.seg, place.off});
    return decompile::describe::near_code_tables(c.ne, starts);
}

// The module's data as C, linked first so that it starts at offset 0 of the automatic data segment.
std::shared_ptr<const decompile::data::Data> make_data(Ctx16& c) {
    // every data segment besides the automatic one is carried, whether or not the C reads it: it is part of the module (and code written as
    // its own instructions refers to it)
    for (const auto& [n, sg] : c.segs) {
        if (!sg.is_data() || n == c.autodata || c.carried.contains(n)) continue;
        Bytes bytes;
        if (sg.file_offset != 0) {
            const ByteView s = c.segment_bytes(sg);
            bytes.assign(s.begin(), s.end());
        } else {
            bytes.assign(std::min<std::size_t>(sg.min_alloc != 0 ? sg.min_alloc : 0x10000, 0x10000), 0);
        }
        c.b.carried_segments[n] = bytes;
        c.carried[n] = std::move(bytes);
    }
    std::map<std::uint32_t, std::string> in_segment;   // a code segment -> a function in it (its selector)
    for (const auto& [place, name] : c.at) in_segment.emplace(place.seg, name);
    decompile::data::Names16 names;
    names.function_at = [&](decompile::data::Address16 a) -> std::optional<std::string> {
        const auto it = c.at.find(Place{a.segment, a.offset});
        return it == c.at.end() ? std::nullopt : std::optional<std::string>(it->second);
    };
    names.segment_symbol = [&](std::uint16_t s) -> std::optional<std::string> {
        const auto it = in_segment.find(s);
        return it == in_segment.end() ? std::nullopt : std::optional<std::string>(it->second);
    };
    names.declared = c.m.pascal_imports;   // (m.h declares them with their prototype)
    names.values = c.m.value_imports;
    for (const auto& [site, place] : near_tables(c).sites)
        names.near_functions[site] = {static_cast<std::uint16_t>(place.seg), static_cast<std::uint16_t>(place.off)};
    std::set<std::uint16_t> carried_keys;
    std::map<std::uint16_t, Bytes> carried_bytes;
    for (const auto& [n, bytes] : c.carried) {
        carried_keys.insert(static_cast<std::uint16_t>(n));
        carried_bytes[static_cast<std::uint16_t>(n)] = bytes;
    }
    auto d = std::make_shared<decompile::data::Data>(decompile::data::data16(c.ne, names, carried_keys));
    const std::string far = decompile::data::far_segments(carried_bytes, &c.ne, names);
    c.b.data_error.clear();
    c.b.is_data_misplaced = false;
    if (const std::string why = c.extra("data", d->source + far); !why.empty()) {   // the code still needs a data segment to exist
        c.b.data_error = "the data does not compile: " + why;
        if (c.b.error.empty()) c.b.error = c.b.data_error;   // (a program without its data starts, and fails wherever it reads it)
        c.extra("data", "char codebreaker_data = 1;\n" + far);
    }
    return d;
}

// Which functions cannot be C: the origin says assembly, the original does something C cannot say, the C was run and differed ...
void decide_forced(Ctx16& c) {
    Built& b = c.b;
    const ct::Module16& m = c.m;
    // A function written in assembly is rebuilt as assembly (decompile/origin says which, from what its code does), not as a C translation of
    // it -- where its instructions can be written so that they assemble back to the original's bytes; the C stays only where that cannot be done.
    std::map<std::int64_t, std::string> by_va;
    for (const auto& [va, name] : c.by_va) by_va[static_cast<std::int64_t>(va)] = name;
    b.origins.clear();
    if (c.services.origins16) {
        for (const auto& [va, origin] : c.services.origins16(c.path, by_va)) b.origins[origin.name] = origin;
    }
    for (const std::string& n : c.order) {
        const auto o = b.origins.find(n);
        if (c.stems.contains(n) && o != b.origins.end() && o->second.language == decompile::origin::Language::Assembly) c.forced.insert(n);
    }
    // A function of a 32-bit code segment (NE flag 2000h: GDI's 36 and 38, its flat thunks, which the thunk compiler wrote as use32 assembly)
    // is its instructions: the C compiler here makes 16-bit code, which would run as 32-bit code in that segment
    for (const std::string& n : c.order) {
        const auto sg = c.segment_of.find(n);
        if (!c.stems.contains(n) || c.forced.contains(n) || sg == c.segment_of.end()) continue;
        const auto info = c.segs.find(sg->second);
        if (info != c.segs.end() && formats::ne::is_32bit_code(c.ne.header(), info->second)) {
            c.forced.insert(n);
            c.evidence(n, std::format("in a 32-bit code segment ({}): not 16-bit C", sg->second));
        }
    }
    // One the decompiler made nothing of is its own bytes, not the empty C written so that the rest compiles: SYSTHUNK's segments 1 and 3 are a few words of
    // data its entries point at, and shipped as functions that return 0
    for (const auto& [n, why] : m.failed) {
        if (!c.stems.contains(n) || c.forced.contains(n)) continue;
        c.evidence(n, why + " (not trusted as C)");
        c.forced.insert(n);
    }
    // C with no result for a function whose instructions leave one in AX: the decompiler saw nothing in the module read it (an export: Windows
    // reads it -- KEYBOARD's Inquire returns the size it copied), and compiled C leaves its own AX, not the original's
    std::map<std::uint32_t, std::vector<std::uint32_t>> starts;
    for (const auto& [place, name] : c.at) starts[place.seg].push_back(place.off);
    for (const std::string& n : m.novalue) {
        if (!c.stems.contains(n) || c.forced.contains(n)) continue;
        const auto where = c.segment_of.find(n);
        if (where == c.segment_of.end()) continue;
        const auto place = std::find_if(c.at.begin(), c.at.end(), [&](const auto& e) { return e.second == n; });
        const auto info = c.segs.find(where->second);
        if (place == c.at.end() || info == c.segs.end() || info->second.file_offset == 0) continue;
        const ByteView code = c.segment_bytes(info->second);
        std::uint32_t end = static_cast<std::uint32_t>(code.size());
        for (std::uint32_t o : starts[where->second]) {
            if (o > place->first.off) end = std::min(end, o);
        }
        if (const auto ax = result_in_ax(code, place->first.off, end)) {
            c.evidence(n, std::format("leaves a result in AX ({:04x}) its C does not return (not trusted as C)", *ax));
            c.forced.insert(n);
        }
    }
    // C that leaves out what the function does to the machine: SYSDETMG's GetKbdType reads the keyboard's own bytes between CLI and STI, and without them
    // the keyboard's interrupt took them first; its sub_2_DD8E asks DOS for its descriptor table by AX and learns by the carry whether it was given
    for (const std::string& n : c.order) {
        if (!c.stems.contains(n) || c.forced.contains(n)) continue;
        const auto where = c.segment_of.find(n);
        const auto place = std::find_if(c.at.begin(), c.at.end(), [&](const auto& e) { return e.second == n; });
        const auto info = where == c.segment_of.end() ? c.segs.end() : c.segs.find(where->second);
        if (place == c.at.end() || info == c.segs.end() || info->second.file_offset == 0) continue;
        const ByteView code = c.segment_bytes(info->second);
        std::vector<std::uint32_t>& all = starts[where->second];
        std::uint32_t end = static_cast<std::uint32_t>(code.size());
        for (const std::uint32_t o : all) {
            if (o > place->first.off) end = std::min(end, o);
        }
        if (const std::string why = beyond_c(code, place->first.off, end); !why.empty()) {
            c.evidence(n, why + " (not trusted as C)");
            c.forced.insert(n);
        }
    }
    // C that loses the segment of a far pointer: the check beside the original can miss it (MNMFT_'s 5:052E was taken with it)
    for (const std::string& n : c.order) {
        const auto text = c.texts.find(n);
        if (!c.stems.contains(n) || c.forced.contains(n) || text == c.texts.end()) continue;
        if (const auto place = lost_segment::find(text->second)) {
            c.evidence(n, std::format("its C loses a far pointer's segment: {} (not trusted as C)", trimmed_tail(*place, 200)));
            c.forced.insert(n);
        }
    }
    // C one of whose decompiled calls gives the caller's CS as an argument (a far call whose arguments it read a word off): until that is put
    // right, such a function is rebuilt from its own instructions rather than from C that would pass the wrong arguments. CS after a place in the
    // segment's own data (codebreaker_code_<n>, itself or in a variable set to one) is a far pointer to it -- the messages SYSDETMG keeps beside its
    // code -- and is right.
    // (looked for from each unaff_CS out to the ends of its statement: a pattern that starts at every call before it took WINOA386's longest too many steps)
    const auto call_given_cs = [](const std::string& text) -> std::string {   // (that call and what follows it in its statement; "" for none)
        static const std::string kName = "unaff_CS";
        const auto word = [&](std::size_t i) { return i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) != 0 || text[i] == '_'); };
        for (std::size_t at = text.find(kName); at != std::string::npos; at = text.find(kName, at + 1)) {
            if ((at > 0 && word(at - 1)) || word(at + kName.size())) continue;
            const std::size_t end = text.find_first_of(";{})", at);
            if (end == std::string::npos || text[end] != ')') continue;
            const std::size_t before = text.find_last_of(";{}", at);
            for (std::size_t i = before == std::string::npos ? 1 : before + 2; i < at; ++i) {
                if (text[i] != '(' || !word(i - 1)) continue;
                std::size_t from = i - 1;
                while (from > 0 && word(from - 1)) --from;
                const std::size_t close = text.find_last_of(')', std::min(text.find_first_of(";{}", at), text.size() - 1));
                return text.substr(from, close + 1 - from);
            }
        }
        return "";
    };
    static const Regex own_data(R"(((?:\(\w+\)\s*)?&?codebreaker_code_\d+\.at_[0-9a-f]{4}(?:\[\d+\])?|\b(\w+))\s*,\s*unaff_CS\b)");
    // (... and read through CS where it stands: `MK_FP(unaff_CS,pcVar8)`, 2:A0C6's strings beside its code)
    static const Regex own_read(R"(\b(?:MK_FP|CONCAT22)\(\s*unaff_CS\s*,\s*(?:\([\w *]+\)\s*)?(&?codebreaker_code_\d+\.at_[0-9a-f]{4}(?:\[\d+\])?|\(*(\w+)))");
    // (... and at a place worked out from one: `iVar1 = codebreaker_code_5.at_b32f; piVar2 = (LONG *)(iVar1 + 4); MK_FP(unaff_CS, piVar2)`, SYSDETMG's
    // sub_5_C3F2, whose table is read by number in its assembly)
    static const Regex takes_place(R"(\b(\w+) = ((?:\([\w ]+\**\)\s*|[\w.&+*\[\]() -])+);)");
    static const Regex not_a_place(R"(\bMK_FP\b|\b(?!codebreaker)\w+\((?!\w* ?\*?\))|(?:^|[(=+])\s*\*|(?<!at_[0-9a-f]{4})\[)");
    static const Regex word_of(R"(\b[A-Za-z_]\w*\b)");
    static const std::string kOwnRead = "MK_FP(unaff_CS,";
    const auto without_own_reads = [&](const std::string& whole) {
        std::set<std::string> own;
        const auto of_own = [&](const std::string& e) {
            bool yes = e.find("codebreaker_code_") != std::string::npos;
            word_of.for_each_match(e, [&](const RegexMatch& m) {
                yes = yes || own.contains(std::string(m.group(0)));
                return !yes;
            });
            return yes;
        };
        for (bool more = whole.find(kOwnRead) != std::string::npos && whole.find("codebreaker_code_") != std::string::npos; more;) {
            more = false;
            takes_place.for_each_match(whole, [&](const RegexMatch& m) {
                const std::string value(m.group(2));
                if (!not_a_place.test(value) && of_own(value)) more = own.insert(std::string(m.group(1))).second || more;
                return true;
            });
        }
        std::string out = whole;
        for (std::size_t at = out.find(kOwnRead); at != std::string::npos; at = out.find(kOwnRead, at)) {
            std::size_t end = at + kOwnRead.size();
            for (int depth = 1; end < out.size() && depth > 0; ++end) depth += out[end] == '(' ? 1 : out[end] == ')' ? -1 : 0;
            if (of_own(out.substr(at + kOwnRead.size(), end - at - kOwnRead.size()))) out.erase(at, end - at);
            else at = end;
        }
        return out;
    };
    const auto without_own_data = [&](const std::string& whole) {
        std::string text = without_own_reads(whole);
        for (const Regex* r : {&own_data, &own_read}) {
            std::string out;
            std::size_t from = 0;
            r->for_each_match(text, [&](const RegexMatch& m) {
                const std::string name(m.group(2));
                if (!name.empty() && !Regex("\\b" + name + "\\s*=\\s*(?:\\([\\w *]+\\)\\s*)*&?codebreaker_code_").test(whole)) return true;
                out += text.substr(from, m.start() - from);
                from = m.end();
                return true;
            });
            text = out + text.substr(from);
        }
        return text;
    };
    std::vector<std::string> untrusted;
    for (const std::string& n : c.order) {
        const std::string* text = c.mtexts.find(n);
        if (!c.stems.contains(n) || text == nullptr || call_given_cs(*text).empty()) continue;
        const std::string rest = without_own_data(*text);
        const std::string call = call_given_cs(rest);
        if (call.empty()) continue;
        untrusted.push_back(n);
        std::string shown;   // (the call, on one line)
        for (const char ch : call)
            if (ch != '\n' && (ch != ' ' || (!shown.empty() && shown.back() != ' '))) shown += ch;
        if (!c.forced.contains(n)) c.evidence(n, "its decompiled calls pass the caller's CS (not trusted as C): " + shown.substr(0, 160));
    }
    c.forced.insert(untrusted.begin(), untrusted.end());
    // ... and C that reads ES as the function was entered: no compiled C takes ES in. The original read ES as a callee left it -- USER's
    // sub_1_7CD4 returns `mov ax, es` after KERNEL's GetCodeInfo (its unwritten second result, the module); the C returned the ES it came in
    // with, SetWindowsHook stored that as the hook's module, and calling the hook faulted (1:8093, selector D400) on Setup's License page.
    static const Regex unaff_es(R"((?<![\w.])unaff_ES\b(?!\s*=[^=]))");
    for (const std::string& n : c.order) {
        const std::string* text = c.mtexts.find(n);
        if (c.forced.contains(n) || !c.stems.contains(n) || text == nullptr) continue;
        if (unaff_es.test(after_brace(*text))) {
            c.forced.insert(n);
            c.evidence(n, "its C reads ES as the function was entered (not trusted as C)");
        } else if (const std::string past = past_its_array(*text); !past.empty()) {
            c.forced.insert(n);
            c.evidence(n, "its C names a place past the end of its own array (" + past + ", not trusted as C)");
        }
    }
    // ... and C of a function Windows gives its own data segment on the way in (an exported one, whose first three bytes the loader makes `mov ax, DGROUP`)
    // that neither has that start nor loads DS itself: it would run on its caller's. GDI's GetDCState, called by USER, gave out a drawing context of no use.
    for (const formats::ne::Entry& e : c.ne.entries()) {
        if (e.kind == formats::ne::Entry::Kind::Unused || (e.flags & 1) == 0) continue;
        const auto own = c.at.find(Place{e.segment, e.offset});
        const auto info = c.segs.find(e.segment);
        if (own == c.at.end() || info == c.segs.end() || info->second.is_data() || c.forced.contains(own->second) || !c.stems.contains(own->second)) continue;
        const ByteView bytes = c.segment_bytes(info->second);
        if (!decompile::describe::loader_gives_data(bytes, e.offset)) continue;
        const std::string& text = c.texts.at(own->second);
        const std::string_view heading = std::string_view(text).substr(0, text.find('{'));
        if (heading.find("__export") != std::string_view::npos || heading.find("__loadds") != std::string_view::npos) continue;
        c.forced.insert(own->second);
        c.evidence(own->second, "Windows gives it the module's data segment as it is entered, and its C runs on its caller's (not trusted as C)");
    }
    const std::map<std::string, std::string> mtexts_by_name(c.mtexts.begin(), c.mtexts.end());
    std::set<std::string> unread_dx;
    if (m.description)
        for (const std::string& line : m.description->lines)
            if (const std::vector<std::string_view> p = text::split(line, '\t'); p.size() > 2 && p[0] == "U") unread_dx.emplace(p[2]);
    for (const auto& [name, why] : registers_c_cannot_carry(c.ne, c.segs, c.at, unread_dx, mtexts_by_name)) {
        if (!c.forced.contains(name) && c.stems.contains(name)) {
            c.forced.insert(name);
            c.evidence(name, why + " (not trusted as C)");
        }
    }
    // ... and C one of whose calls passes clearly fewer (or more) words than the callee takes off (its `ret N`): the decompiler kept to the
    // pushes it could see, and the stack would come back wrong
    std::map<std::string, std::size_t> arity;   // {function: words its callers push}
    if (m.description) {
        for (const std::string& line : m.description->lines) {
            const std::vector<std::string_view> parts = text::split(line, '\t');
            if (parts.size() > 4 && parts[0] == "F" && parts[4].starts_with("__stdcall16")) {
                const auto bytes = text::parse_int<std::int64_t>(parts[3]);
                if (bytes && *bytes > 0) arity[std::string(parts[2])] = static_cast<std::size_t>(*bytes) / 2;
            }
        }
    }
    // ... and C one of whose calls passes fewer arguments than a callee that takes some in registers has (Microsoft's _fastcall): SUWIN's 7:0056
    // `mov ax, es:[si]` / `call 0`, its C `sub_7_0000()` -- no character passed, no dot found, and Setup set MSDOS.SYS aside as WINBOOT.---
    std::map<std::string, std::size_t> in_registers;   // {function: its parameters}
    for (const auto& [name, text] : c.mtexts) {
        const std::size_t brace = text.find('{');
        const std::string_view head = std::string_view(text).substr(0, brace == std::string::npos ? 0 : brace);
        const std::size_t convention = head.find("__fastcall16");
        const std::size_t open = convention == std::string_view::npos ? convention : head.find('(', convention);
        if (open != std::string_view::npos) in_registers[name] = count_call_arguments(head, open);
    }
    if (!in_registers.empty()) {
        std::vector<std::string> escaped;
        for (const auto& [name, parameters] : in_registers) escaped.push_back(escape_regex(name));
        const Regex register_call("\\b(" + text::join(escaped, "|") + ")\\s*\\(");
        for (const std::string& n : c.order) {
            const std::string* text = c.mtexts.find(n);
            if (c.forced.contains(n) || !c.stems.contains(n) || text == nullptr) continue;
            const std::string_view body = after_brace(*text);
            register_call.for_each_match(body, [&](const RegexMatch& call) {
                const std::size_t passed = count_call_arguments(body, call.end() - 1);
                const std::size_t parameters = in_registers.at(std::string(call.group(1)));
                if (passed >= parameters) return true;
                c.evidence(n, std::format("its call of {} passes {} of its {} arguments, some in registers (not trusted as C)", call.group(1), passed, parameters));
                c.forced.insert(n);
                return false;
            });
        }
    }
    if (!arity.empty()) {
        std::vector<std::string> escaped;
        for (const auto& [name, words] : arity) escaped.push_back(escape_regex(name));
        const Regex arity_call("\\b(" + text::join(escaped, "|") + ")\\s*\\(");   // (once for the module)
        for (const std::string& n : c.order) {
            const std::string* text = c.mtexts.find(n);
            if (c.forced.contains(n) || !c.stems.contains(n) || text == nullptr) continue;
            const std::string_view body = after_brace(*text);
            arity_call.for_each_match(body, [&](const RegexMatch& call) {
                const std::size_t passed = count_call_arguments(body, call.end() - 1);
                const std::size_t words = arity.at(std::string(call.group(1)));
                if (passed * 2 < words || passed > words) {
                    c.evidence(n, std::format("its call of {} passes {} arguments for {} words (not trusted as C)", call.group(1), passed, words));
                    c.forced.insert(n);
                    return false;
                }
                return true;
            });
        }
    }
    // ... and C that reads a variable nothing in it sets (the compiler's flow check): a value the original took from a register on entry or from
    // a buffer it had filled through a pointer, which the C reads as whatever happens to be there -- right or wrong by where the build happens
    // to put things
    {
        std::vector<std::string> left;
        for (const std::string& n : c.order) {
            if (!c.forced.contains(n) && c.stems.contains(n) && c.texts.contains(n)) left.push_back(n);
        }
        parallel::ThreadPool pool(std::max<std::size_t>(1, std::min<std::size_t>(left.size(), static_cast<std::size_t>(parallel::workers()))));
        const std::vector<std::vector<std::string>> unset = parallel::parallel_map(pool, left, [&](const std::string& n) {
            std::vector<std::string> names = c.builder().never_set(c.cc, c.cflags, c.folder / std::format("s{:02d}", c.segment_of.at(n)), n, c.texts.at(n));
            // (not one whose upper half is set first -- `xStack_6 = (char __far *)CONCAT22(iVar2,(char *)xStack_6)`, NETDI's 50:0BA4: the lower goes back
            // as it was, and the whole is set later. The compiler warns of a variable read above where it is first set.)
            std::erase_if(names, [&](const std::string& v) {
                const std::string_view body = after_brace(c.texts.at(n));
                const std::string e = escape_regex(v);
                const auto first = Regex("(?m)^\\s*" + e + " = (?:\\([\\w *]+\\))?CONCAT22\\((\\w+),\\s*(?:\\([\\w *]+\\))?" + e + "\\);").search(body);
                if (!first || first->group(1) == v) return false;
                const std::string before(body.substr(0, first->start()));
                const Regex named("\\b" + e + "\\b(?!;)");   // (but where it is declared)
                return !named.search(before) && Regex("(?m)^\\s*" + e + " = (?!.*\\b" + e + "\\b)").search(body);
            });
            return names;
        });
        for (std::size_t i = 0; i < left.size(); ++i) {
            if (unset[i].empty()) continue;
            c.evidence(left[i], std::format("its C reads {}, which it never sets (not trusted as C)", text::join(unset[i], ", ")));
            c.forced.insert(left[i]);
        }
    }
    // (for finding which rebuilt functions make a module misbehave: CB_ASM_ONLY=all rebuilds every function from its own instructions; a comma
    // list, those named; CB_ASM_SEGMENTS=1,3 those in the segments named)
    {
        const std::string only = env_text("CB_ASM_ONLY");
        std::set<std::uint32_t> segs_only;
        const std::string asm_segments = env_text("CB_ASM_SEGMENTS");
        for (std::string_view x : text::split(asm_segments, ',')) {
            if (const auto n = text::parse_int<std::uint32_t>(text::trim(x))) segs_only.insert(*n);
        }
        if (!only.empty() || !segs_only.empty()) {
            std::set<std::string> named;
            if (only != "all") {
                for (std::string_view x : text::split(only, ',')) named.emplace(x);
            }
            for (const std::string& n : c.order) {
                const auto sg = c.segment_of.find(n);
                if (c.stems.contains(n) && (only == "all" || named.contains(n) || (sg != c.segment_of.end() && segs_only.contains(sg->second)))) c.forced.insert(n);
            }
        }
    }
    for (const std::string& n : c.order) {
        // (where the decompiler met bytes that are no instructions -- the entry is data in a code segment: Windows 1.01 SYSTEM's 14th, its
        // table of timers -- C would put a stub in place of the bytes)
        const auto t = c.texts.find(n);
        if (c.stems.contains(n) && !c.forced.contains(n) && t != c.texts.end() && t->second.find("halt_baddata()") != std::string::npos) {
            c.forced.insert(n);
            c.evidence(n, "its bytes are no instructions the decompiler could follow (data where code was expected) -- kept as its bytes, at its place");
        }
        // (numbers the compiler keeps in the data segment, 64-bit and floating ones: they would go before the original's data and move all of it. SYSDETMG's
        // 4:7FE6 divides by a 64-bit 10, and every address of the module's data was 16 bytes off)
        if (c.stems.contains(n) && !c.forced.contains(n)) {
            std::error_code ec;
            const stdfs::path object = c.folder / (c.stems.at(n) + ".obj");
            if (stdfs::is_regular_file(object, ec)) {
                const formats::omf::Object o = formats::omf::read(fs::read_file(object));
                for (const char* segment : {"CONST", "CONST2"}) {
                    const Bytes* bytes = o.segments.find(segment);
                    if (bytes == nullptr || bytes->empty()) continue;
                    c.forced.insert(n);
                    c.evidence(n, "its C needs constants of its own in the data segment, which would move the original's data (not trusted as C)");
                    break;
                }
            }
        }
        // (a place below its return address named by the original's frame -- codebreaker_entry_sp() less a number -- is a local of the original's layout:
        // the C keeps its locals where its own compiler puts them, so it reads or writes something else there. SUWIN's sub_2_819E calls GetProcAddress's
        // pointer, kept at [bp-4] and [bp-2], through the selector at entry_sp - 6 + 2: nothing of the C is there, and Setup's detection died in a General
        // Protection Fault. Its arguments, above the return address, are where they were)
        if (c.stems.contains(n) && !c.forced.contains(n) && t != c.texts.end() && reads_original_frame(t->second)) {
            c.forced.insert(n);
            c.evidence(n, "it reads a local by the original's frame (codebreaker_entry_sp() less a number): its C keeps its locals elsewhere (not trusted as C)");
        }
    }
    // (a function named by a table of near code pointers in the data can be C: data.c names it there. Not where the words are as well another segment's)
    for (const core16::SegOff& place : near_tables(c).unsure) {
        const auto at = c.at.find(Place{static_cast<std::uint32_t>(place.seg), static_cast<std::uint32_t>(place.off)});
        if (at != c.at.end() && c.stems.contains(at->second) && !c.forced.contains(at->second)) {
            c.forced.insert(at->second);
            c.evidence(at->second, "its address may be in a table of near code pointers in the data segment, whose words are another segment's functions too -- kept as its instructions, at its place");
        }
    }
    // (one given by its offset as a number, in instructions kept or in C: placed elsewhere, the number is the filler where it was. GDI's 1:9710 gives
    // 1:605C the routine at 973A for each object, and it ran the filler into 1:9788: Explorer died in a General Protection Fault)
    std::set<core16::SegOff> places;
    for (const auto& [place, name] : c.at) places.insert({place.seg, place.off});
    for (const core16::SegOff& place : decompile::describe::named_by_number(c.ne, places)) {
        const std::string& n = c.at.at(Place{static_cast<std::uint32_t>(place.seg), static_cast<std::uint32_t>(place.off)});
        if (c.stems.contains(n) && !c.forced.contains(n)) {
            c.forced.insert(n);
            c.evidence(n, "its offset is given as a number, and nothing else reaches it -- kept as its instructions, at its place");
        }
    }
    // (... and one of another segment, by an offset beside that segment's selector, where the C that names it still has the number)
    for (const auto& [user, named] : decompile::describe::named_by_halves(c.ne, places)) {
        const std::string& by = c.at.at(Place{static_cast<std::uint32_t>(user.seg), static_cast<std::uint32_t>(user.off)});
        const auto t = c.texts.find(by);
        if (!c.stems.contains(by) || c.forced.contains(by) || t == c.texts.end()) continue;
        for (const core16::SegOff& place : named) {
            const std::string& n = c.at.at(Place{static_cast<std::uint32_t>(place.seg), static_cast<std::uint32_t>(place.off)});
            const std::string digits = std::format("0x{:x}", place.off);
            bool still = false;
            for (std::size_t at = t->second.find(digits); at != std::string::npos && !still; at = t->second.find(digits, at + 1))
                still = at + digits.size() == t->second.size() || !text::is_word(t->second[at + digits.size()]);
            if (!still) continue;
            if (c.stems.contains(n) && !c.forced.contains(n)) {
                c.forced.insert(n);
                c.evidence(n, std::format("{} gives its offset as a number beside its segment -- kept as its instructions, at its place", by));
            }
        }
    }
    // (one that takes its own faults: USER's 4:4EA6 looks at es:[56h] of what may be no selector, and where that faults KERNEL goes on at 4EBF, which gives 0
    // back. Its C, at a place no row of the table names, was the end of the program: Windows died with a blue screen as it started)
    for (const decompile::describe::FaultRange& r : decompile::describe::fault_ranges(c.ne)) {
        auto in = c.at.upper_bound(Place{r.segment, r.start});
        if (in == c.at.begin() || (--in)->first.seg != r.segment) continue;
        const std::string& n = in->second;
        if (c.stems.contains(n) && !c.forced.contains(n)) {
            c.forced.insert(n);
            c.evidence(n, std::format("a fault from {:04X} to {:04X} in it goes on at {:04X} (the module's __GP table) -- kept as its instructions, at its place", r.start, r.end, r.resume));
        }
    }
    // (one that calls with DS the stack's segment, or another it loaded: USER's 8:2E2E gives a window procedure DS = ES = SS, and its C the module's own: Windows
    // stopped as the Start menu's Run opened)
    for (const auto& [n, call] : other_ds_calls(c.ne, c.at)) {
        if (!c.stems.contains(n) || c.forced.contains(n)) continue;
        c.forced.insert(n);
        c.evidence(n, std::format("it calls with a segment of its own choice in DS ({:04X}) -- kept as its instructions", call));
    }
    for (const std::string& n : register_argument_calls(c.ne, c.at)) {
        // (a call through a pointer that takes an argument in a register: C cannot say it)
        const auto t = c.texts.find(n);
        if (c.stems.contains(n) && !c.forced.contains(n) && (t == c.texts.end() || t->second.find("(codebreaker_service __far *)") == std::string::npos)) {
            c.forced.insert(n);
            c.evidence(n, "it loads registers for a call through a pointer (a VxD's API entry: the service in AX, the arguments in others or read from its frame) -- kept as its instructions");
        }
    }
    {
        std::string kept_text;
        if (!c.services.kept_as_asm_file.empty() && fs::is_file(c.services.kept_as_asm_file)) kept_text = read_text_lossy(c.services.kept_as_asm_file);
        for (const auto& [name, why] : kept_as_asm(kept_text, b.name)) {   // (C a whole run of the module showed wrong)
            // (CB_FORCE_C names are C whatever this file says: an experiment's way to try a kept function without editing the file)
            const std::string force_c_text = env_text("CB_FORCE_C");
            const std::vector<std::string_view> force_c = text::split(force_c_text, ',');
            if (c.stems.contains(name) && std::find(force_c.begin(), force_c.end(), std::string_view(name)) == force_c.end()) {
                c.forced.insert(name);
                c.evidence(name, "kept as its instructions (build/kept_as_asm.txt): " + why);
            }
        }
    }
    for (const auto& [name, why] : b.gated) {   // (C that, run, did not do what the original does)
        if (c.stems.contains(name)) {
            c.forced.insert(name);
            c.evidence(name, "its C, run beside the original, differs (not trusted as C): " + why.substr(0, 160));
        }
    }
    const std::string force_c = env_text("CB_FORCE_C");
    for (std::string_view x : text::split(force_c, ',')) c.forced.erase(std::string(x));   // (and these as C whatever origin says)
    if (const std::optional<std::string> keep_c = env_value("CB_ASM_KEEP_C")) {   // (and the other way: C for these alone)
        std::set<std::string> kept;
        for (std::string_view x : text::split(*keep_c, ',')) kept.emplace(x);
        for (const std::string& n : c.order) {
            if (c.stems.contains(n) && !kept.contains(n)) c.forced.insert(n);
        }
    }
    // Code or data after a function's end that no name is known for (Origin::rest) stays in the frame of its segment, and only a segment with a function
    // in assembly has one: where all are C, the first with such a rest is kept as its instructions.
    std::map<std::uint32_t, std::string> first_rest;
    std::set<std::uint32_t> framed;
    for (const std::string& n : c.order) {
        const auto sg = c.segment_of.find(n);
        if (sg == c.segment_of.end() || !c.stems.contains(n)) continue;
        if (c.forced.contains(n)) framed.insert(sg->second);
        else if (const auto o = b.origins.find(n); o != b.origins.end() && o->second.rest != 0) first_rest.emplace(sg->second, n);
    }
    for (const auto& [seg, n] : first_rest) {
        if (framed.contains(seg)) continue;
        c.forced.insert(n);
        c.evidence(n, "what follows its end is no function known, and its segment has no assembly to keep it in -- kept as its instructions");
    }
}

// Where a self-loading module cuts its segments after start-up, and which functions find no room below it.
bool loads_itself(ByteView head) {
    if (head.size() < 6) return false;
    const std::int64_t pages = static_cast<std::int64_t>(head[4]) | static_cast<std::int64_t>(head[5]) << 8;
    // (signed: a file shorter than 511 bytes is a stub alone)
    return pages * 512 >= static_cast<std::int64_t>(head.size()) - 511;
}

// Compile the function again without the Windows prologue when the original's has none, and keep that object if it is smaller. True: it is.
bool refit_without_prologue(Ctx16& c, std::int64_t seg, std::uint32_t at, const std::string& name, OrderedMap<std::string, std::uint32_t>& size) {
    const std::uint32_t sg = static_cast<std::uint32_t>(seg);
    if (functions::with_wincompiler() || decompile::describe::windows_far_prologue(c.segment_bytes(c.segs.at(sg)), at)) return false;
    const std::string& stem = c.stems.at(name);
    const std::size_t slash = stem.find('/');
    if (slash == std::string::npos) return false;
    const stdfs::path dir = c.folder / stem.substr(0, slash);
    const std::string leaf = stem.substr(slash + 1);
    const auto code_size = [&]() -> std::optional<std::uint32_t> {
        try {
            return static_cast<std::uint32_t>(toolchain::msc6::object_code(fs::read_file(c.folder / (stem + ".obj"))).code.size());
        } catch (const IoError&) {
            return std::nullopt;
        }
    };
    std::vector<std::string> flags = c.flags_for(sg);
    flags.push_back("-zW");
    const std::optional<std::uint32_t> was = code_size();
    if (!c.builder().compile(c.cc, flags, dir, leaf, c.texts.at(name)).empty()) {
        c.builder().compile(c.cc, c.flags_for(sg), dir, leaf, c.texts.at(name));   // (the object as it was)
        return false;
    }
    const std::optional<std::uint32_t> now = code_size();
    if (!now || (was && *now >= *was)) {
        c.builder().compile(c.cc, c.flags_for(sg), dir, leaf, c.texts.at(name));
        return false;
    }
    size.insert_or_assign(name, *now);
    return true;
}

void decide_resident(Ctx16& c, bool self_loading) {
    Built& b = c.b;
    b.resident_limit.clear();
    if (self_loading) {
        // A module that loads itself keeps only part of a segment after start-up: KERNEL cuts its segment 1 to A940h (GlobalReAlloc of CS at
        // 1:B567), the init code past it thrown away. A function from below that point that finds no room below it would go after the frame,
        // past the end -- KRNL386's C fault decoder (1:A296) at 1:C602 faulted on every fault it was to decode ("Invalid DPMI return from
        // 0367:C608"). The packing the frame will do is done here first, and only such a one stays as its instructions; one from past the
        // point (init code) may go after the frame.
        for (const auto& [n, s] : c.segs) {
            if (s.is_data()) continue;
            const auto limit = resident_limit_of(c.segment_bytes(s));
            if (limit && *limit != 0 && *limit < s.length) b.resident_limit[n] = *limit;
        }
        // (the data such a segment's C reads through CS is linked after its frame: past the cut, thrown away with the init code -- a function that
        // reads it stays as its instructions, which read the original's bytes where they are)
        for (const std::string& n : c.order) {
            const auto sg = c.segment_of.find(n);
            if (sg != c.segment_of.end() && b.resident_limit.contains(sg->second) && c.stems.contains(n) && !c.forced.contains(n) &&
                reads_code_data(c.texts.at(n), sg->second)) {
                c.forced.insert(n);
                c.evidence(n, std::format("it reads data beside its code through CS, in a segment cut after start-up ({:04x})", b.resident_limit.at(sg->second)));
            }
        }
        // (nor is a segment added: its start-up sets up the original's and no more. KRNL386's functions that divide a long called OpenWatcom's __U4D in a fifth
        // segment, and Windows ended there)
        static const Regex helper(R"(^__(?:[IU][48][A-Z]\w*|F[DS][A-Z]\w*|CHP|STK\w*|P[A-Z]{2,3}|SCMP)$)");
        for (const std::string& n : c.order) {
            const auto stem = c.stems.find(n);
            if (stem == c.stems.end() || stem->second.starts_with("asm/") || c.forced.contains(n)) continue;
            try {
                for (const std::string& sym : formats::omf::externs(fs::read_file(c.folder / (stem->second + ".obj")))) {
                    if (!helper.test(sym)) continue;
                    c.forced.insert(n);
                    c.evidence(n, std::format("it calls the compiler's {}, in a segment the module's own start-up does not load", sym));
                    break;
                }
            } catch (const IoError&) {
                // (no object for it: it is not built from C)
            }
        }
    }
    for (const auto& [n, s] : c.segs) {
        // A FIXED code segment is no bigger than the original's: Windows puts a fixed segment as low in memory as it can -- below 1 MB, where every
        // task's PSP and task database must go too. USER's segment 1 grown from BA2Eh to C6DEh with the functions rebuilt from C that found no room
        // in their places and went after the frame, Setup could no longer start the program after its Welcome page: "There is not enough memory to
        // run Setup". (At C63Ch it still could; C778h -- the same build with sub_1_3514's C made 300 bytes longer, nothing else -- could not.) So a
        // function with no room in the frame stays as its instructions. (CB_FIXED_GROWS=1: let them grow, as before)
        // Not for Windows 1.x and 2.x (LINK 4), which run in real mode: there every segment is below 640 KB, fixed or moveable, and a fixed one
        // grown costs the memory a moveable one grown would -- Windows 1.01 USER's segment 1 grows 88ECh to 8E1Eh with 58 more functions from C.
        const bool real_mode = c.ne.header().linker_version < 5;
        // (nor for a program: its segments are there while it runs, not all along. DEFRAG's four, fixed, kept 281 functions from being C; grown, it
        // defragments a whole disk with every file as it was)
        const bool library = (c.ne.header().flags & 0x8000) != 0;
        if (!s.is_data() && !(s.flags & 0x0010) && !real_mode && library && !env::flag("CB_FIXED_GROWS")) {
            const std::int64_t current = b.resident_limit.contains(n) ? b.resident_limit.at(n) : static_cast<std::int64_t>(s.length);
            b.resident_limit[n] = std::min<std::int64_t>(current, s.length);
        }
    }
    if (b.resident_limit.empty()) return;
    std::map<std::uint32_t, std::vector<std::pair<std::uint32_t, std::string>>> starts_of;
    for (const auto& [place, name] : c.at) starts_of[place.seg].emplace_back(place.off, name);   // (ascending)
    for (const auto& [sg, limit64] : b.resident_limit) {
        const std::uint32_t limit = static_cast<std::uint32_t>(limit64);
        const auto& ord = starts_of[static_cast<std::uint32_t>(sg)];
        OrderedMap<std::string, std::uint32_t> size;
        for (const auto& [off, nm] : ord) {
            if (c.forced.contains(nm) || !c.stems.contains(nm) || c.stems.at(nm).starts_with("asm/")) continue;
            try {
                size.insert_or_assign(nm, static_cast<std::uint32_t>(toolchain::msc6::object_code(fs::read_file(c.folder / (c.stems.at(nm) + ".obj"))).code.size()));
            } catch (const IoError&) {
                // (no object for it: it has no size, and takes no part in the packing)
            }
        }
        std::set<std::string> refitted;
        while (true) {
            std::vector<HoleSpec> holes;
            std::map<std::string, std::uint32_t> own;
            for (std::size_t k = 0; k < ord.size(); ++k) {
                if (!size.contains(ord[k].second)) continue;
                holes.push_back({ord[k].first, k + 1 < ord.size() ? ord[k + 1].first : c.segs.at(static_cast<std::uint32_t>(sg)).length, ord[k].second});
                own[ord[k].second] = ord[k].first;
            }
            const Packed packed = pack_holes(holes, size, c.m.near, {}, limit, !c.b.byte_aligned_code);
            std::vector<std::string> stuck;
            for (const std::vector<std::string>* group : {&packed.no_room_far, &packed.no_room_near}) {
                for (const std::string& nm : *group) {
                    if (own.at(nm) < limit) stuck.push_back(nm);
                }
            }
            if (stuck.empty()) break;
            // A function whose original has no Windows prologue (a driver's stub: `xor ax, ax / retf`) is compiled without the one the compiler
            // writes for a far function (-zW), once, before it is given up: the prologue is what made it too big for its place.
            std::vector<std::string> give_up;
            for (const std::string& nm : stuck) {
                if (!refitted.insert(nm).second || !refit_without_prologue(c, sg, own.at(nm), nm, size)) give_up.push_back(nm);
            }
            if (give_up.empty()) continue;
            for (const std::string& nm : give_up) {
                c.forced.insert(nm);
                size.erase(nm);
                c.evidence(nm, limit < c.segs.at(static_cast<std::uint32_t>(sg)).length
                                   ? std::format("its C finds no room below where segment {} is cut ({:04x}) in a module that loads itself", sg, limit)
                                   : std::format("its C finds no room in fixed segment {}, which must stay the original's size ({:04x} bytes)", sg, limit));
            }
        }
    }
}

// The text of the assembly beside, read once for as long as it does not change; and the symbols it reaches near (`near ptr NAME`).
class NearReach {
public:
    explicit NearReach(stdfs::path folder) : folder_(std::move(folder)) {}
    bool reaches(const std::string& symbol) {
        const std::string text = asm_text();
        if (!cached_ || cached_->first != text) {
            static const Regex near_ptr(R"(near ptr ([\w@$?]+))");
            std::set<std::string> found;
            near_ptr.for_each_match(text, [&](const RegexMatch& m) {
                found.emplace(m.group(1));
                return true;
            });
            cached_ = std::make_pair(text, std::move(found));   // (found again only when the assembly has changed since)
        }
        return cached_->second.contains(symbol);
    }

private:
    struct Read {
        std::uintmax_t size = 0;
        stdfs::file_time_type time;
        std::string text;
    };
    std::string asm_text() {
        std::vector<std::string> parts;
        const stdfs::path dir = folder_ / "asm";
        std::error_code ec;
        if (stdfs::is_directory(dir, ec)) {
            std::vector<stdfs::path> files;
            for (const auto& entry : stdfs::directory_iterator(dir, ec)) {
                if (entry.path().extension() == ".asm") files.push_back(entry.path());
            }
            std::sort(files.begin(), files.end());   // (the order of the names)
            for (const stdfs::path& p : files) {
                const std::uintmax_t size = stdfs::file_size(p, ec);
                const auto time = cb::fs::last_write_time(p, ec);
                Read& r = read_[p.string()];
                if (r.size != size || r.time != time || r.text.empty()) r = {size, time, read_text_lossy(p)};
                parts.push_back(r.text);
            }
        }
        return text::join(parts, "\n");
    }
    stdfs::path folder_;
    std::map<std::string, Read> read_;   // each file read once
    std::optional<std::pair<std::string, std::set<std::string>>> cached_;
};

}  // namespace

std::vector<std::string> internal::data_segment_lines(const Segments& segs, const formats::ne::Header& header) {
    const auto options = [](std::uint32_t flags) {
        std::vector<std::string> out;
        for (const SegmentOption& o : kSegmentOptions) {
            const char* pick = (flags & o.bit) ? o.set : o.clear;
            if (*pick != 0) out.push_back(pick);
        }
        return text::join(out, " ");
    };
    constexpr std::uint16_t kLibrary = 0x8000, kDataMask = 3, kSingleData = 1;
    std::vector<std::string> lines;
    // (a program's is MULTIPLE where nothing is said; SUWIN's is SINGLE)
    if (!(header.flags & kLibrary) && (header.flags & kDataMask) == kSingleData) lines.push_back("option oneautodata");
    for (const auto& [n, sg] : segs) {
        if (!sg.is_data()) continue;
        const std::string how = options(sg.flags);
        // The automatic one is a group, and one part that is fixed makes all of it fixed: every class in it is named, CONST too, which is empty.
        if (n == header.autodata_segment)
            for (const char* part : {"BEGDATA", "DATA", "BSS", "CONST", "STACK"}) lines.push_back(std::format("segment class '{}' {}", part, how));
        else
            lines.push_back(std::format("segment 'CODEBREAKER_SEGMENT_{}' {}", n, how));
    }
    return lines;
}

namespace {

// The module's source form (build/source_form.hpp), from what this build linked: <folder>/source. The names it writes are the symbol tables'
// for an import called by number and for a function the decompiler left as sub_<seg>_<off>.
void write_source_form(Ctx16& c, const std::map<std::string, asm16::Import>& imports, const std::string& base) {
    Built& b = c.b;
    source_form::Input in;
    in.build_folder = c.folder;
    in.module = b.name;
    in.own_front = own_front::wanted();
    in.own_resources = in.own_front || !x86link::is_chosen();
    const std::string linked = fs::read_text(c.folder / "m.lnk");
    for (std::string_view line : text::lines(linked)) in.link_lines.emplace_back(line);
    in.made = [&c](const stdfs::path& object) { return c.builder().made(object); };
    std::map<std::string, std::size_t> per_stem;
    for (const auto& [name, stem] : c.stems) ++per_stem[stem];
    for (const auto& [name, stem] : c.stems)
        if (!stem.starts_with("asm/") && per_stem[stem] == 1) in.stem_function[stem] = name;
    const ReadableNames known = c.services.readable_names ? c.services.readable_names(c.path) : ReadableNames{};
    {
        in.parameters = known.parameters;
        for (const auto& [symbol, imported] : imports) {
            const auto* ordinal = std::get_if<std::uint16_t>(&imported.which);
            if (ordinal == nullptr) continue;
            const auto name = known.imports.find({text::upper(imported.module), *ordinal});
            if (name != known.imports.end()) in.names[symbol] = name->second;
        }
        for (const auto& [va, name] : c.by_va) {
            const auto place = c.m.where.find(static_cast<core16::Va>(va));
            if (!name.starts_with("sub_") || place == c.m.where.end()) continue;
            const auto recovered = known.functions.find(std::format("{}:{:04x}", place->second.seg, place->second.off));
            if (recovered != known.functions.end()) in.names[name] = recovered->second;
        }
        // the data segment's variables (g_0064, the decompiler's name for the word at 0x64) by the symbol file's names
        const std::string data_prefix = std::format("{}:", c.autodata);
        for (const auto& [key, name] : known.globals)
            if (key.starts_with(data_prefix))
                if (const auto off = text::parse_int<std::uint32_t>(std::string_view(key).substr(data_prefix.size()), 16)) {
                    const std::string global = std::format("g_{:04x}", *off);
                    if (c.mheader.find("#define " + global + " ") != std::string::npos) in.names[global] = name;   // (one the C has)
                }
    }
    if (b.resources && b.resources->rc && b.resources->link_res) {
        in.rc = b.resources->rc;
        in.res = b.resources->link_res;
        std::error_code ec;
        if (stdfs::is_directory(c.folder / "res", ec))
            for (const auto& e : stdfs::recursive_directory_iterator(c.folder / "res", ec))
                if (e.is_regular_file()) in.resource_files.push_back(stdfs::relative(e.path(), c.folder));
    }
    for (const std::string& line : in.link_lines)
        if (line.starts_with("option stub=")) in.carried.emplace_back(line.substr(12));
    in.documents = {base + ".def", base + "_public.h"};
    in.locals = c.m.local_names;
    in.local_types = c.m.local_types;
    in.import_sdk = c.m.import_sdk;
    // the SDK's structures, as the 16-bit windows.h declares them
    const stdfs::path declarations = symbols::prototypes::HeaderFolders::shipped(config::current().checkout_root());
    in.sdk_structures = source_form::sdk_structures(symbols::windows_declarations::read(symbols::windows_declarations::list16(declarations)).declared);
    in.pascal_imports = c.m.pascal_imports;
    const source_form::SourceForm form = source_form::write(in);
    // RECOVERY.md: where each function's form and each name came from (the build's own record of the module, module.l2.json)
    {
        source_form::RecoveryInput r;
        r.own_front = in.own_front;
        r.own_resources = in.own_resources;
        r.module = b.name;
        const Bytes original = fs::read_file(c.path);
        r.size = original.size();
        r.sha256 = crypto::to_hex(crypto::sha256(original));
        r.sources = known.sources;
        r.headers = known.headers;
        for (const auto& [symbol, imported] : imports)
            if (const auto* ordinal = std::get_if<std::uint16_t>(&imported.which)) r.import_of[symbol] = std::format("{}.{}", text::upper(imported.module), *ordinal);
        Json doc;   // (null when the file is not JSON: no units then)
        json::try_parse(fs::read_text(c.folder / "module.l2.json"), doc);
        if (doc.is_object() && doc.contains("units") && doc["units"].is_array()) {
            for (const Json& u : doc["units"]) {
                source_form::RecoveryInput::Unit unit;
                unit.name = u.value("name", std::string());
                if (const auto o = u.find("origin"); o != u.end() && o->is_object()) {
                    unit.seg = o->value("segment", 0u);
                    unit.off = o->value("offset", 0u);
                }
                unit.c = u.value("node", std::string()) == "MethodDecl";
                // (C that is there because its instructions did not assemble, not because it was found right, says so)
                const std::string* refused = b.assembly_refused.find(unit.name);
                unit.reason = !unit.c ? u.value("reason", std::string()) : refused != nullptr ? "NOT TRUSTED: its instructions do not assemble: " + *refused : std::string();
                if (!unit.name.empty()) r.units.push_back(std::move(unit));
            }
        }
        fs::write_text(form.folder / "RECOVERY.md", source_form::recovery(r, form));
    }
    b.source_form = form.folder;
    b.source_missing = form.missing;
    b.source_named_parameters = form.named_parameters;
    b.source_named_locals = form.named_locals;
    b.source_typed_variables = form.typed_variables;
    b.source_sdk_imports = form.sdk_imports;
    b.source_structured_locals = form.structured_locals;
    b.source_renamed_imports = 0;
    b.source_renamed_functions = 0;
    b.source_renamed_globals = 0;
    for (const auto& [from, to] : form.renamed) {
        if (imports.contains(from)) ++b.source_renamed_imports;
        else if (from.starts_with("g_")) ++b.source_renamed_globals;
        else ++b.source_renamed_functions;
    }
}

}  // namespace

std::optional<stdfs::path> ModuleBuilder::build16(Built& b, const stdfs::path& original, const ct::Module16& m, const stdfs::path& folder) const {
    const Services& s = services_;
    const toolchain::watcom::OpenWatcom& ow = s.open_watcom;
    const stdfs::path wcc = ow.tool("wcc"), wlink = ow.tool("wlink");   // (16-bit Windows: its compiler and packager)
    if (wcc.empty() || wlink.empty()) throw UsageError("OpenWatcom's 16-bit compiler is not set up (settings.json: openwatcom)");
    if (!m.description) throw UsageError("a 16-bit module is built with its description");
    const Env env = ow.environment(toolchain::watcom::Target::Win16);
    Ctx16 c{.services = s, .b = b, .path = original, .m = m, .folder = folder, .ne = formats::ne::Module::open_file(original), .cc = {wcc, env, true}, .wlink = wlink,
            .wasm = ow.tool("wasm"), .env = env};
    c.iface = s.interface_of(original);
    for (const formats::ne::Segment& sg : c.ne.segments()) c.segs[sg.index] = sg;
    c.by_va = m.made.by_va();
    c.mtexts = m.made.texts();
    c.mheader = decompile::period16::header(m.made.header());   // (what the functions compile against, in the period's spelling)
    for (const auto& [va, name] : c.by_va) {
        const auto place = m.where.find(static_cast<core16::Va>(va));
        if (place != m.where.end()) c.at[place->second] = name;
    }
    c.mheader += c.returning_twice();
    c.order = m.made.order();
    c.carried = m.segments;
    c.autodata = c.ne.header().autodata_segment;
    b.with_text = c.order.size();
    // the guard: a function the description does not have would be taken for the tail of the one before it, and erased with it if that one is
    // rebuilt from C -- never silently
    {
        std::set<core16::SegOff> known;
        for (const auto& [place, name] : c.at) known.insert(place);
        b.hidden = decompile::describe::hidden_functions(c.ne, known);
    }
    // (the medium model; MCODE: see the link order; size: a function rebuilt from C goes back into its place when it fits)
    // (a module for Windows before 3.0 runs on an 8086, in real mode: 8086 instructions, and the far frames marked with `inc bp` that its KERNEL
    // walks to fix return addresses when it moves a code segment -- the compiler marks them only below the 386)
    const bool real_mode = c.ne.header().linker_version < 5;   // (LINK 4: Windows 1.x and 2.x; their headers have no expected version)
    for (const std::string& f : functions::cflags16()) {
        if (f != "-ms") c.cflags.push_back(real_mode && f == "-3" ? "-0" : f);
    }
    for (const char* f : {"-mm", "-fpi87", "-os", "-nc=MCODE"})
        if (f != std::string_view("-os") || !functions::without_optimization()) c.cflags.emplace_back(f);   // (-os behind -od would optimize again)
    b.byte_aligned_code = !functions::without_optimization();   // (-os: the code segment of each object is byte-aligned)

    compile_functions(c);
    const std::shared_ptr<const decompile::data::Data> d = make_data(c);
    b.data = d;
    c.publics = publics_of(s, folder, c.stems);
    decide_forced(c);
    const bool self_loading = loads_itself(c.ne.data());
    decide_resident(c, self_loading);

    NearReach near_reach(folder);
    std::set<std::string> fresh;   // (the folders beside whose header is written)
    // A far function rebuilt from C, compiled into a code segment of its own beside its segment (CODE<n>X) -- for one that does not fit back
    // into its place. -> its stem, or nullopt. Not in a module that loads itself (KRNL386: DOS loads the whole file and its own start sets up its
    // segments and entries -- only the ones the original has; an export moved to a segment of ours is a "Call to Undefined Dynalink").
    const auto bound = [&](const std::string& text) {
        static const Regex call_name(R"(\b(\w+)\s*\()");
        bool calls_near = false;
        call_name.for_each_match(after_brace(text), [&](const RegexMatch& call) {
            if (m.near.contains(std::string(call.group(1)))) calls_near = true;
            return !calls_near;
        });
        // it calls near ones, which only its own segment reaches (or reads its segment's own bytes through CS)
        static const Regex code_read(R"(\bcodebreaker_code_\d+\b)");
        return calls_near || text.find("code __near *") != std::string::npos || text.find("codebreaker_cs()") != std::string::npos || code_read.test(text);
    };
    const ElsewhereFn elsewhere = [&](const std::string& name) -> std::optional<std::string> {
        const auto seg = c.segment_of.find(name);
        if (seg == c.segment_of.end() || m.near.contains(name) || self_loading) return std::nullopt;
        const std::string& text = c.texts.at(name);
        if (bound(text)) return std::nullopt;
        const auto published = c.publics.find(name);
        const std::string sym = published != c.publics.end() ? published->second.symbol : "_" + name;
        if (near_reach.reaches(sym)) return std::nullopt;   // hand-written code beside it reaches it near
        const stdfs::path sub = folder / std::format("s{:02d}x", seg->second);
        std::error_code ec;
        stdfs::create_directories(sub, ec);
        if (fresh.insert(sub.string()).second) c.builder().write_header(sub, c.mheader);   // (the header beside the function, as in its own folder -- this build's, not one left from before)
        const std::string stem = stdfs::path(c.stems.at(name)).filename().string();
        std::vector<std::string> flags = c.cflags;
        flags.push_back(std::format("-nt=CODE{}X", seg->second));
        flags.push_back("-nc=XCODE");
        const std::string why = c.builder().compile(c.cc, c.flags_again(std::move(flags), name), sub, stem, text);
        if (!why.empty()) b.elsewhere_why[name] = why;
        return why.empty() ? std::optional<std::string>(std::format("s{:02d}x/{}", seg->second, stem)) : std::nullopt;
    };

    b.near_names = m.near;   // (for placing them: a near one stays in its segment)
    for (const auto& [name, stem] : c.stems) {
        if (!m.near.contains(name) && c.texts.contains(name) && bound(c.texts.at(name))) b.bound_names.insert(name);
    }
    for (const auto& [seg, c_text] : m.code_data) {   // (linked after the segment's code, below: the frame leaves room for it)
        const std::uint32_t n = static_cast<std::uint32_t>(seg);
        const std::string stem = std::format("code{:02d}", seg);
        if (c.builder().compile(c.cc, c.flags_for(n), folder, stem, c_text).empty()) {
            b.code_data_size[n] = static_cast<std::uint32_t>(toolchain::msc6::object_code(fs::read_file(folder / (stem + ".obj"))).code.size());
            if (const auto names = c.by_segment.find(n); names != c.by_segment.end())
                for (const std::string& name : names->second)
                    if (const auto text = c.texts.find(name); text != c.texts.end() && reads_code_data(text->second, seg)) b.code_data_readers[n].insert(name);
        }
    }
    const Assembler assembler(s, c.wasm, env, folder, own_front::wanted());   // (with our own front end, our own assembler)
    // What the build writes in assembly itself.
    const auto assemble_part = [&](const std::string& stem, const std::string& text) -> ToolRun {
        if (assembler.own()) {
            const Assembler::Result r = assembler.assemble(stem, text);
            return {r.code, r.message, {}};
        }
        fs::write_text(folder / (stem + ".asm"), text);
        ToolRun r = run_tool(c.wasm, {"-q", "-fo=" + stem + ".obj", stem + ".asm"}, folder, env, std::chrono::minutes(10));
        if (r.code == 0) c.builder().note_made(folder / (stem + ".obj"), {fs::to_text(c.wasm.stem()), {"-q"}, stem + ".asm", text, folder});
        return r;
    };
    const ReadInPlaceFn read_in_place = [&](std::uint32_t seg, const CodeDataInPlace& layout) -> std::optional<std::map<std::string, std::string>> {
        for (const auto& [name, text] : c.texts) {   // (C of another segment has the other layout)
            const auto own = c.segment_of.find(name);
            if (reads_code_data(text, seg) && (own == c.segment_of.end() || own->second != seg)) return std::nullopt;
        }
        const stdfs::path sub = folder / std::format("s{:02d}d", seg);
        std::error_code ec;
        stdfs::create_directories(sub, ec);
        c.builder().write_header(sub, layout.header);
        std::map<std::string, std::string> out;
        for (const std::string& name : b.code_data_readers[seg]) {
            const auto stem = c.stems.find(name);
            if (stem == c.stems.end() || stem->second.empty() || stem->second.starts_with("asm/")) continue;
            const std::string file = stdfs::path(stem->second).filename().string();
            if (!c.builder().compile(c.cc, c.flags_again(c.flags_for(seg), name), sub, file, c.texts.at(name)).empty()) return std::nullopt;
            out[name] = std::format("s{:02d}d/{}", seg, file);
        }
        return out;
    };
    AssemblyJob job{s, b, c.ne, c.at, c.segs, c.stems, c.publics, folder, assembler, c.carried, c.forced, elsewhere, read_in_place};
    const std::map<std::string, asm16::Import> asm_imports = assemble16(job);
    if (!b.code_data_in_place.empty()) {   // (for the gate, which takes the places of the data from the header)
        std::string header = c.mheader;
        for (const auto& [seg, unused] : b.code_data_in_place)
            if (auto layout = code_data_in_place(header, seg)) header = std::move(layout->header);
        fs::write_text(folder / "m.h", header);
    }
    for (const auto& [name, why] : m.failed) {   // no C, and not rebuilt from its instructions
        if (!b.assembled.contains(name) && !b.rejected.contains(name)) b.rejected.insert_or_assign(name, why);
    }
    // the C the build does not use, each with why, for whoever mends what made it: nothing else keeps it
    {
        const stdfs::path unused = folder / "rejected";
        std::error_code ec;
        stdfs::remove_all(unused, ec);
        stdfs::create_directories(unused, ec);
        for (const std::string& n : c.order) {
            const std::string* why = b.assembled.find(n);
            if (why == nullptr) why = b.rejected.find(n);
            if (why != nullptr && !why->starts_with("written in assembly") && c.texts.contains(n)) fs::write_text(unused / (n + ".c"), "// " + *why + "\n" + c.texts.at(n));
        }
    }

    const definitions::Interface& iface = c.iface;
    std::vector<std::string> lines = {std::string("format windows") + (iface.library ? " dll" : ""), "name m.dll",
                                      "option quiet, map, nodefaultlibs, caseexact, packcode=1, packdata=0",
                                      std::format("option modname='{}'", iface.name)};
    const formats::ne::Header& header = c.ne.header();
    if (header.heap_size != 0) lines.push_back(std::format("option heapsize={}", header.heap_size));
    if (header.stack_size != 0) lines.push_back(std::format("option stack={}", header.stack_size));   // (the linker refuses a size of 0)
    if (header.autodata_segment == 0) {
        // (no automatic data segment in the original -- WIN87EM, SYSTEM.DRV: their functions run on the caller's DS. The build's own little DGROUP
        // made one, and the loader set it up)
        lines.push_back("option noautodata");
    }
    if (!iface.description.empty()) lines.push_back("option description '" + text::replace_all(iface.description, "'", " ") + "'");
    // what the original's header says of it, as its linker was told: the Windows version it expects (3.10: Windows treats a 3.0 module the old
    // way), protected mode only, and no application type (KERNEL's)
    {
        const ByteView file = c.ne.data();
        const std::size_t ne_at = c.ne.ne_offset();
        const std::uint32_t expected = ne_at + 0x40 <= file.size() ? static_cast<std::uint32_t>(file[ne_at + 0x3E]) | static_cast<std::uint32_t>(file[ne_at + 0x3F]) << 8 : 0;
        // (LINK 4, Windows 1 and 2's, knew no such field: what is there is no version, and a module of theirs expects none -- and is
        // for a real-mode loader: no protected-mode privilege level in its segments' flags, which Windows 1's loader reads otherwise)
        if (c.ne.header().linker_version < 5) lines.push_back("option version=0.0, realmode");
        else if (expected != 0) lines.push_back(std::format("option version={}.{}", expected >> 8, expected & 0xFF));
        if (header.flags & 0x0008) lines.push_back("option protmode");
        if (!(header.flags & 0x0300)) lines.push_back("option noapptype");
    }
    if (!own_front::wanted()) lines.push_back("libpath " + fs::to_text(ow.lib_dir(toolchain::watcom::Target::Win16)));   // lib286/win: the real library, not the stub above it
    const std::uint32_t cs = header.cs_ip >> 16, ip = header.cs_ip & 0xFFFF;
    const auto entry = cs != 0 ? c.at.find(Place{cs, ip}) : c.at.end();
    const bool entry_rebuilt = entry != c.at.end() && c.publics.contains(entry->second);
    if (entry_rebuilt) {
        lines.push_back("option start=" + quote_symbol(c.publics.at(entry->second).symbol));
        b.entry = entry->second + ", the function at the original's entry point";
    } else if (cs != 0) {
        c.extra("entry", "int2 __far __stdcall codebreaker_entry()\n{\n  return 1;\n}\n");
        lines.push_back("option start='_codebreaker_entry'");
        b.entry = std::format("a stand-in that reports success (the original's entry point {}:{:04x} has no reconstruction)", cs, ip);
    } else {
        b.entry = "none, as in the original";
    }
    lines.push_back("file data.obj");   // first: the data segment starts with it
    // A segment none of whose functions is its instructions has no frame (module_asm16): its C is linked as it is and is kept as C as much as
    // a frame's -- the gate runs it beside the original too. (Without this a module none of whose functions is forced to its instructions
    // linked all of its C and ran none of it.)
    for (const std::string& n : c.order) {
        const auto stem = c.stems.find(n);
        if (stem != c.stems.end() && !stem->second.starts_with("asm/") && !b.rejected.contains(n) && !b.assembled.contains(n) && !b.moved_c.contains(n))
            b.placed_c.insert(n);
    }
    std::set<std::string> used_c = b.placed_c;
    used_c.insert(b.moved_c.begin(), b.moved_c.end());
    // (the C calls int31_ax_bx_cx_dx(...) and reads int_CF; codebreaker_int is only behind those, in m.h. Looked for by that name alone, the routines
    // were never linked: 70 functions of SYSDETMG called and stored through names the linker had put at 0, and the gate turned them down)
    static const Regex takes_interrupt(R"(\bcodebreaker_int|\bint[0-9a-f]{2}_[a-z]|\bint_[A-Z]{2}\b)");
    const bool uses_interrupts = std::any_of(used_c.begin(), used_c.end(), [&](const std::string& n) {
        const std::string* text = c.mtexts.find(n);
        return text != nullptr && takes_interrupt.test(*text);
    });
    // (in a segment of their own; for a module that loads itself, whose start-up sets up the original's segments and no more, at the end of its last code
    // segment: KRNL386's 2:564C, run at every read of WIN.INI, called INT 21h's in a fifth segment that was never loaded)
    bool interrupts_last = false;
    b.left_out.clear();     // (a module is made in rounds: the last one's count)
    if (!m.interrupts.empty() && uses_interrupts) {
        // the interrupts the module's C takes (none, with every function rebuilt from its instructions: then nothing is added to the original's segments)
        std::set<std::uint32_t> vectors;
        for (const ct::Interrupt& i : m.interrupts) vectors.insert(i.vector);
        const std::string routines = self_loading && !c.by_segment.empty() ? ct::interrupt_routines(vectors, std::format("CODE{}", c.by_segment.rbegin()->first), "MCODE")
                                                                                     : ct::interrupt_routines(vectors);
        interrupts_last = self_loading;
        const ToolRun r = assemble_part("interrupts", routines);
        if (r.code == 0) {
            if (!interrupts_last) lines.push_back("file interrupts.obj");
        } else {
            b.error = "the interrupt routines: " + trimmed_tail(!r.out.empty() ? r.out : r.err, 200);
            b.left_out.push_back(b.error);
        }
    }
    for (const std::string& stem : b.lead_ins) lines.push_back("file " + stem + ".obj");   // each code segment starts with its lead-in
    {
        const std::set<std::string> lead_set(b.lead_ins.begin(), b.lead_ins.end());
        std::set<std::string> seen;
        for (const std::string& n : c.order) {   // (a run of functions written in assembly is one object)
            const auto stem = c.stems.find(n);
            if (stem == c.stems.end()) continue;
            if (seen.insert(stem->second).second && !lead_set.contains(stem->second)) lines.push_back("file " + stem->second + ".obj");
        }
    }
    // the original's data that the C of a segment reads through CS (c_text: codebreaker_code_<n>), after the segment's code -- for a segment with
    // any such function rebuilt from C
    b.code_data.clear();
    for (const auto& [seg, c_text] : m.code_data) {
        std::vector<std::string> readers;
        if (const auto names = c.by_segment.find(static_cast<std::uint32_t>(seg)); names != c.by_segment.end()) {
            for (const std::string& n : names->second) {
                const auto stem = c.stems.find(n);
                const auto text = c.texts.find(n);
                if (stem != c.stems.end() && !stem->second.starts_with("asm/") && text != c.texts.end() && reads_code_data(text->second, seg)) readers.push_back(n);
            }
        }
        if (readers.empty()) continue;
        if (b.code_data_in_place.contains(static_cast<std::uint32_t>(seg))) {
            b.code_data.push_back({seg, readers});
            continue;
        }
        const std::string why = c.builder().compile(c.cc, c.flags_for(static_cast<std::uint32_t>(seg)), folder, std::format("code{:02d}", seg), c_text);
        if (!why.empty()) {
            b.left_out.push_back(std::format("the data code segment {}'s C reads through CS: {}", seg, why));
            if (b.error.empty()) b.error = b.left_out.back();
        } else {
            if (!b.code_data_placed.contains(static_cast<std::uint32_t>(seg))) lines.push_back(std::format("file code{:02d}.obj", seg));
            b.code_data.push_back({seg, readers});
        }
    }
    if (interrupts_last && b.error.empty()) lines.push_back("file interrupts.obj");
    if (cs != 0 && !entry_rebuilt) lines.push_back("file entry.obj");
    for (const auto& [seg, names] : c.by_segment) {   // each code segment loaded as the original's was
        const auto info = c.segs.find(seg);
        const std::uint32_t flags = info != c.segs.end() ? info->second.flags : 0x1D10;
        std::vector<std::string> opts;
        for (const SegmentOption& o : kSegmentOptions) {
            const char* pick = (flags & o.bit) ? o.set : o.clear;
            if (*pick != 0) opts.push_back(pick);
        }
        // (GDI has four segments of 32-bit code, called through far pointers: loaded as 16-bit code they fault at once)
        if (info != c.segs.end() && formats::ne::is_32bit_code(c.ne.header(), info->second)) opts.push_back("use32");
        lines.push_back(std::format("segment 'CODE{}' {}", seg, text::join(opts, " ")));
    }
    // The runtime's code (_TEXT, class CODE: the long multiply and divide C calls) is fixed for a real-mode loader: the build reaches its
    // segments by number, never through the entry table, and Windows 1 moves a moveable segment under a far call made that way (USER's
    // MSTOTICS calling __U4D hung at the MS-DOS Executive)
    if (c.ne.header().linker_version < 5) lines.push_back("segment class 'CODE' fixed preload");
    for (std::string& line : data_segment_lines(c.segs, c.ne.header())) lines.push_back(std::move(line));
    // the original's DOS part (its stub -- KRNL386's is its real-mode start, which finds the NE header by its own length and runs from the whole file
    // DOS loads)
    if (const auto stub = write_dos_stub(original, folder)) {
        lines.push_back("option stub=" + *stub);
        lines.push_back("option stubverbatim");
    }
    // its file alignment, and -- where its loader fixes are all by segment number, chained, as the original linker wrote KRNL386's (which relocates
    // itself, before there is an entry table to go through) -- ours the same
    lines.push_back(std::format("option alignment={}", 1u << header.alignment_shift));
    // ... and its resources' own, when that is another (LINK 4's: 16 bytes in a file of 512 -- a resource's length is counted in it, and Windows 1
    // reads a resource as long as it says)
    if (header.resource_table != header.resident_names_table) {
        const ByteView file = c.ne.data();
        const std::size_t at = c.ne.ne_offset() + header.resource_table;
        if (at + 2 <= file.size()) {
            const unsigned shift = static_cast<unsigned>(file[at]) | static_cast<unsigned>(file[at + 1]) << 8;
            if (shift != header.alignment_shift && shift > 0 && shift < 16) lines.push_back(std::format("option resalignment={}", 1u << shift));
        }
    }
    if (segment_number_fixups(c.ne)) lines.push_back("option selectorfixups");
    // ... and where the original leaves an exported function's offset to the loader, through the entry table (LINK 4: Windows 1.01's
    // MakeProcInstance(About) pairs it with the entry's segment), ours does as well
    else if (entry_offset_fixups(c.ne)) lines.push_back("option entryoffsets");
    // ... and where the original's was: its code segments first, by their numbers (segment n is the original's segment n -- what reaches one by its
    // number finds it), what the build adds (CODE<n>X, the runtime's _TEXT) after them
    std::vector<std::uint32_t> code_numbers, data_numbers;   // (data_numbers: the ones that are not code)
    for (const auto& [n, sg] : c.segs) (sg.is_data() ? data_numbers : code_numbers).push_back(n);
    const bool all_rebuilt = !code_numbers.empty() && std::all_of(code_numbers.begin(), code_numbers.end(), [&](std::uint32_t n) { return c.by_segment.contains(n); });
    if (all_rebuilt) {
        std::vector<std::string> segment_names;
        for (std::uint32_t n : code_numbers) segment_names.push_back(std::format("segment CODE{}", n));
        std::string order_line = "order clname MCODE " + text::join(segment_names, " ");
        // the data segments after them, each at its number as there: the automatic one (its classes) and those carried as they were
        // (CODEBREAKER_SEGMENT_<n>, class FAR_DATA). Anything the build adds goes after all of the original's -- a runtime helper's code put before a
        // data segment renumbers it and every selector after it (USER's segment 44, its second data segment, became 46 behind the long-division routine)
        const std::uint32_t max_code = code_numbers.back();
        if (!data_numbers.empty() && data_numbers.front() == max_code + 1) {
            std::vector<std::uint32_t> far_segments;
            for (std::uint32_t n : data_numbers)
                if (n != c.autodata) far_segments.push_back(n);
            const bool in_data = std::find(data_numbers.begin(), data_numbers.end(), c.autodata) != data_numbers.end();
            const bool all_below = std::all_of(far_segments.begin(), far_segments.end(), [&](std::uint32_t n) { return n < c.autodata; });
            const bool all_above = std::all_of(far_segments.begin(), far_segments.end(), [&](std::uint32_t n) { return n > c.autodata; });
            if (far_segments.empty() || (std::is_sorted(far_segments.begin(), far_segments.end()) && (!in_data || all_below || all_above))) {
                std::vector<std::string> pieces;
                for (std::uint32_t n : data_numbers) {
                    if (n == c.autodata) {
                        pieces.push_back("clname BEGDATA clname DATA clname BSS clname STACK");
                    } else if (n == far_segments[0]) {
                        std::vector<std::string> names;
                        for (std::uint32_t k : far_segments) names.push_back(std::format("segment CODEBREAKER_SEGMENT_{}", k));
                        pieces.push_back("clname FAR_DATA " + text::join(names, " "));
                    }
                }
                order_line += " " + text::join(pieces, " ");
            }
        }
        lines.push_back(order_line + " clname XCODE clname CODE");   // (the runtime's CODE last)
    } else {
        std::vector<std::string> missing;
        for (std::uint32_t n : code_numbers)
            if (!c.by_segment.contains(n)) missing.push_back(std::to_string(n));
        b.layout = "segments renumbered: the original's code segments [" + text::join(missing, ", ") + "] are not all rebuilt";
    }
    // the module's resources
    if (!resources::read_module(original).resources.empty()) {
        b.resources = resources::rebuild(ow, original, folder);
        if (b.resources->link_res) lines.push_back("option resource=" + b.resources->link_res->filename().string());
    }
    std::map<std::string, asm16::Import> imports;
    for (const auto& [symbol, imported] : m.imports) imports[symbol] = {imported.first, static_cast<std::uint16_t>(imported.second)};
    // (SUWIN's five from VERX: with no such line each was given a stand-in that does nothing)
    for (const auto& [symbol, imported] : m.named_imports) imports.try_emplace(symbol, asm16::Import{imported.first, imported.second});
    for (const auto& [symbol, imported] : d->imports) imports.try_emplace(symbol, asm16::Import{imported.module, imported.by});
    for (const auto& [symbol, imported] : asm_imports) imports.try_emplace(symbol, imported);
    // a C name compiled as __stdcall with an open argument list is the symbol `_name`; one declared __pascal (called in the SDK's order,
    // decompile/calls16) is NAME, and `_name` too where the module's assembly calls it
    for (const auto& [symbol, imported] : imports) {
        const std::string what = std::holds_alternative<std::uint16_t>(imported.which) ? std::to_string(std::get<std::uint16_t>(imported.which))
                                                                                         : quote_symbol(std::get<std::string>(imported.which));
        const bool sdk_order = m.pascal_imports.contains(symbol);
        if (!sdk_order || asm_imports.contains(symbol)) lines.push_back(std::format("import _{} {}.{}", symbol, imported.module, what));
        if (sdk_order) lines.push_back(std::format("import {} {}.{}", decompile::calls16::pascal_symbol(symbol), imported.module, what));
    }

    // The module's constants -- entries of segment 0xFE, KERNEL's __AHINCR, __0040H and the like: values, not places. Each is a public EQU in
    // constants.asm, which the linker exports as a constant entry.
    std::map<std::uint32_t, definitions::Export> constants;
    for (const definitions::Export& e : iface.exports) {
        if (const auto* far = std::get_if<Far16>(&e.address); far != nullptr && far->seg == 0xFE) constants[e.ordinal] = e;
    }
    const auto const_symbol = [](const definitions::Export& e) {
        return e.name && text::is_identifier(*e.name) ? *e.name : std::format("constant_{}", e.ordinal);
    };
    if (!constants.empty()) {
        std::vector<std::string> src = {std::format("; {} -- the values it exports as constants (entry segment 0FEh)", iface.name), ""};
        for (const auto& [ordinal, e] : constants) {   // (by ordinal)
            src.push_back("public " + const_symbol(e));
            src.push_back(std::format("{} equ 0{:X}h", const_symbol(e), std::get<Far16>(e.address).off));
        }
        src.push_back("end");
        src.push_back("");
        if (assemble_part("constants", text::join(src, "\n")).code == 0) {
            lines.push_back("file constants.obj");
        } else {
            constants.clear();
        }
    }
    // The names a floating-point instruction's fix-up is of (asm16.cpp; the compiler's own code has them too), where the original has such fix-ups: the
    // loader makes those instructions calls of the emulator where there is no coprocessor. Undefined, the linker left the fix-ups out.
    if (std::any_of(c.segs.begin(), c.segs.end(), [&](const auto& s) {
            const std::vector<formats::ne::Relocation> records = c.ne.relocations(s.second);
            return std::any_of(records.begin(), records.end(), [](const formats::ne::Relocation& r) { return std::holds_alternative<formats::ne::OsFixupRef>(r.target); });
        })) {
        std::string src = "; the emulator's fix-ups: the values are the loader's to add\n";
        for (const char* name : {"FIARQQ", "FISRQQ", "FICRQQ", "FIERQQ", "FIDRQQ", "FIWRQQ"}) src += std::format("public {0}\n{0} equ 0\n", name);
        src += "end\n";
        if (assemble_part("emulator", src).code == 0) {
            lines.push_back("file emulator.obj");
        }
    }
    const definitions::SymbolAt symbol_at = [&](const definitions::Export& e) -> std::optional<std::string> {
        if (constants.contains(e.ordinal)) return const_symbol(e);
        const auto* far = std::get_if<Far16>(&e.address);
        if (far == nullptr) return std::nullopt;
        if (const auto exported = d->exported.find({far->seg, far->off}); exported != d->exported.end()) return "_" + exported->second;   // exported data: its part of the segment
        const auto fn = c.at.find(Place{far->seg, far->off});
        if (fn == c.at.end() || !c.publics.contains(fn->second)) return std::nullopt;
        return c.publics.at(fn->second).symbol;
    };
    {
        definitions::Directives directives = definitions::export_directives(iface, symbol_at);
        lines.insert(lines.end(), directives.lines.begin(), directives.lines.end());
        b.exports_missing = std::move(directives.missing);
    }
    // Windows 1.x and 2.x: the original's entries that it does not export, at their ordinals (LINK 4 made one for each far function of a movable
    // segment a far pointer reaches -- a far pointer to it is the entry's, its offset filled in by the loader: Windows 1.01 GDI's callbacks -- and
    // a module may list data: SYSTEM's 14th, its timer table). Ours made only as its fixups met them would be numbered otherwise, and a far
    // pointer's offset half, met first, would be the function's own.
    if (c.ne.header().linker_version < 5) {
        // (in the automatic data segment: the variable the data is cut into there, as decompile/data names it -- the export's name, else
        // export_N; of two at one offset the higher ordinal's -- WINOLDAP's 3 to 8)
        std::map<std::uint32_t, std::string> data_at;
        {
            std::map<std::uint32_t, std::string> names;
            for (const std::vector<formats::ne::Name>& table : {c.ne.resident_names(), c.ne.nonresident_names()})
                for (const formats::ne::Name& n : table)
                    if (n.ordinal != 0) names[n.ordinal] = n.name;
            std::map<std::uint32_t, formats::ne::Entry> by_ordinal;
            for (const formats::ne::Entry& e : c.ne.entries())
                if (e.kind != formats::ne::Entry::Kind::Unused) by_ordinal[e.ordinal] = e;
            for (const auto& [ordinal, e] : by_ordinal) {
                if (e.segment != c.ne.header().autodata_segment || e.offset == 0) continue;
                const auto n = names.find(ordinal);
                data_at[e.offset] = "_" + (n != names.end() ? n->second : std::format("export_{}", ordinal));
            }
        }
        for (const formats::ne::Entry& e : c.ne.entries()) {
            if (e.kind == formats::ne::Entry::Kind::Unused || (e.flags & 1) || e.segment == 0xFE) continue;
            const auto fn = c.at.find(Place{e.segment, e.offset});
            const auto mid = b.mid_entries.find({e.segment, e.offset});   // (in the middle of a function written in assembly: its label)
            std::string symbol;
            if (fn != c.at.end() && c.publics.contains(fn->second)) symbol = c.publics.at(fn->second).symbol;
            else if (mid != b.mid_entries.end()) symbol = mid->second;
            else if (e.segment == c.ne.header().autodata_segment && data_at.contains(e.offset)) symbol = data_at.at(e.offset);
            else continue;
            lines.push_back(std::format("export codebreaker_entry_{0}.{0}='{1}' internal", e.ordinal, symbol));
        }
    }
    if (functions::with_wincompiler()) {
        std::vector<Bytes> objects;
        for (const std::string& line : lines)
            if (line.starts_with("file ") && line.ends_with(".obj")) objects.push_back(c.builder().object(folder / line.substr(5)));
        if (const auto wanted = long_routines_missing(objects); !wanted.empty()) {
            // (by our assembler with our own front end: Microsoft's 16-bit C has no word for a function without an entry)
            std::string why;
            if (own_front::wanted()) {
                const std::string source = long_routines_assembly(wanted, true, "longs_TEXT", "XCODE");
                fs::write_text(folder / "longs.asm", source);
                fs::write_file(folder / "longs.obj", long_routines_object(wanted, true, "longs_TEXT", "XCODE"));
                c.builder().note_made(folder / "longs.obj", {"x86asm", {}, "longs.asm", source, folder});
            } else why = c.extra("longs", long_routines_source(wanted, true));
            if (why.empty()) lines.push_back("file longs.obj");
            else {
                b.left_out.push_back("the routines for integers of 4 bytes: " + why);
                if (b.error.empty()) b.error = b.left_out.back();
            }
        }
    }
    if (!own_front::wanted()) lines.push_back("library clibm.lib");   // (else every routine our code calls is among ours)
    const auto stand_in = [&](const std::string& symbol) { return stand_in_from_header(c.mheader, symbol); };
    const auto compile_extra = [&](const std::string& stem, const std::string& text) { return c.extra(stem, text); };
    std::optional<stdfs::path> image = link_resolving(b, *services_.builder, wlink, env, folder, lines, stand_in, compile_extra);
    // As the function-by-function build does (build/functions): a function that reaches near for something in another segment (the original called it
    // far; the text has lost that) cannot be linked, and a segment whose rebuilt functions come to more than 64K cannot be either. Those functions become
    // stand-ins -- the largest first, for a segment too big -- and the module is linked again.
    static const Regex file_apart(R"(file (s\d+/f\d+)\.obj.*?not in the same segment)");
    static const Regex size_over(R"(size of segment CODE(\d+) exceeds 64k by (\d+) bytes)");
    std::map<std::string, std::string> by_stem;
    for (const auto& [name, stem] : c.stems) by_stem[stem] = name;
    const auto object_size = [&](const std::string& n) { return fs::file_size(folder / (c.stems.at(n) + ".obj")); };
    for (int attempt = 0; attempt < 120 && !image; ++attempt) {
        const auto apart = file_apart.search(b.error);
        const auto over = size_over.search(b.error);
        std::vector<std::pair<std::string, std::string>> swap;
        if (apart && by_stem.contains(std::string(apart->group(1))) && !b.rejected.contains(by_stem.at(std::string(apart->group(1))))) {
            std::string line;
            for (std::string_view ln : text::lines(b.error)) {
                if (ln.find(apart->group(1)) != std::string_view::npos) {
                    line = ln;
                    break;
                }
            }
            swap.emplace_back(by_stem.at(std::string(apart->group(1))), "reaches near for something in another segment: " + trimmed_tail(line, 160));
        } else if (over) {
            const std::uint32_t seg = text::parse_int<std::uint32_t>(over->group(1)).value_or(0);
            const std::uint64_t need = text::parse_int<std::uint64_t>(over->group(2)).value_or(0) + 512;
            std::uint64_t freed = 0;
            // First the far ones, largest first, go to the segment beside (CODE<n>X): they are called far, from anywhere. Only what that cannot free
            // becomes stand-ins.
            bool moved_now = false;
            std::vector<std::pair<std::uint64_t, std::string>> cands;
            const auto in_seg = c.by_segment.find(seg);
            const std::vector<std::string> names = in_seg != c.by_segment.end() ? in_seg->second : std::vector<std::string>();
            for (const std::string& n : names) {
                // (one in its place in a frame leaves a gap there: what follows moved up, and SYSDETMG's sub_5_C3F2 read its table where it had been)
                if (c.stems.contains(n) && !b.rejected.contains(n) && !m.near.contains(n) && !b.moved_c.contains(n) && !b.assembled.contains(n) && !b.fixed_c.contains(n) &&
                    !c.stems.at(n).starts_with("asm/"))
                    cands.emplace_back(object_size(n), n);
            }
            const auto largest_first = [](const auto& x, const auto& y) { return x.first > y.first || (x.first == y.first && y.second < x.second); };
            std::sort(cands.begin(), cands.end(), largest_first);
            for (const auto& [bytes, n] : cands) {
                if (freed >= need) break;
                const std::string old = "file " + c.stems.at(n) + ".obj";
                const auto at_line = std::find(lines.begin(), lines.end(), old);
                if (at_line == lines.end()) continue;
                const std::optional<std::string> moved = elsewhere(n);
                if (moved && !moved->empty()) {
                    *at_line = "file " + *moved + ".obj";
                    c.stems[n] = *moved;
                    b.moved_c.insert(n);
                    freed += bytes;
                    moved_now = true;
                }
            }
            if (moved_now) {
                b.error.clear();
                b.absent.clear();
                image = link_resolving(b, *services_.builder, wlink, env, folder, lines, stand_in, compile_extra);
                continue;
            }
            // Then the largest that stand after the segment's frame as C go back to their instructions, which fill the places left for them: the module is
            // built again with those (segment 5 of a SYSDETMG built by OpenWatcom, FDB8h bytes of 64K, came to 2451 too many)
            cands.clear();
            for (const std::string& n : names) {
                if (c.stems.contains(n) && !b.rejected.contains(n) && !b.moved_c.contains(n) && !b.assembled.contains(n) && !b.fixed_c.contains(n) && !b.gated.contains(n) &&
                    !c.stems.at(n).starts_with("asm/"))
                    cands.emplace_back(toolchain::msc6::object_code(fs::read_file(folder / (c.stems.at(n) + ".obj"))).code.size(), n);
            }
            std::sort(cands.begin(), cands.end(), largest_first);
            for (const auto& [bytes, n] : cands) {
                if (freed >= need) break;
                b.resident_overflow.insert_or_assign(n, "too large: the functions of its segment do not fit in 64K when rebuilt");
                freed += bytes;
            }
            if (!b.resident_overflow.empty()) return image;
            cands.clear();
            for (const std::string& n : names) {   // (one in assembly is the original's size already, and the file it is in may hold others)
                if (c.stems.contains(n) && !b.rejected.contains(n) && !b.assembled.contains(n) && !c.stems.at(n).starts_with("asm/")) cands.emplace_back(object_size(n), n);
            }
            std::sort(cands.begin(), cands.end(), largest_first);
            for (const auto& [bytes, n] : cands) {
                if (freed >= need) break;
                swap.emplace_back(n, "too large: the functions of its segment do not fit in 64K when rebuilt");
                freed += bytes;
            }
        }
        if (swap.empty()) break;
        for (const auto& [name, why] : swap) {
            const std::string& stem = c.stems.at(name);
            const std::size_t slash = stem.find('/');
            if (!c.builder().compile(c.cc, c.flags_for(c.segment_of.at(name)), folder / stem.substr(0, slash), stem.substr(slash + 1), functions::stand_in(c.texts.at(name))).empty())
                return image;   // not even a stand-in compiles: give up
            b.rejected.insert_or_assign(name, why);
        }
        b.error.clear();
        b.absent.clear();
        image = link_resolving(b, *services_.builder, wlink, env, folder, lines, stand_in, compile_extra);
    }
    // (what reaches near across the end of its segment is told, or on request goes back to its instructions, and the module is built again)
    if (std::error_code ec; image && !b.only_c && stdfs::is_regular_file(folder / "m.map", ec)) {
        std::map<std::string, std::string> symbols;
        for (const auto& [name, published] : b.publics) symbols[published.symbol] = name;
        const std::vector<NearAcross> calls = near_across_the_end(folder, read_text_lossy(folder / "m.lnk"), read_text_lossy(folder / "m.map"));
        // (one that was to go back and is C again could not be written so)
        const AroundTheEnd around = around_the_end(calls, c.stems, symbols, [&](const std::string& n) { return !b.gated.contains(n) && !b.rejected.contains(n); });
        for (const std::string& n : around.go_back) b.resident_overflow.insert_or_assign(n, std::string(kAcrossTheEnd));
        if (!b.resident_overflow.empty()) return image;
        b.near_across = calls.size();
        b.near_across_with_c = around.with_c;
        if (around.left != 0) b.left_out.push_back(std::format("A WAY AROUND THE END OF ITS SEGMENT FOR {} NEAR CALLS (CB_NEAR_WRAPS)", around.left));
    }
    b.stand_in_addresses.clear();
    for (const auto& [va, name] : c.by_va) {
        const auto place = m.where.find(static_cast<core16::Va>(va));
        if (b.rejected.contains(name) && place != m.where.end()) b.stand_in_addresses.insert(Address(place->second));
    }
    if (std::error_code ec; image && stdfs::is_regular_file(folder / "m.map", ec)) {   // (what refers to such a name refers to 0)
        std::set<std::string> symbols;
        for (const auto& [name, published] : b.publics) symbols.insert(published.symbol);
        const std::vector<std::string> names = names_without_place(read_text_lossy(folder / "m.map"), symbols);
        if (!names.empty()) b.left_out.push_back(std::format("A PLACE FOR {} OF ITS NAMES (0000:0000 in the image): {}", names.size(), text::join(names, ", ")));
    }
    std::error_code map_error;
    b.moved_numbers.clear();   // (a module is made in rounds: the last one's count)
    if (image && !b.kept_numbers.empty() && stdfs::is_regular_file(folder / "m.map", map_error))
        b.moved_numbers = numbers_of_moved(b.kept_numbers, read_text_lossy(folder / "m.map"));
    if (image && b.data_error.empty()) {   // is the data where the code expects it?
        std::string map_text;
        std::error_code ec;
        if (stdfs::is_regular_file(folder / "m.map", ec)) map_text = read_text_lossy(folder / "m.map");
        static const Regex group(R"(^DGROUP\s+([0-9a-fA-F]{4}):([0-9a-fA-F]{4}))", RegexFlags::Multiline);
        static const Regex mine(R"(^([0-9a-fA-F]{4}):([0-9a-fA-F]{4})[+*]?\s+_codebreaker_data\s*$)", RegexFlags::Multiline);
        const auto g = group.search(map_text);
        const auto k = mine.search(map_text);
        if (!(g && k && g->group(1) == k->group(1) && g->group(2) == k->group(2))) b.data_error = "the data did not land at the start of the automatic data segment";
        if (self_loading && b.data_error.empty() && c.segs.contains(c.autodata)) b.data_error = data_past_its_room(map_text, c.segs.at(c.autodata).min_alloc);
        b.is_data_misplaced = !b.data_error.empty();
    }
    // (each export declared as the back end wrote its function's heading from L2: m.declarations)
    const std::string file_name = original.filename().string();
    const std::string base = text::lower(original.stem().string());
    fs::write_text(folder / (base + ".def"), definitions::definition_file(iface, file_name));
    fs::write_text(folder / (base + "_public.h"), definitions::public_header(iface, file_name, [&](const definitions::Export& e) -> std::optional<std::string> {
        const auto* far = std::get_if<Far16>(&e.address);
        if (far == nullptr) return std::nullopt;
        const auto fn = c.at.find(Place{far->seg, far->off});
        if (fn == c.at.end()) return std::nullopt;
        const auto declared = m.declarations.find(fn->second);
        return declared == m.declarations.end() ? std::nullopt : std::optional<std::string>(declared->second);
    }));
    // the module as one L2 tree, whatever each function came back as (docs/design/l2.md, "One tree for a whole module")
    {
        std::map<std::int64_t, std::int64_t> lengths;
        for (const auto& [n, sg] : c.segs) lengths[n] = sg.length;
        b.l2_arena = std::make_shared<Arena>();
        b.l2 = module_document(*b.l2_arena, b.name, m, b.assembled, c.stems, folder, lengths);
        json::save(folder / "module.l2.json", translate::l2::to_json(*b.l2), json::Style::PythonCompatible);
    }
    if (image) write_source_form(c, imports, base);
    return image;
}

}  // namespace cb::build::module

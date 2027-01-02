// decompile/decompiler_lanes.cpp -- the decompiler's lanes: a 32-bit module (PE) and a PowerPC image through the description of the
// module, a virtual device driver, a DOS program, a NES cartridge; any executable as the text of one .c file; and the command.
#include <algorithm>
#include <chrono>
#include <cctype>
#include <format>
#include <regex>
#include <set>
#include <thread>

#include <nlohmann/json.hpp>

#include "analyze/conventions.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/log.hpp"
#include "core/parallel.hpp"
#include "core/text.hpp"
#include "decompile/cpp_files.hpp"
#include "decompile/alloca_blocks.hpp"
#include "decompile/c_text.hpp"
#include "decompile/c_text_dos.hpp"
#include "decompile/decompiler.hpp"
#include "decompile/to_file.hpp"
#include "decompile/decompiler_internal.hpp"
#include "decompile/pe_split.hpp"
#include "decompile/rust_files.hpp"
#include "decompile/m6502.hpp"
#include "formats/detect.hpp"
#include "formats/dos.hpp"
#include "formats/language.hpp"
#include "formats/le.hpp"
#include "formats/nes.hpp"
#include "formats/pe.hpp"
#include "formats/pe_functions.hpp"
#include "formats/rust_places.hpp"
#include "decompile/cpp_check.hpp"
#include "decompile/cpp_l2.hpp"
#include "decompile/cpp_program.hpp"
#include "symbols/cpp_eh.hpp"
#include "decompile/cpp_text_x64.hpp"
#include "symbols/c_library.hpp"
#include "symbols/cpp_classes.hpp"
#include "symbols/dos_interrupts.hpp"
#include "symbols/ordinals.hpp"
#include "l2/backends/cpp17_tree/native.hpp"
#include "l2/l2.hpp"

namespace cb::decompile::decompiler {

using internal::hex;
using internal::hex8;
using internal::upper_hex;

namespace {

constexpr std::uint16_t kMachineX86 = 0x014C;
constexpr std::uint16_t kMachinePowerPc = 0x01F2;
constexpr std::uint16_t kMachineX64 = 0x8664;

// The functions an x64 module says it has (formats/pe: the entry, the exports, the .pdata entries), and those its virtual function
// tables hold (a leaf function, `mov eax, 4 / ret`, has no .pdata entry), by address.
std::vector<Va> lanes_x64_functions(const formats::pe::Image& image) {
    std::set<Va> out;
    const Va base = static_cast<Va>(image.header().image_base);
    for (const std::uint32_t rva : image.x64_function_starts()) out.insert(base + rva);
    for (const std::uint64_t va : symbols::cpp_classes::x64::find_classes(image).slot_functions) out.insert(static_cast<Va>(va));
    return {out.begin(), out.end()};
}

// The functions the carve of an x86 module finds, by address.
std::vector<Va> lanes_carved_functions(const std::filesystem::path& module) {
    std::vector<Va> out;
    for (const formats::pe_functions::Function& f : formats::pe_functions::function_spans(formats::pe::Image::open(module))) out.push_back(f.start);
    return out;
}

// The functions of a PE module that is not 32-bit x86: PowerPC's from its image, x64's from .pdata, anything else's from the carve.
template <class Env>
std::vector<Va> lanes_stated_functions(Env& environment, const std::filesystem::path& module, std::uint16_t machine) {
    if (machine == kMachinePowerPc) return environment.powerpc_functions(module);
    if (machine == kMachineX64) return lanes_x64_functions(formats::pe::Image::open(module));
    return lanes_carved_functions(module);
}

// The 6502 as a function-finder reads it.
formats::Decoder lanes_decoder_6502() {
    return [](ByteView memory, std::uint32_t pc) -> std::optional<formats::DecodedInsn> {
        const std::optional<m6502::Insn> insn = m6502::decode(memory, pc, pc);
        if (!insn) return std::nullopt;
        formats::DecodedInsn out;
        out.size = insn->size;
        if (insn->target) out.target = *insn->target;
        if (insn->mnemonic == "JSR") out.flow = formats::Flow::Call;
        else if (insn->mnemonic == "JMP") out.flow = out.target ? formats::Flow::Jump : formats::Flow::Indirect;
        else if (insn->mnemonic == "RTS" || insn->mnemonic == "RTI") out.flow = formats::Flow::Return;
        else if (insn->mnemonic == "BRK") out.flow = formats::Flow::Halt;
        else out.flow = out.target ? formats::Flow::Branch : formats::Flow::Next;
        return out;
    };
}

// Decompile a description; then, while the output calls places not yet known as functions (`func_0x...`), add those inside the
// module's code and decompile them too.
template <class Described, class LineFor>
Functions lanes_grow(Decompiler& decompiler, Described& d, const LineFor& line_for, int rounds, std::span<const Va> only = {}) {
    Run first = decompiler.run(d.path, only);
    OrderedMap<std::string, std::string> out = first.texts;
    std::map<Va, std::string> by_va = first.by_va;
    std::map<std::string, core16::StructNote> structures;
    const auto take_structures = [&](const Run& r) {
        for (const auto& [name, notes] : r.notes)
            for (const core16::StructNote& s : notes.structs) structures.insert_or_assign(s.name, s);
    };
    take_structures(first);
    for (int round = 0; round < rounds; ++round) {
        std::set<Va> news;
        for (const auto& [name, text] : out)
            for (const Va va : placeholders(text, nullptr)) news.insert(va);
        for (auto it = news.begin(); it != news.end();) {
            bool inside = false;
            for (const auto& [object, span] : d.spans) inside = inside || (span.first <= *it && *it < span.first + span.second);
            if (d.names.contains(*it) || !inside) it = news.erase(it);
            else ++it;
        }
        if (news.empty()) break;
        for (const Va va : news) {
            const auto [name, line] = line_for(va);
            d.names[va] = name;
            d.lines.push_back(line);
        }
        d.write();
        std::set<Va> both = news;   // (made while these were unknown)
        for (const auto& [va, name] : by_va) {
            const std::string* text = out.find(name);
            for (const Va c : news)
                if (text != nullptr && text->find("func_0x" + hex8(c)) != std::string::npos) {
                    both.insert(va);
                    break;
                }
        }
        const Run more = decompiler.run(d.path, std::vector<Va>(both.begin(), both.end()));
        for (const auto& [name, text] : more.texts) out.insert_or_assign(name, text);
        for (const auto& [va, name] : more.by_va) by_va[va] = name;
        take_structures(more);
    }
    std::map<std::string, std::string> known;
    for (const auto& [va, name] : d.names) known[hex8(va)] = name;
    Functions result;
    for (const auto& [name, text] : out) result.texts.insert_or_assign(name, known.empty() ? text : by_their_names(text, known));
    for (const auto& [va, name] : by_va) result.order.push_back(name);
    result.by_va = std::move(by_va);
    result.structures = std::move(structures);
    return result;
}

}  // namespace

// A character of a source file's name in a version string (`lex.c`, `p0scanner.c`, `grammar.y`).
bool lanes_file_char(std::uint8_t c) { return std::isalnum(c) != 0 || c == '_' || c == '.' || c == '-'; }

// What a real-mode program has of the compiler's library: the functions that are not the program's, and what goes at the top of its C.
struct DosLibrary {
    std::set<Va> skipped;                 // the library's functions: described, so callers call them by name, but not decompiled
    std::vector<LibraryFunction> found;
    std::string header;
    std::map<std::string, std::vector<std::string>> pointers;   // name -> the C type of each pointer argument (c_text_dos::Layout)
    std::set<std::string> nothing;                              // the names whose header says they return nothing (void)
    std::set<std::string> doubles;                              // the names whose header says they return a double
};

// Match the program's functions against the library signatures. A function that matches is named as the library names it, given the
// prototype its header declares (how many words each call passes, what it returns), and left out of what is decompiled: nobody wrote
// `strcpy` for this program. The description is rewritten to say so.
DosLibrary lanes_dos_library(Decompiler& decompiler, describe::DosDescription& d, const std::filesystem::path& checkout) {
    DosLibrary out;
    std::vector<Va> starts;
    for (const auto& [va, fn] : d.analysis->functions) starts.push_back(va);
    const std::map<Va, LibraryFunction> identified = decompiler.context().environment->dos_library(d.program, starts);
    if (identified.empty()) return out;
    symbols::c_library::CLibrary prototypes;
    try {
        prototypes = symbols::c_library::CLibrary::load(checkout / "config" / "symbols" / "c_library.json");
    } catch (const Error&) {   // (no table: the functions are named, their arguments left to the analysis)
    }
    std::set<std::string> used;
    std::map<std::string, std::vector<std::string>> by_library;   // library -> the names with no header of their own
    std::set<std::string> headers;
    for (const auto& [va, what] : identified) {
        std::string name = text::sanitize_identifier(what.name);
        if (name.empty() || !used.insert(name).second) name = (name.empty() ? "library" : name) + "_" + upper_hex(static_cast<std::int64_t>(va - d.base), 5), used.insert(name);
        const analyze::dos_functions::Function& fn = d.analysis->functions.at(static_cast<std::uint32_t>(va));
        const symbols::c_library::Prototype* p = prototypes.find(what.name);
        // a large or compact model's data pointers are far
        const std::uint32_t pointer_bytes = what.library.find("large") != std::string::npos || what.library.find("compact") != std::string::npos ? 4 : 2;
        std::string line = "F\t" + hex(va) + "\t" + name + "\t0\t__cdecl16" + std::string(analyze::dos_functions::name_of(fn.distance));
        if (p != nullptr) {
            headers.insert(p->header);
            const std::uint32_t result = p->result_bytes(pointer_bytes);
            line += "\t" + (result == 2 || result == 4 ? std::to_string(result) : std::string());
            const std::vector<std::string> sizes = p->argument_sizes(pointer_bytes);
            if (!sizes.empty()) line += "\t" + text::join(sizes, ",");
            if (!p->pointers.empty()) out.pointers[name] = p->pointers;
            if (p->result == 'v') out.nothing.insert(name);
            if (p->result == 'd') out.doubles.insert(name);
        } else {
            by_library[what.library].push_back(name);
        }
        for (std::string& existing : d.lines) {
            if (!existing.starts_with("F\t" + hex(va) + "\t")) continue;
            existing = line;
            break;
        }
        d.names[va] = name;
        out.skipped.insert(va);
        out.found.push_back({name, what.library, what.bytes});
    }
    // what the analysis took for functions inside a library function's code (hand-written assembly jumps to and calls its own
    // labels: `_setargv`'s argument scanner) is that function's, not the program's: called by name, not decompiled
    for (const auto& [va, what] : identified) {
        const std::string& owner = d.names.at(va);
        for (auto it = d.analysis->functions.upper_bound(static_cast<std::uint32_t>(va));
             it != d.analysis->functions.end() && it->first < va + what.bytes; ++it) {
            const Va inner = it->first;
            if (identified.contains(inner)) break;
            const std::string name = owner + "_" + upper_hex(static_cast<std::int64_t>(inner - d.base), 5);
            for (std::string& existing : d.lines)
                if (existing.starts_with("F\t" + hex(inner) + "\t")) {
                    existing = "F\t" + hex(inner) + "\t" + name + "\t0\t__cdecl16" + std::string(analyze::dos_functions::name_of(it->second.distance));
                    break;
                }
            d.names[inner] = name;
            out.skipped.insert(inner);
        }
    }
    d.write();
    for (const std::string& h : headers) out.header += "#include <" + h + ">\n";
    // the compiler the program was linked with: the one most of its library functions are from. A function only another
    // compiler's library has a row for is that code -- said so, not claimed as that compiler's
    std::map<std::string, std::size_t> by_compiler;
    for (const LibraryFunction& f : out.found) ++by_compiler[f.library.substr(0, f.library.find(':'))];
    std::string linked;
    std::size_t most = 0;
    for (const auto& [compiler, n] : by_compiler)
        if (n > most) linked = compiler, most = n;
    for (const auto& [library, names] : by_library) {
        const bool own = library.substr(0, library.find(':')) == linked;
        out.header += (own ? "\n/* from " : "\n/* the same code as in ") + library + ", called by name: " + text::join(names, ", ") + " */";
    }
    return out;
}


// The C++ of a unit (translate/backends/cpp17_tree/native), every function of it there with a body that works. A function the typed tree cannot make compile as
// C++ is written as C in a companion unit (<name>_c.c; the C++ declares it extern "C"), and one C does not take either stays there as the decompiler's own C text,
// behind CB_RAW_C: the compiler of the machine reads the C++ and the companion (side by side, each in parts: a compiler stops after a hundred errors per unit),
// the functions that hold the errors move one tier down, and it reads them again until it finds no function left to move. Without a compiler the text is handed
// on as written. CB_CPP_CHECK=0: no compiler is run.
struct NativeText {
    std::string text, c_text;
    cpp_files::Layout layout;      // where the writer put each class, body and global (the program by class: cpp_files)
    std::size_t functions = 0;     // functions written as C++ (members and free functions)
    std::size_t kept_as_c = 0;     // functions in the companion, written as C from the typed tree
    std::size_t kept_raw = 0;      // functions in the companion as the decompiler's C text (not yet written as C: not built until CB_RAW_C)
    std::size_t errors = 0;        // lines of errors that remain in the C++ and the companion (in no function that can move)
    std::size_t members_failing = 0;
    std::string compiler;
    bool unchecked = false;        // a compiler is there and did not read the text
};

std::vector<cpp_check::Part> lanes_parts(const std::vector<translate::cpp17tree::native::Span>& spans) {
    std::vector<cpp_check::Part> parts;
    for (std::size_t i = 0; i < spans.size();) {
        std::size_t j = i;
        while (j + 1 < spans.size() && spans[j].last - spans[i].first < 2500) ++j;
        parts.push_back({spans[i].first, j + 1 < spans.size() ? spans[j + 1].first - 1 : spans[j].last});
        i = j + 1;
    }
    if (parts.size() < 2) parts.clear();
    return parts;
}

constexpr std::string_view kTiers = "cpp_tiers";

NativeText lanes_native_text(translate::ir::Node* unit, bool x86, const std::filesystem::path& work, base::cache::Cache* cache) {
    namespace native = translate::cpp17tree::native;
    translate::ir::Node* units[] = {unit};
    native::Options options;
    options.before_1998 = env::flag("CB_CPP_BEFORE_1998");
    if (x86) options.word = 4;
    native::Output out = native::write(units, options);
    NativeText result;
    const bool check_on = env::flag("CB_CPP_CHECK", true);
    if (const auto keep = env::get("CB_CPP_CHECK_KEEP")) {   // (for whoever studies what does not compile)
        fs::make_dirs(fs::from_text(*keep));
        fs::write_text(fs::from_text(*keep) / "round0.cpp", out.text);
        if (!out.c_text.empty()) fs::write_text(fs::from_text(*keep) / "round0_c.c", out.c_text);
        fs::write_text(fs::from_text(*keep) / "declined.txt", text::join(out.declined, "\n"));
    }
    const auto finish = [&](native::Output& o) {
        result.functions = o.spans.size() + o.in_c.size() + o.as_text.size();   // (written: in the C++ and in its companion)
        result.kept_as_c = o.in_c.size();
        result.kept_raw = o.as_text.size();
        result.layout = {o.spans, o.classes, o.globals_first, o.globals_last};
        result.text = std::move(o.text);
        result.c_text = std::move(o.c_text);
    };
    // (the verdict is kept, keyed on the text the first writing gives and the compiler that reads it: the same program is not read again)
    std::string key;
    if (check_on) {
        std::uint64_t h = 1469598103934665603ull;
        for (const char c : out.text) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
        std::uint64_t compiler_hash = 1469598103934665603ull;   // (and the compiler that reads it: another Visual Studio or clang judges the same text differently)
        for (const char c : cpp_check::compiler_identity(x86)) compiler_hash = (compiler_hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
        key = std::format("{:016x}-{}-{}-{:08x}-v4", h, out.text.size(), x86 ? "x86" : "x64", static_cast<std::uint32_t>(compiler_hash ^ (compiler_hash >> 32)));
        const std::optional<std::string> listed = cache == nullptr || env::get("CB_CPP_CHECK_KEEP") ? std::nullopt   // (a study of the reasons reads the program again)
                                                                                                    : cache->value<std::string>(kTiers, key);
        if (listed) {
            for (const std::string_view l : text::lines(*listed)) {
                if (l.size() > 2 && l[0] == 'c' && l[1] == ' ') options.as_c.insert(std::string(l.substr(2)));
                else if (l.size() > 2 && l[0] == 't' && l[1] == ' ') options.as_text.insert(std::string(l.substr(2)));
            }
            out = native::write(units, options);
            finish(out);
            return result;
        }
    }
    const bool trace = env::flag("CB_CPP_CHECK_TRACE");
    std::map<std::string, std::string> why_raw, why_moved;   // (why each function left C++: what Visual C++ said of its first error)
    // (what the writer cannot write as C++ is the companion's already: the first writing took it)
    if (check_on) {
        for (int round = 0; round < 40; ++round) {
            const std::size_t header_lines = out.spans.empty() ? 0 : out.spans.front().first - 1;
            const std::size_t c_header_lines = out.c_spans.empty() ? 0 : out.c_spans.front().first - 1;
            const std::vector<cpp_check::Part> parts = lanes_parts(out.spans), c_parts = lanes_parts(out.c_spans);
            cpp_check::Verdict cv, cc;
            std::thread other;   // (one side thread, not a pool: the C++ check and the companion check overlap, and the caller joins it)
            const bool side_by_side = !parallel::little_memory();   // (the companion is read at the same time as the C++, where there is memory for two compilers)
            if (!out.c_spans.empty())
                other = std::thread([&] { cc = c_parts.empty() ? cpp_check::check(out.c_text, x86, work, true, cache) : cpp_check::check_parts(out.c_text, c_header_lines, c_parts, x86, work, true, cache); });
            if (!side_by_side && other.joinable()) other.join();
            cv = parts.empty() ? cpp_check::check(out.text, x86, work, false, cache) : cpp_check::check_parts(out.text, header_lines, parts, x86, work, false, cache);
            if (other.joinable()) other.join();
            result.compiler = cv.compiler;
            if (round == 0)
                if (const auto keep = env::get("CB_CPP_CHECK_KEEP")) {
                    fs::write_text(fs::from_text(*keep) / "round0.log", cv.log);
                    if (!cc.log.empty()) fs::write_text(fs::from_text(*keep) / "round0_c.log", cc.log);
                }
            if (trace) std::fprintf(stderr, "lanes: round %d: %s, C++ %zu error lines%s, companion %zu%s (%zu in C, %zu raw)\n", round, cv.compiler.c_str(), cv.error_lines.size(), cv.complete ? "" : " (more behind)", cc.error_lines.size(), cc.complete ? "" : " (more behind)", out.in_c.size(), out.as_text.size());
            if (!cv.ran) {
                result.unchecked = cpp_check::compiler_identity(x86) != "none";
                break;
            }
            if (cv.unread || cc.unread) {   // (nothing is known of what was not read: the verdict is not kept, and the program says it is unchecked)
                result.unchecked = true;
                break;
            }
            result.errors = cv.error_lines.size() + cc.error_lines.size();
            result.members_failing = 0;
            bool more = false;
            std::set<std::string> failing_members;
            for (const std::size_t line : cv.error_lines) {
                const auto it = std::find_if(out.spans.begin(), out.spans.end(), [&](const native::Span& sp) { return sp.first <= line && line <= sp.last; });
                if (it == out.spans.end()) continue;
                if (it->name.find("::") != std::string::npos) failing_members.insert(it->name);   // (a member: the companion cannot take it)
                else if (options.as_c.insert(it->name).second) {
                    more = true;
                    for (const auto& [at, message] : cv.messages)
                        if (at == line) {
                            why_moved[it->name] = message;
                            break;
                        }
                }
            }
            for (const std::size_t line : cc.error_lines) {
                const auto it = std::find_if(out.c_spans.begin(), out.c_spans.end(), [&](const native::Span& sp) { return sp.first <= line && line <= sp.last; });
                if (it != out.c_spans.end() && options.as_text.insert(it->name).second) {
                    more = true;
                    for (const auto& [at, message] : cc.messages)
                        if (at == line) {
                            why_raw[it->name] = message;   // (what the C compiler said of the first error of the function)
                            break;
                        }
                }
            }
            result.members_failing = failing_members.size();
            if (!more) break;
            out = native::write(units, options);
        }
    }
    if (const auto keep = env::get("CB_CPP_CHECK_KEEP")) {   // (why each function is kept raw: what the C compiler said, or why the writer would not)
        std::string reasons;
        for (const std::string& d : out.declined) reasons += d + "\n";
        for (const auto& [name, message] : why_raw) reasons += name + ": " + message + "\n";
        fs::write_text(fs::from_text(*keep) / "raw_reasons.txt", reasons);
        std::string moved;
        for (const auto& [name, message] : why_moved) moved += name + ": " + message + "\n";
        for (const std::string& w : out.moved_why) moved += w + '\n';   // (the ones the writer moved before the compiler read anything)
        fs::write_text(fs::from_text(*keep) / "moved_reasons.txt", moved);   // (the functions that are not C++: the compiler's word on each)
    }
    if (const auto keep = env::get("CB_CPP_CHECK_KEEP")) {   // (what the companion would be if C took every function the C++ did not: for whoever studies why it does not)
        native::Options all = options;
        for (const std::string& n : options.as_text) all.as_c.insert(n);
        all.as_text.clear();
        const native::Output study = native::write(units, all);
        fs::write_text(fs::from_text(*keep) / "study_c.c", study.c_text);
        fs::write_text(fs::from_text(*keep) / "study.cpp", study.text);
        fs::write_text(fs::from_text(*keep) / "study_declined.txt", text::join(study.declined, "\n"));
    }
    if (cache != nullptr && !key.empty() && !result.compiler.empty() && !result.unchecked && result.errors == 0) {
        std::string listed;
        for (const std::string& n : options.as_c) listed += "c " + n + "\n";
        for (const std::string& n : options.as_text) listed += "t " + n + "\n";
        cache->keep(kTiers, key, listed);
    }
    finish(out);
    return result;
}

// What became of each function the engine decompiled: the unit says which it holds and which it leaves out (and why); one it names neither way is said so.
std::vector<std::string> lanes_omitted(const cpp_l2::Stats& stats, const std::vector<std::string>& decompiled, const std::vector<std::string>& by_name) {
    std::set<std::string> known(stats.written.begin(), stats.written.end());
    std::vector<std::string> out = stats.omitted;
    for (const std::string& o : stats.omitted) known.insert(o.substr(0, o.find(':')));
    for (const std::string& n : by_name) {
        if (known.insert(n).second) out.push_back(n + ": a function of the C++ library, identified by its signature and called by name");
    }
    for (const std::string& n : decompiled)
        if (!known.contains(n)) out.push_back(n + ": unaccounted");
    return out;
}

// How a call of an identified function of the C++ library is written: config/symbols/std_calls.txt (a decorated name, a tab, the C++).
std::map<std::string, std::string> lanes_std_calls(const std::filesystem::path& checkout) {
    std::map<std::string, std::string> out;
    const std::filesystem::path table = checkout / "config" / "symbols" / "std_calls.txt";
    const std::string table_text = fs::is_file(table) ? fs::read_text(table) : std::string();
    for (const std::string_view line : text::lines(table_text)) {
        const std::size_t tab = line.find('\t');
        if (!line.empty() && line[0] != '#' && tab != std::string_view::npos) out[std::string(line.substr(0, tab))] = std::string(text::trim(line.substr(tab + 1)));
    }
    return out;
}

// The functions of an x64 module that are a runtime library's are named as the library names them -- so a call reads
// `__security_check_cookie(x)`, not `sub_1400019F0(x)` -- and left out of what is decompiled: nobody wrote the start-up code for
// this program. The description is rewritten to say so; what goes at the top of its C lists them, by library.
std::string lanes_x64_library(describe::PeDescription& d, const std::map<Va, LibraryFunction>& identified) {
    if (identified.empty()) return {};
    std::set<std::string> used;
    for (const auto& [va, name] : d.names)
        if (!identified.contains(va)) used.insert(name);
    const std::string described = fs::read_text(d.path);
    std::vector<std::string> lines;
    for (const std::string_view l : text::lines(described)) lines.emplace_back(l);
    std::map<std::string, std::size_t> f_line;   // "F\t<va>\t" -> its line (lookup only)
    for (std::size_t k = 0; k < lines.size(); ++k)
        if (lines[k].starts_with("F\t")) f_line.emplace(lines[k].substr(0, lines[k].find('\t', 2) + 1), k);
    std::map<std::string, std::vector<std::string>> by_library;
    std::vector<std::string> prototypes;
    for (const auto& [va, what] : identified) {
        const auto named = d.names.find(va);
        const auto at = f_line.find("F\t" + hex(static_cast<std::int64_t>(va)) + "\t");
        if (named == d.names.end() || at == f_line.end()) continue;   // (not a function the description has)
        std::string name = text::sanitize_identifier(what.name);
        if (name.empty() || used.contains(name)) name = (name.empty() ? "library" : name) + "_" + upper_hex(static_cast<std::int64_t>(va), 1);
        used.insert(name);
        std::string& line = lines[at->second];
        const std::size_t name_end = line.find('\t', at->first.size());
        line = at->first + name + (name_end == std::string::npos ? std::string() : line.substr(name_end));
        named->second = name;
        by_library[what.library].push_back(what.name);
        // A C++ name says the function's whole prototype: every caller passes its arguments (without it, a call whose argument
        // register was set three instructions back -- operator new's size in std::string's growth -- was written with none)
        if (const std::optional<std::string> prototype = describe::x64_prototype_of_decorated(what.name))
            prototypes.push_back("P\t" + hex(static_cast<std::int64_t>(va)) + "\t" + *prototype);
    }
    lines.insert(lines.end(), prototypes.begin(), prototypes.end());
    fs::write_text(d.path, text::join(lines, "\n") + "\n");
    std::string out;
    for (const auto& [lib, names] : by_library)
        out += (out.empty() ? "" : "\n") + std::string("/* from ") + lib + ", called by name, not decompiled: " + text::join(names, ", ") + " */";
    return out;
}

// How many 4-byte arguments a function with a frame (`push ebp / mov ebp, esp`, `mov edi, edi` before it or not) reads: the highest
// [ebp+8+4n] its code up to the next function addresses (a ModR/M with an 8-bit displacement from EBP). 0 for a function without that
// frame, or that reads none. (A function that takes a `...` reads no further than its fixed arguments: its callers' extra ones stay
// theirs to count.)
std::size_t framed_arguments(const formats::pe::Image& image, Va va, const std::map<Va, std::string>& starts) {
    const std::uint64_t base = image.header().image_base;
    const auto next = starts.upper_bound(va);
    const std::uint64_t length = std::min<std::uint64_t>(next == starts.end() ? 0x400 : next->first - va, 0x2000);
    const auto code = image.read_rva(static_cast<std::uint64_t>(va) - base, length);
    if (!code || code->size() < 3) return 0;
    const ByteView c = *code;
    std::size_t at = (c[0] == 0x8B && c[1] == 0xFF) ? 2 : 0;   // (mov edi, edi)
    std::size_t body = 0;
    if (at + 3 <= c.size() && c[at] == 0x55 && c[at + 1] == 0x8B && c[at + 2] == 0xEC) body = at + 3;
    else {   // (or the frame a helper builds: `push 0Ch / push scope / call __SEH_prolog4`, the size pushed as 6A ib or 68 id)
        const std::size_t size = c[0] == 0x6A ? 2 : c[0] == 0x68 ? 5 : 0;
        if (size == 0 || size + 10 > c.size() || c[size] != 0x68 || c[size + 5] != 0xE8) return 0;
        body = size + 10;
    }
    std::size_t highest = 0;
    for (std::size_t i = body; i + 1 < c.size(); ++i) {
        if ((c[i] & 0xC7) != 0x45) continue;   // (mod 01, r/m 101: [ebp + disp8], after an opcode that takes a ModR/M)
        static constexpr std::uint8_t kOpcodes[] = {0x8B, 0x89, 0x8D, 0x3B, 0x39, 0x83, 0xFF, 0x0B, 0x03, 0x2B, 0x33, 0x23, 0x85, 0xF7, 0xC7,
                                                    0x80, 0x8A, 0x88, 0xB6, 0xB7, 0xBE, 0xBF, 0x38, 0x3A, 0xD9, 0xDD, 0xF6, 0xC6};
        if (i == 0 || std::find(std::begin(kOpcodes), std::end(kOpcodes), c[i - 1]) == std::end(kOpcodes)) continue;
        const std::uint8_t disp = c[i + 1];
        if (disp >= 8 && disp <= 0x40 && disp % 4 == 0) highest = std::max<std::size_t>(highest, (disp - 4) / 4);
    }
    return highest;
}

// The compiler's frame helpers of a 32-bit module (_EH_prolog3, _SEH_prolog4, _alloca_probe_16 and the like) named in its description as the
// library names them. The engine models a call of one by its name (x86win.cspec's callfixups): unnamed, `call _EH_prolog3` was a call like any
// other, the frame it builds was unknown and every local of the caller read `unaff_EBP + -0x14` -- 892 of Bejeweled Twist's functions.
//
// And the C runtime's functions the program carries, identified, are described with the arguments their declarations give: a cdecl
// function's arguments are otherwise counted at each call from the stack the caller cleans after it, and a caller that cleans
// nothing -- `push ebx / call _time64 / push eax / call srand`, its stack left to the epilogue -- called it with none.
void lanes_x86_frame_helpers(describe::PeDescription& d, const std::map<Va, LibraryFunction>& identified, describe::Knowledge& knowledge,
                             const formats::pe::Image& image, const describe::Knowledge::Conventions& conventions) {
    static const std::set<std::string> helpers = {
        "_EH_prolog", "_EH_prolog3", "_EH_prolog3_GS", "_EH_prolog3_catch", "_EH_prolog3_catch_GS", "_EH_epilog3", "_EH_epilog3_GS",
        "_EH_epilog3_catch", "_EH_epilog3_catch_GS", "_EH_prolog3_align", "_EH_prolog3_GS_align", "_EH_prolog3_catch_align",
        "_EH_prolog3_catch_GS_align", "_EH_epilog3_align", "_EH_epilog3_GS_align", "_SEH_prolog", "_SEH_prolog4", "_SEH_prolog4_GS",
        "_SEH_epilog", "_SEH_epilog4", "_SEH_epilog4_GS", "__alloca_probe", "__alloca_probe_8", "__alloca_probe_16", "__chkstk",
        "__RTC_CheckEsp", "__security_check_cookie", "_ftol", "_ftol2", "_ftol2_sse"};
    std::map<std::string, std::string> renamed;   // "F\t<va>\t" -> the helper's name
    for (const auto& [va, what] : identified) {
        std::string name = what.name;
        if (!helpers.contains(name) && helpers.contains("_" + name)) name = "_" + name;   // (_alloca_probe_16 is __alloca_probe_16 to the engine)
        if (!helpers.contains(name) || !d.names.contains(va)) continue;
        renamed.emplace("F\t" + hex(static_cast<std::int64_t>(va)) + "\t", name);
        d.names[va] = name;
    }
    // (and the C library's own _ftol, reached by `jmp [_ftol]`: its argument is on the floating-point stack, and OPENGL32's and GLU32's C called it with none)
    // (and the stack probe, `jmp [_chkstk]`: it makes the frame, and a caller whose stack was not followed past it called what came after without arguments)
    std::map<std::uint64_t, std::string> ftol_slots;
    for (const formats::pe::Import& i : image.imports())
        if (i.name == "_ftol") ftol_slots.emplace(i.slot_va, "_ftol");
        else if (i.name.starts_with("_CI") && i.name.size() > 3) ftol_slots.emplace(i.slot_va, i.name);   // (_CIpow: its two numbers, and its result, are there too)
        else if (i.name == "_chkstk" || i.name == "_alloca_probe") ftol_slots.emplace(i.slot_va, "__alloca_probe");
    if (!ftol_slots.empty())
        for (auto& [va, name] : d.names) {
            const auto code = image.read_rva(static_cast<std::uint64_t>(va) - image.header().image_base, 6);
            if (!code || code->size() < 6 || (*code)[0] != 0xFF || (*code)[1] != 0x25) continue;
            const std::uint64_t slot = (*code)[2] | ((*code)[3] << 8) | ((*code)[4] << 16) | (static_cast<std::uint32_t>((*code)[5]) << 24);
            const auto helper = ftol_slots.find(slot);
            if (helper == ftol_slots.end()) continue;
            name = helper->second;
            renamed.emplace("F\t" + hex(static_cast<std::int64_t>(va)) + "\t", name);
        }
    // (and the same in the program itself, known by the table it takes)
    const std::uint64_t base = image.header().image_base;
    const auto bytes_at = [&](Va at, std::int64_t n) {
        const auto there = static_cast<std::uint64_t>(at) < base ? std::nullopt : image.read_rva(static_cast<std::uint64_t>(at) - base, static_cast<std::size_t>(n));
        return there ? Bytes(there->begin(), there->end()) : Bytes();
    };
    for (auto& [va, name] : d.names)
        if (const auto known = analyze::conventions::mathematics_of(bytes_at, static_cast<Va>(va)); known && known->starts_with("_CI")) {
            name = *known;
            renamed.insert_or_assign("F\t" + hex(static_cast<std::int64_t>(va)) + "\t", name);
        }
    std::map<std::string, std::string> argued;   // "F\t<va>\t" -> its arguments, `4,4`
    for (const auto& [va, what] : identified) {
        const bool runtime = what.library.find(" C runtime") != std::string::npos || what.library.find(": C runtime") != std::string::npos ||
                             what.library.starts_with("Universal CRT");
        if (!runtime || what.name.empty() || what.name[0] == '?' || helpers.contains(what.name) || !d.names.contains(va)) continue;
        std::size_t count = 0;
        const std::optional<describe::Declared> declared = knowledge.declared(what.name);
        const std::optional<std::int64_t> bytes = knowledge.declared_argument_bytes(what.name);
        if (declared && !declared->varargs && !declared->parameters.empty() && bytes && *bytes == 4 * static_cast<std::int64_t>(declared->parameters.size()))
            count = declared->parameters.size();
        else if (what.name.find("printf") == std::string::npos && what.name.find("scanf") == std::string::npos) {   // (no declaration: what its own code reads)
            count = framed_arguments(image, va, d.names);
            // (or the slots the analysis saw it read: a function without a frame of its own -- memset reads [esp+4..0Ch] -- or one a helper
            // builds it, `push 0Ch / push scope / call __SEH_prolog4` -- free)
            if (const auto s = conventions.slot_args.find(va); count == 0 && s != conventions.slot_args.end() && s->second > 0 && s->second <= 8)
                count = static_cast<std::size_t>(s->second);
        }
        if (count == 0) continue;
        std::string sizes;
        for (std::size_t i = 0; i < count; ++i) sizes += i ? ",4" : "4";
        argued.emplace("F\t" + hex(static_cast<std::int64_t>(va)) + "\t", sizes);
    }
    // (a function that is only `jmp target` takes what its target takes: `operator delete` is `jmp free`)
    std::map<std::string, std::string> jumps_to;   // "F\t<va>\t" of a `jmp target` function -> "F\t<target>\t"
    for (const auto& [va, name] : d.names) {
        const auto code = image.read_rva(static_cast<std::uint64_t>(va) - image.header().image_base, 5);
        if (!code || code->size() < 5 || (*code)[0] != 0xE9) continue;
        const std::int32_t rel = static_cast<std::int32_t>((*code)[1] | ((*code)[2] << 8) | ((*code)[3] << 16) | (static_cast<std::uint32_t>((*code)[4]) << 24));
        const Va target = static_cast<Va>(static_cast<std::int64_t>(va) + 5 + rel);
        jumps_to.emplace("F\t" + hex(static_cast<std::int64_t>(va)) + "\t", "F\t" + hex(static_cast<std::int64_t>(target)) + "\t");
        if (const auto t = argued.find("F\t" + hex(static_cast<std::int64_t>(target)) + "\t"); t != argued.end())
            argued.emplace("F\t" + hex(static_cast<std::int64_t>(va)) + "\t", t->second);
    }
    std::vector<std::string> lines;
    const std::string described = fs::read_text(d.path);
    // (and its convention: no return of its own was seen, so the analysis gave it none, and its C read the target's ECX -- a thiscall
    // method reached through `jmp` -- as an unset in_ECX)
    std::map<std::string, std::string> tail_of;   // "F\t<va>\t" -> the line's fields after the name: pop, convention, result
    for (const std::string_view l : text::lines(described))
        if (l.starts_with("F\t")) {
            const std::size_t key = l.find('\t', 2) + 1, name_end = l.find('\t', key);
            if (key != 0 && name_end != std::string_view::npos) tail_of.emplace(std::string(l.substr(0, key)), std::string(l.substr(name_end)));
        }
    std::map<std::string, std::string> inherited;
    for (const auto& [from, to] : jumps_to) {
        const auto own = tail_of.find(from), its = tail_of.find(to);
        if (own == tail_of.end() || its == tail_of.end()) continue;
        const std::vector<std::string_view> mine = text::split(own->second, '\t'), theirs = text::split(its->second, '\t');
        // (fields: "", pop, convention, ... -- its own says no convention, the target's says one)
        if ((mine.size() < 3 || mine[2].empty()) && theirs.size() >= 3 && !theirs[2].empty()) inherited.emplace(from, its->second);
    }
    if (renamed.empty() && argued.empty() && inherited.empty()) return;
    for (const std::string_view l : text::lines(described)) {
        std::string line(l);
        if (line.starts_with("F\t"))
            if (const auto at = renamed.find(line.substr(0, line.find('\t', 2) + 1)); at != renamed.end()) {
                const std::size_t name_end = line.find('\t', at->first.size());
                line = at->first + at->second + (name_end == std::string::npos ? std::string() : line.substr(name_end));
            }
        if (line.starts_with("F\t"))
            if (const auto at = inherited.find(line.substr(0, line.find('\t', 2) + 1)); at != inherited.end()) {
                const std::size_t name_end = line.find('\t', at->first.size());
                if (name_end != std::string::npos) line = line.substr(0, name_end) + at->second;
            }
        if (line.starts_with("F\t"))   // (cdecl -- the caller cleans -- and no prototype said yet: its arguments, the result left to the analysis)
            if (const auto at = argued.find(line.substr(0, line.find('\t', 2) + 1)); at != argued.end()) {
                const std::vector<std::string_view> f = text::split(line, '\t');
                const std::string va = f.size() > 1 ? std::string(f[1]) : std::string();
                if (f.size() >= 4 && f[3] == "0" && described.find("P\t" + va + "\t") == std::string::npos) {
                    lines.push_back(std::move(line));
                    line = "P\t" + va + "\t-\t" + at->second;
                }
            }
        lines.push_back(std::move(line));
    }
    fs::write_text(d.path, text::join(lines, "\n") + "\n");
}

// Lines put before a description's own bytes: the first that holds an address is the one read.
bool lanes_say_first(const describe::PeDescription& description, std::span<const std::string> shown) {
    const std::string text = fs::read_text(description.path);
    const std::size_t at = text.find("bytes\t");
    if (at == std::string::npos) return false;
    std::string lines;
    for (const std::string& l : shown) lines += l + "\n";
    fs::write_text(description.path, text.substr(0, at) + lines + text.substr(at));
    return true;
}

// Each `_alloca` of a module of 32-bit x86 code shown to the decompiler, in its description.
void lanes_show_allocas(const describe::PeDescription& description, const formats::pe::Image& image, const std::filesystem::path& outdir) {
    std::set<Va> probes;
    for (const auto& [va, name] : description.names) {
        std::string_view plain = name;
        while (plain.starts_with('_')) plain.remove_prefix(1);
        if (plain == "alloca_probe" || plain == "chkstk") probes.insert(va);
    }
    const allocas::Shown shown = allocas::show(image, probes, outdir);
    if (!shown.places.empty()) (void)lanes_say_first(description, shown.lines);
}

// A function the decompiler was told of that the program does not have: what calls it is written, it is not.
void lanes_leave_out(c_text::Decompiled& out, std::string_view made_up) {
    const std::string name(made_up);
    if (std::erase_if(out.by_va, [&](const auto& f) { return f.second == name; }) == 0) return;
    std::erase(out.order, name);
    out.notes.erase(name);
    out.packed.erase(name);
    out.texts.erase(name);
}

// The two functions Microsoft C's start-up code calls around the library's own: its CRT0.ASM is
//     call _cinit / call _setargv / call _setenvp / ... / call main / ... / call exit
// so in a program whose start-up calls _setargv and _setenvp, the function it calls just before them is _cinit (the library's,
// not decompiled) and the first it calls after them is main.
void lanes_dos_startup(describe::DosDescription& d, DosLibrary& library) {
    const analyze::dos_functions::Analysis& a = *d.analysis;
    const auto entry = std::find_if(a.functions.begin(), a.functions.end(),
                                    [](const auto& f) { return f.second.evidence == analyze::dos_functions::Evidence::Entry; });
    if (entry == a.functions.end()) return;
    const auto next = std::next(entry);
    const Va start = entry->first, end = next == a.functions.end() ? d.base + static_cast<Va>(d.image.size()) : static_cast<Va>(next->first);
    const ByteView image(d.image);
    std::vector<Va> calls;   // the start-up code's call targets, in order
    for (Va va = start; va + 3 <= end; ++va) {
        const std::size_t off = static_cast<std::size_t>(va - d.base);
        if (off + 5 > image.size() || off >= a.bytes.size() || a.bytes[off] != analyze::dos_functions::ByteClass::Code) continue;
        if (image[off] == 0xE8) {
            const auto rel = static_cast<std::int16_t>(image[off + 1] | (image[off + 2] << 8));
            const Va cs = static_cast<Va>(entry->second.cs);
            calls.push_back(cs + ((va - cs + 3 + rel) & 0xFFFF));
        } else if (image[off] == 0x9A) {
            calls.push_back(static_cast<Va>(image[off + 3] | (image[off + 4] << 8)) * 16 + (image[off + 1] | (image[off + 2] << 8)));
        }
    }
    auto name_of = [&](Va va) -> std::string {
        const auto n = d.names.find(va);
        return n == d.names.end() ? std::string() : n->second;
    };
    const auto argv = std::find_if(calls.begin(), calls.end(), [&](Va va) { return name_of(va) == "_setargv"; });
    if (argv == calls.end() || std::next(argv) == calls.end() || name_of(*std::next(argv)) != "_setenvp") return;
    auto rename = [&](Va va, const std::string& name) {
        if (!a.functions.contains(static_cast<std::uint32_t>(va)) || !name_of(va).starts_with("sub_")) return false;
        for (std::string& line : d.lines)
            if (line.starts_with("F\t" + hex(va) + "\t")) {
                std::vector<std::string> f;
                for (const std::string_view p : text::split(line, '\t')) f.emplace_back(p);
                f[2] = name;
                line = text::join(f, "\t");
            }
        d.names[va] = name;
        return true;
    };
    if (argv != calls.begin() && rename(*std::prev(argv), "_cinit")) {
        library.skipped.insert(*std::prev(argv));
        library.found.push_back({"_cinit", "Microsoft C start-up code (CRT0DAT.ASM)"});
    }
    // main (int argc, char **argv, char **envp): an int and two data pointers -- far ones in the compact and large models
    bool far_data = false;
    for (const LibraryFunction& f : library.found) far_data = far_data || f.library.find("large-model") != std::string::npos || f.library.find("compact-model") != std::string::npos;
    for (auto it = std::next(argv, 2); it != calls.end(); ++it)
        if (name_of(*it).starts_with("sub_")) {
            if (rename(*it, "main"))
                for (std::string& line : d.lines)
                    if (line.starts_with("F\t" + hex(*it) + "\t")) {
                        const std::vector<std::string_view> f = text::split(line, '\t');
                        if (f.size() >= 5)
                            line = std::format("F\t{}\tmain\t0\t{}\t2\t{}", f[1], f[4], far_data ? "2,4p,4p" : "2,2,2");
                    }
            break;
        }
    d.write();
}

// The words of arguments each of a real-mode program's own functions is called with, as its callers remove them: Microsoft C's
// cdecl caller pushes the arguments and takes them off again right after the call (`add sp, N`, or `pop cx` for one word, two
// for two), so the instruction after a call says how many words that call passed. A function's description then states that
// many (the most any caller passes), and every call of it is written with them -- the decompiler reading a call's pushes on its
// own misses those pushed before a branch, and writes one far pointer as one argument here and as two words there.
// How many push instructions come right before the instruction at `off`, decoded forwards from `start` (the function's first
// instruction: read backwards, the last byte of `push word ptr [168Ah]` is `push ss`); 0 when the decoding does not reach `off`.
std::size_t lanes_pushes_before(const describe::Code16& code, std::int64_t start, std::int64_t off) {
    std::size_t run = 0;
    std::int64_t at = start;
    while (at < off) {
        const describe::Insn* insn = code.one(at);
        if (insn == nullptr || insn->size <= 0) return 0;
        run = insn->mn == "push" ? run + 1 : 0;
        at += insn->size;
    }
    return at == off ? run : 0;
}

void lanes_dos_arguments(describe::DosDescription& d, const std::set<Va>& library) {
    const analyze::dos_functions::Analysis& a = *d.analysis;
    const ByteView image(d.image);
    const describe::Code16 code(d.image);
    std::map<Va, std::pair<std::size_t, std::size_t>> words;   // the fewest and the most words a call of it removes
    std::map<Va, std::size_t> deferred;   // the most words a call that leaves its words on the stack pushes right before it
    struct Site { Va here, caller, target; std::size_t passed; bool far; };
    std::vector<Site> sites;              // each call that says how many words it passed
    auto cs_of = [&](Va linear) -> std::optional<Va> {
        auto it = a.functions.upper_bound(static_cast<std::uint32_t>(linear));
        if (it == a.functions.begin()) return std::nullopt;
        return static_cast<Va>((--it)->second.cs);
    };
    for (std::size_t off = 0; off + 3 <= image.size() && off < a.bytes.size(); ++off) {
        if (a.bytes[off] != analyze::dos_functions::ByteClass::Code) continue;
        const Va here = d.base + static_cast<Va>(off);
        std::optional<Va> target;
        std::size_t length = 0;
        if (image[off] == 0xE8) {   // call near rel16, in the segment it runs in
            const std::optional<Va> cs = cs_of(here);
            if (!cs) continue;
            const auto rel = static_cast<std::int16_t>(image[off + 1] | (image[off + 2] << 8));
            target = *cs + ((here - *cs + 3 + rel) & 0xFFFF);
            length = 3;
        } else if (image[off] == 0x9A && off + 5 <= image.size()) {   // call far ptr16:16 (the reader has relocated its segment: linear)
            const std::uint32_t o = image[off + 1] | (image[off + 2] << 8);
            const std::uint32_t s = image[off + 3] | (image[off + 4] << 8);
            target = static_cast<Va>(s) * 16 + o;
            length = 5;
        }
        if (!target || !a.functions.contains(static_cast<std::uint32_t>(*target)) || library.contains(*target)) continue;
        const std::size_t next = off + length;
        std::size_t passed = 0;
        if (next + 3 <= image.size() && image[next] == 0x83 && image[next + 1] == 0xC4 && image[next + 2] < 0x80) passed = image[next + 2] / 2;
        else if (next + 4 <= image.size() && image[next] == 0x81 && image[next + 1] == 0xC4) passed = (image[next + 2] | (image[next + 3] << 8)) / 2;
        else if (next < image.size() && image[next] == 0x59) passed = next + 1 < image.size() && image[next + 1] == 0x59 ? 2 : 1;   // pop cx
        // (none removed right after it, but a push right before it: Microsoft C left this call's words for a later `add sp`
        // to remove with the next call's -- the call says nothing of how many it passed)
        if (passed == 0) {
            auto caller = a.functions.upper_bound(static_cast<std::uint32_t>(here));
            const std::size_t pushed =   // (the pushes right before it: its words, when no other call says)
                caller == a.functions.begin() ? 0 : lanes_pushes_before(code, static_cast<std::int64_t>((--caller)->first - d.base), static_cast<std::int64_t>(off));
            if (pushed != 0) {
                deferred[*target] = std::max(deferred[*target], pushed);
                continue;
            }
        }
        const auto [w, first] = words.try_emplace(*target, passed, passed);
        if (!first) w->second = {std::min(w->second.first, passed), std::max(w->second.second, passed)};
        if (passed != 0)
            if (auto caller = a.functions.upper_bound(static_cast<std::uint32_t>(here)); caller != a.functions.begin())
                sites.push_back({here, static_cast<Va>((--caller)->first), *target, passed, length == 5});
    }
    for (const auto& [target, pushed] : deferred) words.try_emplace(target, pushed, pushed);   // (only such calls: what they push)
    for (std::string& line : d.lines) {
        if (!line.starts_with("F\t")) continue;
        const std::vector<std::string_view> f = text::split(line, '\t');
        if ((f.size() != 5 && f.size() != 6) || (f[3] != "0" && f[3] != "-1")) continue;   // (a function whose return removes its arguments says so already)
        const std::optional<std::int64_t> va = text::parse_int<std::int64_t>(f[1], 16);
        const auto w = va ? words.find(*va) : words.end();
        if (w == words.end() || w->second.second == 0) continue;   // (no words: nothing to say -- an empty list is "not known")
        // its callers remove the arguments, so its return removes none (the decompiler states the sizes of such a function only);
        // callers that disagree (an error reporter given a message number and what the message names) pass the words all of
        // them pass and then each its own: `...` (the most any passes, given to all, has the others pass words they never pushed)
        std::vector<std::string> sizes(w->second.first, "2");
        if (w->second.first != w->second.second) sizes.emplace_back("...");
        // (the result: four bytes, when describe_dos found them)
        line = std::format("F\t{}\t{}\t0\t{}\t{}\t{}", f[1], f[2], f[4], f.size() == 6 ? f[5] : std::string_view(), text::join(sizes, ","));
    }
    // a call of a function its callers pass different words (`...`) passes the words it removes: an `O` line for the call, as
    // the Win16 route has one -- the decompiler counting the pushes on its own missed one made before another call (C1's
    // do_define pushed new_body_node's seventh word before read_identifier, and the call came out with six)
    for (const Site& site : sites)
        if (const auto w = words.find(site.target); w != words.end() && w->second.first != w->second.second)
            d.lines.push_back(std::format("O\t{}\t{}\t{}\t__cdecl16{}", hex(site.here), hex(site.caller), site.passed * 2, site.far ? "far" : "near"));
    d.write();
}

// What a real-mode program says of its source files (c_text_dos::Layout): the version string each file left in the data
// segment (`@(#)lex.c:1.9`), at its offset in that segment, and the code segment each function is in.
c_text_dos::Layout lanes_dos_layout(const describe::DosDescription& d) {
    c_text_dos::Layout layout;
    const ByteView image(d.image);
    // the data segment: what the program's own code loads DS with (`mov ax, DGROUP` / `mov ds, ax`, as Microsoft C's start-up
    // code and every far function that needs its data begin), the segment most often loaded so
    std::map<std::uint32_t, std::size_t> loaded;
    for (std::size_t at = 0; at + 5 <= image.size(); ++at)
        if (image[at] == 0xB8 && image[at + 3] == 0x8E && image[at + 4] == 0xD8) ++loaded[image[at + 1] | (image[at + 2] << 8)];
    std::optional<Va> ds;
    std::size_t most = 0;
    for (const auto& [segment, n] : loaded) {
        const Va linear = static_cast<Va>(segment) * 16;
        if (n > most && linear >= d.base && linear < d.base + static_cast<Va>(image.size())) ds = linear, most = n;
    }
    if (!ds && d.program.ds) ds = static_cast<Va>(*d.program.ds) * 16;
    for (const std::uint32_t r : d.program.relocations)   // (each word the relocation table marks holds a segment of the program)
        if (r >= d.base && static_cast<std::size_t>(r - d.base) + 2 <= image.size()) {
            const std::size_t at = static_cast<std::size_t>(r - d.base);
            layout.segments.insert(static_cast<std::uint32_t>(image[at] | (image[at + 1] << 8)));
        }
    if (!ds) return layout;
    if (*ds >= d.base && *ds < d.base + static_cast<Va>(image.size())) {
        const std::size_t from = static_cast<std::size_t>(*ds - d.base);
        layout.data_segment = std::format("0x{:x}", *ds / 16);
        for (const std::string& line : d.lines) {   // (F lines whose sixth field says four bytes: describe_dos's DX:AX results)
            if (!line.starts_with("F\t")) continue;
            const std::vector<std::string_view> f = text::split(line, '\t');
            if (f.size() > 5 && f[5] == "4") layout.long_results.insert(std::string(f[2]));
            if (f.size() > 2) layout.program_functions.insert(std::string(f[2]));
        }
        layout.data.assign(reinterpret_cast<const char*>(image.data() + from), std::min<std::size_t>(0x10000, image.size() - from));
    }
    for (std::size_t at = 0; at + 6 < image.size(); ++at) {
        if (image[at] != '@' || image[at + 1] != '(' || image[at + 2] != '#' || image[at + 3] != ')') continue;
        std::size_t e = at + 4;
        while (e < image.size() && (lanes_file_char(image[e]))) ++e;
        const std::string file(reinterpret_cast<const char*>(image.data() + at + 4), e - at - 4);
        const Va linear = d.base + static_cast<Va>(at);
        if (e < image.size() && image[e] == ':' && file.find('.') != std::string::npos && linear >= *ds && linear - *ds < 0x10000)
            layout.files.emplace_back(static_cast<std::uint32_t>(linear - *ds), file);
        at = e;
    }
    for (const auto& [va, fn] : d.analysis->functions) {
        const auto name = d.names.find(va);
        if (name != d.names.end()) layout.segment_of[name->second] = fn.cs;
    }
    return layout;
}

// ---- a PE module, 32-bit or PowerPC --------------------------------------------------------------------------------------------


// A PE module described to the native program. A PowerPC image says where its bytes sit, which stubs are imports and which runs are
// part of their callers.
describe::PeDescription Decompiler::describe_module(const std::filesystem::path& module, const formats::pe::Image& image, std::span<const Va> starts,
                                                    const std::filesystem::path& outdir) {
    describe::PeDescription description;
    if (image.header().machine != kMachinePowerPc) {
        description = describe::describe32(module, image, starts, outdir, context_.environment->knowledge(), nullptr, fold_pieces_);
        if (image.header().machine == kMachineX86) lanes_x86_frame_helpers(description, context_.environment->pe_library(module), context_.environment->knowledge(), image,
                                                                     context_.environment->knowledge().conventions(module));
        if (image.header().machine == kMachineX86) lanes_show_allocas(description, image, outdir);
        if (image.header().machine == kMachineX86 && env::flag("CB_CPP_BEFORE_1998"))   // (for the compiler of the time, which may make the same code of it again)
            fs::write_text(description.path, fs::read_text(description.path) + "codeorder\n");
        if (const auto keep = env::get("CB_CPP_CHECK_KEEP")) {   // (the description too: each function's convention, as the engine was told it)
            fs::make_dirs(fs::from_text(*keep));
            fs::write_text(fs::from_text(*keep) / "description.txt", fs::read_text(description.path));
        }
    } else {
        describe::PowerPcFacts ppc = context_.environment->powerpc_facts(module);
        std::map<Va, std::string> names;
        for (const Va va : starts)
            if (const auto it = ppc.names.find(va); it != ppc.names.end()) names[va] = it->second;
        ppc.names = std::move(names);
        description = describe::describe32(module, image, starts, outdir, context_.environment->knowledge(), &ppc);
    }
    context_.environment->described(module, description);
    return description;
}

// The native program's own output for a PE module, before it is made compilable: the module described, the program run on it.
c_text::Decompiled Decompiler::raw(const std::filesystem::path& module, std::span<const Va> functions, const std::filesystem::path& outdir) {
    const std::uint16_t machine = formats::pe::Image::open(module).header().machine;
    std::vector<Va> starts(functions.begin(), functions.end());
    if (starts.empty() && machine != kMachineX86)   // (a PowerPC image states its starts)
        starts = lanes_stated_functions(*context_.environment, module, machine);
    c_text::Decompiled out;
    if (machine == kMachineX64) {   // (the runtime library's functions described and named, not decompiled)
        const formats::pe::Image image = formats::pe::Image::open(module);
        const std::map<Va, LibraryFunction> identified = context_.environment->pe_library(module);
        describe::PeDescription d = describe_module(module, image, starts, outdir);
        (void)lanes_x64_library(d, identified);
        std::vector<Va> own;
        for (const Va va : starts)
            if (!identified.contains(va)) own.push_back(va);
        Run r = run(d.path, own, RunOptions{.l2 = true, .write = false});
        out.arena = trees_home();
        out.texts = std::move(r.texts);
        out.order = std::move(r.order);
        out.by_va = std::move(r.by_va);
        out.notes = std::move(r.notes);
        out.numbered = std::move(d.by_number);
        out.renamed = std::move(d.renamed);
        out.placed = std::move(d.placed);
        out.stubs = std::move(d.stubs);
        out.described = d.names;
        return out;
    }
    return raw_x86(module, starts, outdir, false);
}

c_text::Decompiled Decompiler::raw_x86(const std::filesystem::path& module, std::span<const Va> starts, const std::filesystem::path& outdir, bool pack) {
    ModuleRun r = run_module(module, starts, outdir, RunOptions{.l2 = true, .write = false, .pack_trees = pack});
    c_text::Decompiled out;
    out.arena = trees_home();
    out.texts = std::move(r.run.texts);
    out.order = std::move(r.run.order);
    out.by_va = std::move(r.run.by_va);
    out.notes = std::move(r.run.notes);
    out.packed = std::move(r.run.packed);
    out.numbered = std::move(r.numbered);
    out.renamed = std::move(r.renamed);
    out.placed = std::move(r.placed);
    out.stubs = std::move(r.stubs);
    lanes_leave_out(out, allocas::kAlloca);
    return out;
}

namespace {

// How deep the frame of each of a module's 32-bit x86 functions reaches.
std::map<Va, std::uint32_t> lanes_frame_depths(const formats::pe::Image& image, std::span<const Va> starts) {
    std::map<Va, std::uint32_t> out;
    if (image.header().machine != kMachineX86) return out;
    const auto base = static_cast<Va>(image.header().image_base);
    for (const Va start : starts)
        for (const std::uint64_t length : {std::uint64_t{24}, std::uint64_t{8}})   // (the last function of a section may be short)
            if (const auto code = start < base ? std::nullopt : image.read_rva(static_cast<std::uint64_t>(start - base), length)) {
                if (const std::uint32_t depth = c_text::frame_depth(*code); depth != 0) out.emplace(start, depth);
                break;
            }
    return out;
}

// Each `__try` of a module of 32-bit x86 code shown to the decompiler, in its description; the frames, for what is written from it.
std::map<Va, tries::Frame> lanes_show_tries(const describe::PeDescription& description, const formats::pe::Image& image, std::span<const Va> starts,
                                            const std::filesystem::path& outdir) {
    if (image.header().machine != kMachineX86) return {};
    tries::Shown shown = tries::show(image, starts, outdir);
    for (const auto& [va, why] : shown.refused) log::debug(std::format("{}: the __try of {} is left as it is: {}", fs::to_text(description.path), hex(va), why));
    if (shown.frames.empty() || !lanes_say_first(description, shown.lines)) return {};
    return std::move(shown.frames);
}

}  // namespace

c_text::Decompiled Decompiler::raw_with_tries(const std::filesystem::path& module, std::span<const Va> functions, const std::filesystem::path& outdir, bool pack) {
    const formats::pe::Image image = formats::pe::Image::open(module);
    if (image.header().machine != kMachineX86) return raw(module, functions, outdir);
    const std::vector<Va> starts(functions.begin(), functions.end());
    describe::PeDescription description = describe_module(module, image, starts, outdir);
    c_text::Decompiled out;
    out.tries = lanes_show_tries(description, image, starts, outdir);
    out.depths = lanes_frame_depths(image, starts);
    Run r = run(description.path, {}, RunOptions{.l2 = true, .write = false, .pack_trees = pack});
    out.arena = trees_home();
    out.texts = std::move(r.texts);
    out.order = std::move(r.order);
    out.by_va = std::move(r.by_va);
    out.notes = std::move(r.notes);
    out.packed = std::move(r.packed);
    out.numbered = std::move(description.by_number);
    out.renamed = std::move(description.renamed);
    out.placed = std::move(description.placed);
    out.stubs = std::move(description.stubs);
    lanes_leave_out(out, allocas::kAlloca);
    return out;
}

c_text::Decompiled Decompiler::raw_with_catches(const std::filesystem::path& module, const formats::pe::Image& image, std::vector<Va>& starts, const std::filesystem::path& outdir,
                                                catches::Shown& shown) {
    shown = catches::show(image, starts, outdir);
    for (const auto& [va, why] : shown.refused) log::debug(std::format("{}: the catches of {} are left as they are: {}", fs::to_text(module), hex(va), why));
    if (shown.frames.empty()) return raw_x86(module, starts, outdir, false);
    std::erase_if(starts, [&](Va va) { return shown.handlers.contains(va); });
    describe::PeDescription description = describe_module(module, image, starts, outdir);
    if (!lanes_say_first(description, shown.lines)) throw Error(std::format("{}: a description with no bytes", fs::to_text(module)));
    Run r = run(description.path, {}, RunOptions{.l2 = true, .write = false});
    c_text::Decompiled out;
    out.arena = trees_home();
    out.texts = std::move(r.texts);
    out.order = std::move(r.order);
    out.by_va = std::move(r.by_va);
    out.notes = std::move(r.notes);
    out.numbered = std::move(description.by_number);
    out.renamed = std::move(description.renamed);
    out.placed = std::move(description.placed);
    out.stubs = std::move(description.stubs);
    for (const std::string_view made_up : {tries::kKeeps, allocas::kAlloca}) lanes_leave_out(out, made_up);
    return out;
}

Decompiler::ModuleRun Decompiler::run_module(const std::filesystem::path& module, std::span<const Va> starts, const std::filesystem::path& outdir,
                                             const RunOptions& options) {
    const formats::pe::Image image = formats::pe::Image::open(module);
    describe::PeDescription description = describe_module(module, image, starts, outdir);
    ModuleRun out;
    out.run = run(description.path, {}, options);
    out.numbered = std::move(description.by_number);
    out.renamed = std::move(description.renamed);
    out.placed = std::move(description.placed);
    out.stubs = std::move(description.stubs);
    return out;
}

c_text::Compilable32 Decompiler::compilable32(const std::filesystem::path& module, const std::optional<std::vector<Va>>& functions,
                                              const std::optional<std::filesystem::path>& outdir) {
    const std::vector<Va> starts = functions ? *functions : lanes_carved_functions(module);
    const std::filesystem::path folder = outdir ? *outdir : scratch_for({"decompiler", text::lower(fs::to_text(module.filename()))});
    return c_text::compilable32(*this, module, starts, folder);
}

c_text::Compilable32 Decompiler::functions32(const std::filesystem::path& module, std::span<const Va> functions) {
    constexpr std::size_t kKept = 4;
    constexpr std::chrono::minutes kAge{1};
    const std::string key = std::format("{}|{}|{}", fs::to_text(module), std::filesystem::file_size(module), cb::fs::last_write_time(module).time_since_epoch().count());
    std::shared_ptr<const Described> described;
    {
        // (held while a module is described: two threads asking for functions of one module wait for the one description)
        const std::lock_guard<std::mutex> hold(described_lock_);
        const auto now = std::chrono::steady_clock::now();
        std::erase_if(described_, [&](const auto& d) { return now - d->made > kAge; });
        const auto found = std::ranges::find_if(described_, [&](const auto& d) {
            return d->module == key && std::ranges::all_of(functions, [&](Va va) { return d->starts.contains(va); });
        });
        if (found != described_.end()) {
            described = *found;
            std::rotate(described_.begin(), found, found + 1);
        } else {
            const std::vector<Va> carved = lanes_carved_functions(module);
            auto made = std::make_shared<Described>();
            made->module = key;
            made->made = now;
            made->starts.insert(carved.begin(), carved.end());
            made->starts.insert(functions.begin(), functions.end());
            const std::vector<Va> starts(made->starts.begin(), made->starts.end());
            const std::filesystem::path folder = scratch_for({"decompiler_open", base::cache::key({key}), text::lower(fs::to_text(module.filename()))});
            const formats::pe::Image image = formats::pe::Image::open(module);
            made->description = describe_module(module, image, starts, folder);
            made->tries = lanes_show_tries(made->description, image, starts, folder);
            made->depths = lanes_frame_depths(image, starts);
            described = made;
            std::erase_if(described_, [&](const auto& d) { return d->module == key; });
            described_.insert(described_.begin(), std::move(made));
            if (described_.size() > kKept) described_.pop_back();
        }
    }
    Run r = run(described->description.path, functions, RunOptions{.l2 = true, .write = false});
    c_text::Decompiled out;
    out.arena = trees_home();
    out.texts = std::move(r.texts);
    out.order = std::move(r.order);
    out.by_va = std::move(r.by_va);
    out.notes = std::move(r.notes);
    out.numbered = described->description.by_number;
    out.renamed = described->description.renamed;
    out.placed = described->description.placed;
    out.stubs = described->description.stubs;
    out.tries = described->tries;
    out.depths = described->depths;
    lanes_leave_out(out, allocas::kAlloca);
    return c_text::compilable32(*this, module, std::move(out));
}

// ---- a virtual device driver ----------------------------------------------------------------------------------------------------

std::vector<LeMember> Decompiler::decompile_le(const std::filesystem::path& module, const std::optional<std::filesystem::path>& outdir_given) {
    const std::filesystem::path outdir = outdir_given ? *outdir_given : scratch_for({"decompiler_le", text::lower(fs::to_text(module.filename()))});
    std::vector<LeMember> results;
    for (const auto& [name, image] : formats::le::open_modules(module)) {
        auto d = std::make_shared<describe::LeDescription>(
            describe::describe_le(image, name, outdir / text::sanitize_identifier(name), context_.environment->knowledge()));
        const auto line = [](Va va) -> std::pair<std::string, std::string> {
            const std::int64_t object = (va - core16::kLeBase) / core16::kLeStride + 1;
            const std::int64_t offset = (va - core16::kLeBase) % core16::kLeStride;
            const std::string n = "sub_" + std::to_string(object) + "_" + upper_hex(offset, 5);
            return {n, "F\t" + hex(va) + "\t" + n + "\t-1"};
        };
        LeMember member;
        member.member = d->device;
        member.functions = lanes_grow(*this, *d, line, 4);
        member.description = d;
        results.push_back(std::move(member));
    }
    return results;
}

// ---- a DOS program -------------------------------------------------------------------------------------------------------------

DosProgramC Decompiler::decompile_dos(const std::filesystem::path& module, const std::optional<std::filesystem::path>& outdir_given) {
    const std::filesystem::path outdir = outdir_given ? *outdir_given : scratch_for({"decompiler_dos", text::lower(fs::to_text(module.filename()))});
    const formats::dos::Program program = formats::dos::read_program(fs::read_file(module), fs::to_text(module.filename()));
    auto d = std::make_shared<describe::DosDescription>(describe::describe_dos(program, outdir));
    const describe::Code16 code(d->image);
    const auto line = [&](Va va) -> std::pair<std::string, std::string> {
        const describe::Return r = describe::returns(code, va - d->base);
        const std::string n = "sub_" + upper_hex(va - d->base, 5);
        return {n, "F\t" + hex(va) + "\t" + n + "\t-1\t__cdecl16" + std::string(r.kind ? describe::distance_name(*r.kind) : "near")};
    };
    // the compiler's own library is named, not decompiled
    DosLibrary library = lanes_dos_library(*this, *d, context_.settings.checkout);
    lanes_dos_startup(*d, library);
    // (the names given to its functions: an accepted proposal replaces a sub_ placeholder, everywhere the program calls it)
    if (context_.environment != nullptr) {
        for (const auto& [va, name] : context_.environment->program_names(module)) {
            const auto now = d->names.find(va);
            if (now == d->names.end() || !now->second.starts_with("sub_")) continue;
            for (std::string& f_line : d->lines)
                if (f_line.starts_with("F	" + hex(va) + "	")) {
                    std::vector<std::string> f;
                    for (const std::string_view p : text::split(f_line, '	')) f.emplace_back(p);
                    if (f.size() > 2) f[2] = name;
                    f_line = text::join(f, "	");
                }
            now->second = name;
        }
        d->write();
    }
    lanes_dos_arguments(*d, library.skipped);
    std::vector<Va> own;
    for (const auto& [va, fn] : d->analysis->functions)
        if (!library.skipped.contains(va)) own.push_back(va);
    Functions grown = lanes_grow(*this, *d, line, 8, library.skipped.empty() ? std::span<const Va>() : std::span<const Va>(own));
    const symbols::dos_interrupts::ServiceTable& table = symbols::dos_interrupts::ServiceTable::standard();
    DosProgramC result;
    result.functions.order = std::move(grown.order);
    result.functions.by_va = std::move(grown.by_va);
    result.functions.structures = std::move(grown.structures);
    for (const auto& [name, text] : grown.texts) {
        std::vector<symbols::dos_interrupts::Interrupt> calls;
        if (const auto it = d->interrupts.find(name); it != d->interrupts.end())
            for (const analyze::dos_functions::Interrupt& i : it->second)
                calls.push_back({i.number, i.ah ? std::optional<std::uint32_t>(*i.ah) : std::nullopt, i.al ? std::optional<std::uint32_t>(*i.al) : std::nullopt, i.address});
        // (the convention of one that answers in a flag says which: a comment in the C)
        std::string said = table.annotate(text, calls);
        for (const auto& [suffix, flag] : {std::pair<std::string_view, std::string_view>{"_cf", "/* returns the carry flag */\n"}, {"_zf", "/* returns the zero flag */\n"}, {"_ax", "/* its callers test a flag it leaves as well */\n"}})
            for (const std::string_view plain : {"__cdecl16near", "__cdecl16far"}) {
                const std::string whole = std::string(plain) + std::string(suffix);
                const std::size_t at = said.find(whole);
                if (at == std::string::npos) continue;
                const bool heading = said.find('{') > at;
                said = text::replace_all(said, whole, plain);
                if (heading) said = std::string(flag) + said;
            }
        result.functions.texts.insert_or_assign(name, std::move(said));
    }
    result.description = d;
    result.library = library.found;
    result.header = library.header;
    result.library_pointers = library.pointers;
    result.library_at = library.skipped;
    result.library_void = library.nothing;
    for (const Va va : library.skipped)   // (the segments the library's code is in)
        if (const auto fn = d->analysis->functions.find(static_cast<std::uint32_t>(va)); fn != d->analysis->functions.end())
            result.library_segments.insert(fn->second.cs);
    // (a segment that opens with Microsoft's 8087 emulator's signature, "MSEM87", is the floating-point library's -- EMU87's
    // code no signature table names: C1's segment 0 had its 58 functions voted into main1p.c)
    for (const auto& [va, fn] : d->analysis->functions) {
        const std::uint32_t cs = fn.cs;
        if (cs < d->base || static_cast<std::size_t>(cs - d->base) + 6 > d->image.size()) continue;
        const std::size_t at = static_cast<std::size_t>(cs - d->base);
        if (std::string_view(reinterpret_cast<const char*>(d->image.data() + at), 6) == "MSEM87") result.library_segments.insert(cs);
    }
    result.library_double = library.doubles;
    // each structure field's C type, as wide as the decompiler found it (`uint1` for a byte the code tests): the C pass declares
    // the structures again from what the statements reach, and every field it knows nothing of is a word
    for (const auto& [name, s] : result.functions.structures)
        for (const core16::StructField& f : s.fields) {
            static const std::set<std::string> scalars = {"int1", "uint1", "xunknown1", "int2", "uint2", "xunknown2", "int4", "uint4", "xunknown4"};
            const std::string type = scalars.contains(f.type) ? f.type : f.bytes == 1 || f.bytes == 2 || f.bytes == 4 ? "xunknown" + std::to_string(f.bytes) : "";
            if (!type.empty() && f.offset >= 0) result.structure_fields[name][static_cast<std::uint32_t>(f.offset)] = type;
        }
    return result;
}

// ---- any executable as C --------------------------------------------------------------------------------------------------------

// What the steps of Decompiler::as_c make between them: the functions' texts in their order, the header, the counts, and what the last step needs to cut
// the text into files.
struct AsCParts {
    OrderedMap<std::string, std::string> texts;
    std::vector<std::string> order;
    std::string header;
    std::optional<rust_files::Source> rust;   // a program that was written in Rust
    std::map<std::string, std::string> stubs_x64;   // ... its stubs of the system's calls, as assembly
    std::string header_x64;   // a 64-bit C program: what its functions are compiled with, a file of its own
    std::size_t total = 0;
    std::size_t library = 0;
    bool dos = false;   // a real-mode program: its C made compilable as a whole (c_text_dos)
    c_text_dos::Layout dos_layout;   // and its source files, where it names them
    OrderedMap<std::uint64_t, std::string> pe_places;   // a 32-bit x86 module: each function's address (pe_split)
    std::vector<decompiler::Environment::Variable> variables;   // ... its variables and tables one by one
    std::string data;                                   // ... and the definitions of its variables and tables
    std::string cpp_file;                               // an x64 C++ program: the one .cpp file its source is
    std::size_t native_written = 0, native_kept_c = 0, native_kept_raw = 0;
    std::string native_companion;     // ... the functions it holds, and those of them left as stubs
    cpp_files::Layout native_layout;  // ... and where its classes, bodies and globals are
    std::vector<std::string> native_omitted;             // ... and the engine's functions it leaves out, each with its reason
    std::string native_text;                            // ... and its text, when it came through L2 (decompile/cpp_l2)
    std::string stem;                                   // the module's file name in lower case
    bool unchecked = false;                             // a C++ program whose text the compiler did not read this time
};

namespace {

// An x64 program's classes declared and its methods written as their members, the whole a .cpp file: through L2 and the C++17 back end when the
// program is C++ (`as_cpp`), else the class model's own text.
void as_c_x64_classes(AsCParts& p, const formats::pe::Image& image, const symbols::cpp_classes::x64::Classes& classes, bool as_cpp, const Run& r,
                      const describe::PeDescription& d, const std::filesystem::path& checkout, Arena* arena, const std::filesystem::path& check_scratch,
                      base::cache::Cache* cache) {
    auto& texts = p.texts;
    auto& order = p.order;
    auto& header = p.header;
    auto& cpp_file = p.cpp_file;
    auto& native_text = p.native_text;
    auto& native_written = p.native_written;
    auto& native_kept_c = p.native_kept_c;
    auto& native_kept_raw = p.native_kept_raw;
    auto& native_companion = p.native_companion;
    auto& native_layout = p.native_layout;
    auto& native_omitted = p.native_omitted;
    const std::string& stem = p.stem;
    // the class model as L2, written by the C++17 back end's rule set for native C++
    if (as_cpp) {
        std::map<std::string, translate::ir::Node*> trees;
        for (const auto& [n, notes] : r.notes)
            if (notes.l2 != nullptr) trees[n] = notes.l2;
        const std::map<std::string, std::string> std_calls = lanes_std_calls(checkout);
        // every function the description names (the identified library functions among them, by the name the engine writes for them)
        std::map<Va, std::string> all_names = d.names, slots;   // (`slots`: the imports by theirs)
        const std::string described = fs::read_text(d.path);
        for (const std::string_view line : text::lines(described)) {
            if (!line.starts_with("F	") && !line.starts_with("I	")) continue;
            const std::vector<std::string_view> fields = text::split(line, '	');
            if (fields.size() > 2)
                if (const auto va = text::parse_int<std::uint64_t>(fields[1], 16)) (line[0] == 'I' ? slots : all_names)[static_cast<Va>(*va)] = std::string(fields[2]);
        }
        std::map<std::string, std::string> c_texts;   // (the decompiler's C of each, kept with it)
        for (const std::string& n : order)
            if (const std::string* t = texts.find(n)) c_texts.emplace(n, *t);
        const cpp_l2::Recovered l2 = cpp_l2::recover({&classes, nullptr, &image, &all_names, &r.by_va, &trees, &std_calls, arena, stem, &c_texts, true, true, nullptr, &slots});
        if (l2.unit != nullptr) {
            {
                NativeText made = lanes_native_text(l2.unit, false, check_scratch, cache);
                p.unchecked = made.unchecked;
                native_text = std::move(made.text);
                native_written = made.functions;
                native_kept_c = made.kept_as_c;
                native_kept_raw = made.kept_raw;
                native_companion = std::move(made.c_text);
                native_layout = std::move(made.layout);
                native_omitted = lanes_omitted(l2.stats, order, {});
            }
            cpp_file = stem.substr(0, stem.rfind('.')) + ".cpp";
        }
    }
    if (native_text.empty()) {
        std::vector<core16::StructNote> structs;
        for (const auto& [n, notes] : r.notes) structs.insert(structs.end(), notes.structs.begin(), notes.structs.end());
        const cpp_text_x64::Recovered cpp = cpp_text_x64::recover({&classes, &d.names, &r.by_va, &texts, structs});
        if (!cpp.methods.empty()) {
            for (const auto& [n, t] : cpp.texts) texts.insert_or_assign(n, t);
            header += (header.empty() ? "" : "\n\n") + std::format("/* {} classes from the run-time type information, {} methods */\n", cpp.classes,
                                                                    cpp.methods.size()) + cpp.declarations;
            cpp_file = stem.substr(0, stem.rfind('.')) + ".cpp";
        }
    }
}

}  // namespace

// The functions of a 16-bit Windows module, its imports by number named from the exporting module's own tables.
void Decompiler::as_c_ne(AsCParts& p, const std::filesystem::path& module) {
    auto& texts = p.texts;
    auto& order = p.order;
    auto& total = p.total;
    c_text::Decompiled16 r = decompile16(module, std::nullopt, 4, false);
    texts = std::move(r.texts);
    order = std::move(r.order);
    total = r.description->names.size();
    // imports by number by their real names (KERNEL_19 -> GlobalUnlock), from the exporting module's own tables, where the name is free:
    // as the source form writes them (source/module_writer)
    std::set<std::string> used;
    for (const auto& [va, name] : r.description->names) used.insert(name);
    const std::map<std::string, std::string> real = symbols::ordinals::writable_names(r.description->import_names, used);
    for (auto& [name, body] : texts) body = text::replace_identifiers(body, real);
}

// A 32-bit C++ program (the classes its run-time type information names): its class model as L2, written by the C++17 back end. False when the
// program is not one this writes (nothing is changed then).
bool Decompiler::as_c_x86_cpp(AsCParts& p, const std::filesystem::path& module, const formats::pe::Image& image) {
    auto& order = p.order;
    auto& total = p.total;
    auto& cpp_file = p.cpp_file;
    auto& native_text = p.native_text;
    auto& native_written = p.native_written;
    auto& native_kept_c = p.native_kept_c;
    auto& native_kept_raw = p.native_kept_raw;
    auto& native_companion = p.native_companion;
    auto& native_layout = p.native_layout;
    auto& native_omitted = p.native_omitted;
    const std::string& stem = p.stem;
    if (env::flag("CB_CPP_TEXT")) return false;
    symbols::cpp_classes::x86::Classes classes = symbols::cpp_classes::x86::find_classes(image);
    symbols::cpp_classes::x86::add_mfc_classes(image, classes);
    // (a program that uses the C++ library's string and vector: their members are identified by signature, from the compiler's own code)
    const std::map<Va, LibraryFunction> identified = context_.environment->pe_library(module);
    bool uses_std = false;
    for (const auto& [va, what] : identified)
        if (what.name.starts_with("?") && what.name.find("@std@@") != std::string::npos && (what.name.find("basic_string") != std::string::npos || what.name.find("?$vector") != std::string::npos)) uses_std = true;
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "6") std::fprintf(stderr, "lanes: x86 %zu identified, uses_std %d, %zu classes\n", identified.size(), uses_std ? 1 : 0, classes.classes.size());
    if (!cpp_program::written_in_cpp(image)) return false;
    std::vector<Va> carved = lanes_carved_functions(module);
    {   // (the functions the classes' tables hold are in the program whether or not the carve reaches them)
        std::set<Va> have(carved.begin(), carved.end());
        for (const auto& [key, cls] : classes.classes)
            for (const auto& t : cls.vtables)
                for (const std::uint32_t slot : t.slots)
                    if (have.insert(static_cast<Va>(slot)).second) carved.push_back(static_cast<Va>(slot));
        for (const auto& e : symbols::cpp_eh::x86::find(image).functions)   // (and the code of the catches: funclets of the functions with try blocks)
            for (const auto& t : e.tries)
                for (const auto& h : t.handlers)
                    if (have.insert(static_cast<Va>(h.handler)).second) carved.push_back(static_cast<Va>(h.handler));
        for (const auto& [piece, destructor] : symbols::cpp_eh::x86::destructors(image))
            if (have.insert(static_cast<Va>(destructor)).second) carved.push_back(static_cast<Va>(destructor));
        std::sort(carved.begin(), carved.end());
    }
    struct Folded {   // (for this description alone, however it ends)
        bool& on;
        explicit Folded(bool& flag) : on(flag) { on = true; }
        ~Folded() { on = false; }
    };
    std::optional<Folded> folded(std::in_place, fold_pieces_);
    catches::Shown caught;
    c_text::Decompiled raw_out = raw_with_catches(module, image, carved, scratch_for({"decompiler", stem}), caught);
    folded.reset();
    std::map<std::string, translate::ir::Node*> trees;
    for (const auto& [n, notes] : raw_out.notes)
        if (notes.l2 != nullptr) trees[n] = notes.l2;
    const std::map<std::string, std::string> std_calls = lanes_std_calls(context_.settings.checkout);
    std::map<std::string, std::string> c_texts;   // (the decompiler's C of each, kept with it)
    for (const std::string& n : raw_out.order)
        if (std::string* t = raw_out.texts.find(n)) c_texts.emplace(n, std::move(*t));
    raw_out.texts.clear();
    // The identified functions a call of which std_calls.txt says how to write are called by name, not written. If the program's own code reaches a
    // function of the library that is not among them, the library's code stays in the program as it was decompiled.
    std::vector<std::string> by_name_erased;   // (the library's functions an attempt leaves to be called by name)
    // The C runtime the compiler's own libraries carried into the program (the Universal CRT, vcruntime, the start-up code) is not the program's source:
    // an identified function of it is named as the library names it and called by name, not decompiled. (The helpers whose convention is the compiler's own,
    // _allmul and the like, stay: their bodies are written and behave as they did.)
    std::set<Va> library_c;
    for (const auto& [va, what] : identified) {
        static const std::set<std::string> compiler_helpers = {"_allmul", "_alldiv", "_allrem", "_allshl", "_allshr", "_aullrem", "_aulldiv", "_aullshr", "_alldvrm", "_aulldvrm", "_chkstk", "_alloca_probe", "_ftol2", "_ftol2_sse", "_ftol", "_CIpow", "_CIsqrt", "_CIsin", "_CIcos", "_CIexp", "_CIlog", "_CIatan", "_CIatan2", "_CIfmod"};
        // (": C runtime" the older libraries, " C runtime (" those learned by name and version, "Visual C++ 2005 (8.0) C runtime (LIBCMT.LIB)")
        const bool family = what.library.starts_with("Universal CRT") || what.library.starts_with("Visual C++ 14") || what.library.find(": C runtime") != std::string::npos ||
                            what.library.find(" C runtime (") != std::string::npos;
        if (!family || what.library.find("C++ library") != std::string::npos || what.name.empty() || what.name[0] == '?' || compiler_helpers.contains(what.name) || what.name.find("@std@@") != std::string::npos) continue;
        library_c.insert(va);
        if (const auto at = raw_out.by_va.find(va + 2); at != raw_out.by_va.end())   // (`mov edi, edi` before the frame: the carve starts a second function there)
            if (const auto code = image.read_rva(static_cast<std::uint64_t>(va) - image.header().image_base, 2); code && (*code)[0] == 0x8B && (*code)[1] == 0xFF) library_c.insert(va + 2);
    }
    std::map<Va, std::string> identified_names;
    for (const auto& [va, what] : identified) identified_names[va] = what.name;
    std::map<Va, std::string> slots;   // the imports by their slots, as the description names them
    for (const formats::pe::Import& i : image.imports()) {
        std::string name = text::sanitize_identifier(i.name);
        if (i.name.empty() || i.name[0] == '#') {
            const std::string library = text::upper(i.dll.substr(0, i.dll.rfind('.')));
            const std::int64_t number = i.name.empty() ? 0 : text::parse_int<std::int64_t>(std::string_view(i.name).substr(1)).value_or(0);
            const auto known = std::ranges::find_if(raw_out.numbered, [&](const auto& n) { return n.second.module == library && n.second.number == number; });
            if (known == raw_out.numbered.end()) continue;
            name = known->first;
        }
        slots.try_emplace(static_cast<Va>(i.slot_va), std::move(name));
    }
    const auto attempt = [&](bool by_name, bool c_library) {
        by_name_erased.clear();
        std::map<std::string, translate::ir::Node*> kept = trees;
        std::map<Va, std::string> names = raw_out.by_va;
        if (by_name)
            for (const auto& [va, what] : identified)
                if (what.name.find("@std@@") != std::string::npos) {
                    if (const auto at = raw_out.by_va.find(va); at != raw_out.by_va.end()) kept.erase(at->second), by_name_erased.push_back(at->second);
                    names[va] = text::sanitize_identifier(what.name);
                }
        if (c_library)
            for (const Va va : library_c)
                if (const auto at = raw_out.by_va.find(va); at != raw_out.by_va.end()) {
                    kept.erase(at->second);
                    by_name_erased.push_back(at->second);
                    const auto named = identified.find(va);
                    names[va] = text::sanitize_identifier(named != identified.end() ? named->second.name : identified.at(va - 2).name);
                }
        return cpp_l2::recover({nullptr, &classes, &image, &names, &raw_out.by_va, &kept, by_name ? &std_calls : nullptr, arena_.get(), stem, &c_texts, true, !by_name, &context_.environment->knowledge(), &slots, &identified_names, &caught});
    };
    cpp_l2::Recovered l2 = attempt(uses_std, !library_c.empty());
    if (uses_std && l2.stats.std_unwritten > 0) {
        uses_std = false;
        l2 = attempt(false, !library_c.empty());
    }
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "6") std::fprintf(stderr, "lanes: x86 unit %d methods %zu std_calls %zu unwritten %zu\n", l2.unit != nullptr ? 1 : 0, static_cast<std::size_t>(l2.stats.methods), static_cast<std::size_t>(l2.stats.std_calls), static_cast<std::size_t>(l2.stats.std_unwritten));
    if (l2.unit == nullptr) return false;
    c_texts.clear();   // (the unit has its own)
    raw_out.notes.clear();
    {
        NativeText made = lanes_native_text(l2.unit, true, scratch_for({"decompiler", stem, "cpp_check"}), context_.cache);
        p.unchecked = made.unchecked;
        native_text = std::move(made.text);
        native_written = made.functions;
        native_kept_c = made.kept_as_c;
        native_kept_raw = made.kept_raw;
        native_companion = std::move(made.c_text);
        native_layout = std::move(made.layout);
        native_omitted = lanes_omitted(l2.stats, raw_out.order, by_name_erased);
        order = raw_out.order;
    }
    cpp_file = stem.substr(0, stem.rfind('.')) + ".cpp";
    total = raw_out.by_va.size();
    return true;
}

// A 32-bit program that is not C++: compilable as a whole, then cut into the source files where every function has its place.
void Decompiler::as_c_x86(AsCParts& p, const std::filesystem::path& module) {
    auto& texts = p.texts;
    auto& order = p.order;
    auto& header = p.header;
    auto& total = p.total;
    auto& pe_places = p.pe_places;
    const std::string& stem = p.stem;
    // (on a computer with little memory the trees are packed: its C is all that is wanted here, not the documents a build reads)
    c_text::Compilable32 m = parallel::little_memory()
                                 ? c_text::compilable32(*this, module, raw_with_tries(module, lanes_carved_functions(module), scratch_for({"decompiler", text::lower(fs::to_text(module.filename()))}), true))
                                 : compilable32(module);
    // (one module: the functions named in the order, then those of the texts it has no place for)
    OrderedMap<std::uint64_t, std::string> placed;
    for (const auto& [va, name] : m.by_va) placed.insert_or_assign(static_cast<std::uint64_t>(va), name);
    const translate::l2::Made made = translate::l2::Made::of(stem, m.preamble, m.texts, m.order, placed);
    texts = made.texts();
    order = made.order();
    header = made.header();
    total = made.by_va().size();
    pe_places = made.by_va();
    context_.environment->finish(module, {texts, order, header, pe_places, p.data, p.variables});
}

// The functions a C++ program's code calls that no unwind table or table of the classes started (a constructor that stores one table and returns
// has no unwind data): described and decompiled too, and added to `r`.
void Decompiler::as_c_x64_called(const std::filesystem::path& module, const formats::pe::Image& image, const std::vector<Va>& starts,
                                 const std::map<Va, LibraryFunction>& identified, const std::string& stem, describe::PeDescription& d, Run& r) {
    // functions the code calls that no unwind table or table of the classes started (a constructor that stores one table and returns has
    // no unwind data): described and decompiled too
    std::set<Va> known(starts.begin(), starts.end());
    std::vector<Va> extra;
    for (const auto& [n, notes] : r.notes) {
        if (notes.l2 == nullptr) continue;
        for (const translate::ir::Node* x : translate::ir::walk(notes.l2)) {
            const auto* call = translate::ir::get<translate::ir::Call>(x);
            const auto* nm = call != nullptr ? translate::ir::get<translate::ir::Name>(call->target) : nullptr;
            if (nm == nullptr || !nm->sym || !nm->sym->name.starts_with("func_0x")) continue;
            const auto va = text::parse_int<std::uint64_t>(std::string_view(nm->sym->name).substr(7), 16);
            if (va && !known.contains(static_cast<Va>(*va)) && !d.names.contains(static_cast<Va>(*va)) && !identified.contains(static_cast<Va>(*va))) {
                known.insert(static_cast<Va>(*va));
                extra.push_back(static_cast<Va>(*va));
            }
        }
    }
    if (!extra.empty()) {
        std::vector<Va> all = starts;
        all.insert(all.end(), extra.begin(), extra.end());
        std::sort(all.begin(), all.end());
        d = describe_module(module, image, all, scratch_for({"decompiler", stem}));
        (void)lanes_x64_library(d, identified);   // (the library's functions are named again in the new description)
        Run more = run(d.path, extra, RunOptions{.l2 = true, .write = false});
        for (const std::string& n : more.order) {
            if (const std::string* t = more.texts.find(n)) r.texts.insert_or_assign(n, *t);
            r.order.push_back(n);
        }
        for (auto& [va, n] : more.by_va) r.by_va[va] = n;
        for (auto& [n, notes] : more.notes) r.notes[n] = std::move(notes);
    }
}

// An x64 module: its functions described, decompiled, and for a C++ program written as the classes' members.
void Decompiler::as_c_x64(AsCParts& p, const std::filesystem::path& module, const formats::pe::Image& image) {
    auto& texts = p.texts;
    auto& order = p.order;
    auto& header = p.header;
    auto& total = p.total;
    auto& library = p.library;
    const std::string& stem = p.stem;
    std::vector<Va> starts = lanes_x64_functions(image);
    const std::map<Va, LibraryFunction> identified = context_.environment->pe_library(module);
    {   // (a function of the library that keeps no frame has no unwind entry: the signatures found it by the call that names it, and it is described, named)
        std::set<Va> have(starts.begin(), starts.end());
        for (const auto& [va, what] : identified)
            if (have.insert(va).second) starts.push_back(va);
        std::sort(starts.begin(), starts.end());
    }
    describe::PeDescription d = describe_module(module, image, starts, scratch_for({"decompiler", stem}));
    header = lanes_x64_library(d, identified);
    std::vector<Va> own;
    for (const Va va : starts)
        if (!identified.contains(va)) own.push_back(va);
    // a C++ program (the classes its run-time type information names): the functions' L2 is asked for, for the class model
    const symbols::cpp_classes::x64::Classes classes = symbols::cpp_classes::x64::find_classes(image);
    // (a program written in C++ -- its run-time type information, its imports of the C++ runtime, a decorated name -- comes back as C++ whatever it holds)
    // (a program written in Rust: its code names the places in its source it can panic at. It may hold the C++ runtime's classes, or a library's, all the same)
    const translate::rust_crate::Write write_rust = context_.environment->rust_writer();
    std::vector<formats::rust_places::Place> places = write_rust ? formats::rust_places::find(image) : std::vector<formats::rust_places::Place>();
    if (!places.empty()) {
        const formats::language::Verdict verdict = formats::language::detect(module);
        if (verdict.primary() == nullptr || verdict.primary()->language != "rust") places.clear();
    }
    const bool as_cpp = places.empty() && cpp_program::written_in_cpp(image) && !env::flag("CB_CPP_TEXT");
    Run r = as_cpp || !places.empty() ? run(d.path, own, RunOptions{.l2 = true, .write = false}) : run(d.path, own);
    if (as_cpp) as_c_x64_called(module, image, starts, identified, stem, d, r);
    texts = std::move(r.texts);
    order = std::move(r.order);
    total = starts.size();
    library = identified.size();
    if (!places.empty()) {
        std::map<std::string, std::uint64_t> addresses;
        for (const auto& [va, n] : r.by_va) addresses.emplace(n, static_cast<std::uint64_t>(va));
        std::map<std::string, const translate::ir::Node*> trees;
        for (const auto& [n, notes] : r.notes)
            if (notes.l2 != nullptr) trees.emplace(n, notes.l2);
        p.rust = rust_files::source({&image, &places, &order, &addresses, &trees, &texts, arena_.get(), write_rust, stem.substr(0, stem.rfind('.'))});
        return;
    }
    // a C++ program: its classes declared, its methods written as their members, the whole a .cpp file
    for (const auto& [va, n] : r.by_va)
        if (const auto code = image.read_rva(va - image.header().image_base, 11))
            if (std::string stub = c_text::system_call_procedure(n, *code); !stub.empty()) p.stubs_x64.emplace(n, std::move(stub));
    if (as_cpp || !classes.classes.empty()) {
        as_c_x64_classes(p, image, classes, as_cpp, r, d, context_.settings.checkout, arena_.get(), scratch_for({"decompiler", stem, "cpp_check"}), context_.cache);
        return;
    }
    c_text::SourceX64 source = c_text::source_x64(c_text::compilable_x64(*this, module, scratch_for({"decompiler", stem})), texts, order);
    for (const std::string& n : source.left)
        source.texts.insert_or_assign(n, "#if 0   /* not C a compiler takes: as the decompiler left it */\n" + std::string(text::trim(source.texts.at(n))) + "\n#endif");
    texts = std::move(source.texts);
    order = std::move(source.order);
    p.header_x64 = std::move(source.header);
}

// A PowerPC image, as the decompiler gives it.
void Decompiler::as_c_ppc(AsCParts& p, const std::filesystem::path& module, const formats::pe::Image& image) {
    auto& texts = p.texts;
    auto& order = p.order;
    auto& total = p.total;
    const std::string& stem = p.stem;
    const std::uint16_t machine = image.header().machine;
    const std::vector<Va> starts = lanes_stated_functions(*context_.environment, module, machine);
    Run r = run_module(module, starts, scratch_for({"decompiler", stem})).run;
    texts = std::move(r.texts);
    order = std::move(r.order);
    total = starts.size();
}

// A NES cartridge: the 6502, as the decompiler gives it.
void Decompiler::as_c_nes(AsCParts& p, const std::filesystem::path& module) {
    auto& texts = p.texts;
    auto& order = p.order;
    auto& total = p.total;
    const std::string& stem = p.stem;
    const formats::nes::Rom rom = formats::nes::read(module);
    const std::vector<std::uint32_t> starts = rom.functions(lanes_decoder_6502());
    const describe::NesDescription description = describe::describe_nes(rom, starts, scratch_for({"decompiler_nes", stem}));
    Run r = run(description.path);
    texts = std::move(r.texts);
    order = std::move(r.order);
    total = description.names.size();
}

// A linear executable (a virtual device driver): each member's functions, named by the member.
void Decompiler::as_c_le(AsCParts& p, const std::filesystem::path& module) {
    auto& texts = p.texts;
    auto& order = p.order;
    auto& total = p.total;
    for (const LeMember& member : decompile_le(module, std::nullopt)) {
        total += member.description->names.size();
        for (const std::string& n : member.functions.order) {
            const std::string key = member.member + "." + n;
            texts.insert_or_assign(key, "/* driver " + member.member + " */\n" + member.functions.texts.at(n));
            order.push_back(key);
        }
    }
}

// A DOS program (or several one after another): its C, to be made compilable as a whole.
void Decompiler::as_c_dos(AsCParts& p, const std::filesystem::path& module) {
    auto& texts = p.texts;
    auto& order = p.order;
    auto& header = p.header;
    auto& total = p.total;
    auto& library = p.library;
    auto& dos = p.dos;
    auto& dos_layout = p.dos_layout;
    const std::string& stem = p.stem;
    const Bytes data = fs::read_file(module);
    const auto parts = formats::dos::chain(data);
    dos = true;
    if (parts.empty()) {
        DosProgramC r = decompile_dos(module, std::nullopt);
        dos_layout = lanes_dos_layout(*r.description);
        dos_layout.library_pointers = r.library_pointers;
        dos_layout.library_void = r.library_void;
        dos_layout.library_double = r.library_double;
        dos_layout.runtime_segments = r.library_segments;
        for (const LibraryFunction& f : r.library) dos_layout.program_functions.erase(f.name);   // (declared by its header)
        dos_layout.base = static_cast<std::uint32_t>(r.description->base);
        dos_layout.structure_fields = r.structure_fields;
        texts = std::move(r.functions.texts);
        order = std::move(r.functions.order);
        total = r.description->names.size();
        {   // (one that was described and never came back, nor was the library's)
            for (const auto& [va, name] : r.description->names)
                if (!r.functions.by_va.contains(va) && !r.library_at.contains(va)) {
                    const std::scoped_lock hold(not_made_lock_);
                    not_made_.try_emplace(va, NotMade{name, "the decompiler gave nothing for it"});
                }
        }
        header = std::move(r.header);
        library = r.library.size();
    } else {   // programs one after another: each its own
        std::size_t k = 1;
        for (const auto& [at, size] : parts) {
            const std::string part_name = stem + ".part" + std::to_string(k);
            const std::filesystem::path part = scratch_for({"decompiler_dos", part_name, part_name + ".exe"});
            fs::make_dirs(part.parent_path());
            fs::write_file(part, ByteView(data).subspan(static_cast<std::size_t>(at), static_cast<std::size_t>(size)));
            DosProgramC r = decompile_dos(part, std::nullopt);
            total += r.description->names.size();
            for (const std::string& n : r.functions.order) {
                const std::string key = "part" + std::to_string(k) + "." + n;
                texts.insert_or_assign(key, "/* part " + std::to_string(k) + " of " + std::to_string(parts.size()) + ": offset " +
                                                upper_hex(static_cast<std::int64_t>(at), 1) + "h, " + std::to_string(size) + " bytes */\n" +
                                                r.functions.texts.at(n));
                order.push_back(key);
            }
            ++k;
        }
    }
}

// Where a 64-bit C program's header goes in its text.
constexpr std::string_view kIncludeX64 = "/* its types, helpers and declarations */";

// The text of the one .c file from the steps' functions, and the files a program's source comes as.
namespace {

// What a program's files of assembly are, for whoever cuts them out of its listing; and its data without what they define.
void lanes_assembly_apart(AssemblyApart& out, const pe_split::Split& split, std::span<const pe_split::Module> by_hand, const OrderedMap<std::uint64_t, std::string>& places, AsCParts& p) {
    for (const pe_split::Unit& unit : split.units) {
        if (unit.tier != pe_split::Tier::Assembly) continue;
        AssemblyApart::File& file = out.files.emplace_back(AssemblyApart::File{unit.file, {}});
        for (const pe_split::Module& m : by_hand)   // (one file may be listed more than once: a piece of it each time)
            if (const std::string name = text::lower(m.name); name == unit.file || name.ends_with("\\" + unit.file) || name.ends_with("/" + unit.file))
                for (const auto& [at, size] : m.code) file.spans.emplace_back(static_cast<Va>(at), size);
    }
    if (out.files.empty()) return;
    for (const auto& [at, name] : places) out.functions.emplace(static_cast<Va>(at), name);
    p.data.clear();
    for (const auto& v : p.variables) {
        out.variables.emplace_back(v.address, v.size, v.name);
        const bool theirs = std::ranges::any_of(out.files, [&](const auto& f) {
            return std::ranges::any_of(f.spans, [&](const auto& s) { return v.address >= s.first && v.address - s.first < static_cast<Va>(s.second); });
        });
        if (!theirs) p.data += v.definition;
    }
}

}  // namespace

AsC Decompiler::as_c_finish(AsCParts& p, const std::filesystem::path& module) {
    if (p.unchecked) cut_short_ = true;
    auto& texts = p.texts;
    auto& order = p.order;
    auto& header = p.header;
    auto& dos_layout = p.dos_layout;
    auto& pe_places = p.pe_places;
    const std::string& stem = p.stem;
    const bool dos = p.dos;
    const std::string& cpp_file = p.cpp_file;
    const std::string& native_companion = p.native_companion;
    if (p.rust) return {std::move(p.rust->text), std::move(p.rust->files), order.size(), p.total, p.library, p.rust->written, std::move(p.rust->left)};
    std::string text = std::move(p.native_text);   // (a C++ program's, whole; else the functions' one after the other)
    if (text.empty()) {
        text = "/* " + fs::to_text(module.filename()) + " -- decompiled by CodeBreaker; not built, not judged. */\n\n";
        if (!header.empty()) text += header + "\n\n";
        if (!p.header_x64.empty()) text += std::string(kIncludeX64) + "\n\n";
        bool first = true;
        for (const std::string& n : order) {
            const std::string* body = texts.find(n);
            if (body == nullptr) continue;
            if (!first) text += "\n\n";
            first = false;
            text += text::trim(*body);
        }
        text += "\n";
        if (!p.data.empty()) text += "\n/* ---- variables and tables ---- */\n\n" + p.data;
    }
    std::vector<std::pair<std::string, std::string>> files, class_files;
    AssemblyApart apart;
    const auto calls_file = [](const std::string& base, std::string_view source, const std::string& stubs) {
        return std::pair<std::string, std::string>(base + "_calls.asm", std::format("; {}_calls.asm -- the calls of the system {} makes (ml64 /c)\n\n_TEXT SEGMENT\n{}\n_TEXT ENDS\nEND\n", base, source, stubs));
    };
    if (!cpp_file.empty()) {
        // (the stubs of the system's calls were written in assembly: they are again, and the C++ calls them)
        std::string stubs;
        for (const auto& [name, stub] : p.stubs_x64) {
            const std::regex heading("\n(?:extern \"C\" )?[\\w:]+ " + name + R"(\([^()\n]*\) \{\n)");
            std::smatch m;
            if (!std::regex_search(text, m, heading)) continue;
            const auto from = static_cast<std::size_t>(m.position()) + 1;
            const std::size_t end = text.find("\n}\n", from);
            if (end == std::string::npos) continue;
            text.erase(from, end + 3 - from + (text.compare(end + 3, 1, "\n") == 0 ? 1 : 0));
            stubs += "\n" + stub;
        }
        files.emplace_back(cpp_file, text);
        if (!native_companion.empty()) files.emplace_back(cpp_file.substr(0, cpp_file.rfind('.')) + "_c.c", native_companion);
        if (!stubs.empty()) files.push_back(calls_file(cpp_file.substr(0, cpp_file.rfind('.')), cpp_file, stubs));
        class_files = cpp_files::by_class(text, p.native_layout, cpp_file.substr(0, cpp_file.rfind('.')));
    } else if (!p.header_x64.empty()) {   // (the one text holds the header; as files it is beside the functions)
        const std::string base = stem.substr(0, stem.rfind('.'));
        const std::size_t at = text.find(kIncludeX64);
        // (the stubs of the system's calls were written in assembly: as files they are again, and the C calls them)
        std::string source = text, stubs;
        for (const std::string& n : order) {
            const std::string* body = texts.find(n);
            if (body == nullptr) continue;
            const auto stub = p.stubs_x64.find(n);
            if (stub == p.stubs_x64.end()) continue;
            const std::string_view written = text::trim(*body);
            const std::size_t where = source.find(written);
            if (where == std::string::npos) continue;
            source.erase(where, written.size() + (source.compare(where + written.size(), 2, "\n\n") == 0 ? 2 : 0));
            stubs += "\n" + stub->second;
        }
        if (!stubs.empty())
            files.push_back(calls_file(base, base + ".c", stubs));
        files.emplace(files.begin(), base + ".c", source.replace(at, kIncludeX64.size(), "#include \"" + base + ".h\""));
        files.emplace_back(base + ".h", "/* " + base + ".h -- the types, helpers and declarations of " + base + ".c */\n\n" + std::string(text::trim(p.header_x64)) + "\n");
        text.replace(at, kIncludeX64.size(), text::trim(p.header_x64));
    } else if (dos) {
        dos_layout.stem = stem.substr(0, stem.rfind('.'));
        c_text_dos::Result r = c_text_dos::compilable(text, c_text::header16(), dos_layout);
        text = std::move(r.text);
        files = std::move(r.files);
    } else if (!pe_places.empty()) {   // a 32-bit program as its source files, where every function has its place
        const std::set<std::string> functions_named(order.begin(), order.end());
        const auto written = static_cast<std::size_t>(std::ranges::count_if(functions_named, [&](const std::string& n) { return texts.find(n) != nullptr; }));
        std::set<std::string> placed;   // (one name at two addresses -- SHELL32's two copies of __alloca_probe -- is one function to C: written at the first)
        std::vector<std::tuple<pe_split::Va, std::string, std::string>> named;
        for (const auto& [va, name] : pe_places)
            if (std::string* body = texts.find(name); body != nullptr && placed.insert(name).second)
                named.emplace_back(static_cast<pe_split::Va>(va), name, std::move(*body));
        if (named.size() == written) {
            const formats::pe_functions::PeCarve carve = formats::pe_functions::PeCarve::open(module);
            const std::vector<pe_split::Function> functions = pe_split::functions_of(carve, named);
            const std::string base = stem.substr(0, stem.rfind('.'));
            std::set<pe_split::Va> runtime;
            for (const Va va : context_.environment->runtime_functions(module))   // (what the program exports is its own, whatever it reads like: VSBMP's VwStreamSeek)
                if (!carve.exports().contains(static_cast<formats::pe_functions::Va>(va))) runtime.insert(static_cast<pe_split::Va>(va));
            std::vector<pe_split::Module> objects = pe_split::codeview_modules(carve.image());
            if (objects.empty()) {   // (not in the program itself: in a symbol file of its own)
                for (auto& [object, spans] : context_.environment->linked_objects(module)) {
                    pe_split::Module made{std::move(object), {}};
                    for (const auto& [at, size] : spans) made.code.emplace_back(static_cast<pe_split::Va>(at), size);
                    objects.push_back(std::move(made));
                }
            }
            std::vector<pe_split::Module> by_hand;
            if (!assembly_apart_.empty())
                for (auto& [file, spans] : context_.environment->assembly_files(module)) {
                    if (!assembly_apart_.contains(text::lower(file.substr(file.find_last_of("\\/") + 1)))) continue;
                    pe_split::Module& made = by_hand.emplace_back(pe_split::Module{std::move(file), {}});
                    for (const auto& [at, size] : spans) made.code.emplace_back(static_cast<pe_split::Va>(at), size);
                }
            const pe_split::Split split = pe_split::plan(functions, objects, runtime, base, by_hand);
            lanes_assembly_apart(apart, split, by_hand, pe_places, p);
            files = pe_split::source_files(base, "/* " + fs::to_text(module.filename()) + " -- decompiled by CodeBreaker; not built, not judged. */\n\n" + header + "\n", split, functions);
            if (!p.data.empty()) {
                files.emplace(files.end() - 1, base + "_data.c", std::format("/* {0}_data.c -- the program's variables and tables, in its order */\n\n#include \"{0}.h\"\n\n{1}", base, p.data));
                files.back().second += std::format("{:<10}  {}\n", "data", base + "_data.c");
            }
        }
    }
    if (const std::scoped_lock hold(not_made_lock_); !not_made_.empty()) {
        std::string missing = std::format("{} without C:\n", not_made_.size() == 1 ? "1 function" : std::to_string(not_made_.size()) + " functions");
        for (const auto& [va, f] : not_made_) missing += std::format("     {}  {}\n", f.name, f.why.empty() ? "no reason was given" : f.why);
        text += "\n/* " + missing + "*/\n";
        if (!files.empty() && files.back().first.ends_with(".txt")) files.back().second += "\n" + missing;   // (several files: in the list of them)
    }
    return {std::move(text), std::move(files), order.size(), p.total, p.library, p.native_written, std::move(p.native_omitted), p.native_kept_c, p.native_kept_raw, std::move(class_files), std::move(apart)};
}

// Any executable as C: the text, the functions decompiled, the functions found. UnsupportedError for a file that is not an
// executable this can read.
AsC Decompiler::make_c(const std::filesystem::path& module) {
    AsCParts parts;
    {
        const std::scoped_lock hold(not_made_lock_);
        not_made_.clear();
    }
    parts.stem = text::lower(fs::to_text(module.filename()));
    const bool nes = formats::nes::probe(module);
    std::optional<formats::detect::Lane> kind;
    if (!nes) kind = formats::detect::kind(module);
    using formats::detect::Lane;
    if (kind == Lane::Ne) {
        as_c_ne(parts, module);
    } else if (kind == Lane::Pe) {
        const formats::pe::Image image = formats::pe::Image::open(module);   // (opened once, for every step)
        const std::uint16_t machine = image.header().machine;
        if (machine == kMachineX86) {
            if (!as_c_x86_cpp(parts, module, image)) as_c_x86(parts, module);
        } else if (machine == kMachineX64) {
            as_c_x64(parts, module, image);
        } else {   // PowerPC
            as_c_ppc(parts, module, image);
        }
    } else if (nes) {
        as_c_nes(parts, module);
    } else if (kind == Lane::Le) {
        as_c_le(parts, module);
    } else if (kind == Lane::Dos) {
        as_c_dos(parts, module);
    } else {
        throw UsageError(fs::to_text(module) + ": not an executable this can read");
    }
    return as_c_finish(parts, module);
}

// ---- the source written --------------------------------------------------------------------------------------------------------

ToFile decompile_to_file(Decompiler& decompiler, const store::converted::Store& converted, const std::filesystem::path& module, const Destination& to) {
    const AsC c = decompiler.as_c(module);
    const bool cpp = !c.files.empty() && c.files.front().first.ends_with(".cpp") &&   // (a C++ program: one source file, with what C and assembly are beside it)
                     std::none_of(c.files.begin() + 1, c.files.end(), [](const auto& f) { return f.first.ends_with(".cpp"); });
    const bool rust = !c.files.empty() && c.files.front().first.ends_with(".rs");
    std::optional<store::converted::Project> project;
    std::filesystem::path out;
    if (to.file) {
        out = *to.file;
        if ((cpp || rust) && to.name_by_language) out.replace_extension(cpp ? ".cpp" : ".rs");
    } else {   // the binary's project folder: Converted/<name>/src/
        project = converted.project(module);
        out = project->src() / (text::lower(fs::to_text(module.stem())) + (cpp ? ".cpp" : rust ? ".rs" : ".c"));
    }
    ToFile made;
    const auto write = [&](const std::filesystem::path& file, const std::string& body) {
        fs::write_text(file, body);
        made.written.push_back(file);
    };
    if (to.by_class && !c.class_files.empty())
        for (const auto& [name, body] : c.class_files) write(out.parent_path() / name, body);
    else
        write(out, c.text);
    for (const auto& [name, body] : c.files)   // (a C++ program's companion C unit and its calls of the system, beside it)
        if (name.ends_with("_c.c") || (cpp && name.ends_with("_calls.asm"))) write(out.parent_path() / name, body);
    if (project)
        project->record("decompile", {out}, std::to_string(c.decompiled) + " of " + std::to_string(c.found) + " functions as " + (rust ? "Rust" : "C") + " (readable; not built or judged)");
    made.line = fs::to_text(module.filename()) + ": " + std::to_string(c.decompiled) + " of " + std::to_string(c.found) + " functions -> " + fs::to_text(out);
    return made;
}

// ---- the command ---------------------------------------------------------------------------------------------------------------

int command(Decompiler& decompiler, const base::Corpus& corpus, const store::converted::Store& converted, std::span<const std::string> args) {
    const bool help = std::any_of(args.begin(), args.end(), [](const std::string& a) { return a == "--help" || a == "-h"; });
    if (args.empty() || help) {
        out_text(
            "codebreaker decompile <module> [--out FILE] [--by-class]\n"
            "codebreaker decompile <module|folder>... [--out FOLDER] [--by-class]\n\n"
            "Decompile any module the corpus or a path names -- a 32-bit or 16-bit Windows module, a\n"
            "virtual device driver, a DOS program, a PowerPC image, a NES cartridge -- and write its functions as C. "
            "Nothing is built or judged; `module` does that.\n"
            "--out FILE  where the C goes, also -o (without it: the module's own project folder, which the last line names)\n"
            "            for several modules or a folder of them, the folder their C goes to, laid out as they are;\n"
            "            they are decompiled side by side, as many as there are processors (CB_JOBS)\n"
            "--by-class  a C++ program as a header and a source file a class, beside FILE (<name>.h, <Class>.h,\n"
            "            <Class>.cpp, <name>_data.cpp, <name>.cpp) in place of the one file\n");
        flush_out();
        return help ? 0 : 2;
    }
    // every word read before the work, and one that is not known refused: a mistyped option must not send the C to the project folder
    Destination to;
    for (std::size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--out" || args[i] == "-o") {
            if (i + 1 == args.size()) throw UsageError(args[i] + " needs a file name");
            to.file = fs::from_text(args[++i]);
        } else if (args[i] == "--by-class") {
            to.by_class = true;
        } else {
            throw UsageError("decompile does not know '" + args[i] + "' (codebreaker decompile --help)");
        }
    }
    const std::optional<std::filesystem::path> path = corpus.retail(args[0]);
    if (!path) throw UsageError("no module '" + args[0] + "'");
    out_text(decompile_to_file(decompiler, converted, *path, to).line + "\n");
    flush_out();
    return 0;
}

}  // namespace cb::decompile::decompiler

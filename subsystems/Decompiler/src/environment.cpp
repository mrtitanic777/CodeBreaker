// cb-unity: alone (helpers named for what they do here)
#include "decompile/describe.hpp"
#include "decompile/environment.hpp"

#include <algorithm>
#include <set>

#include "analyze/call_graph.hpp"
#include "analyze/classes.hpp"
#include "analyze/conventions.hpp"
#include "analyze/pointer_calls.hpp"
#include "analyze/image.hpp"
#include "analyze/structures.hpp"
#include "toolchain/imports.hpp"
#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "formats/pe_functions.hpp"
#include "formats/powerpc_image.hpp"
#include "symbols/cpp_classes.hpp"
#include "symbols/name_data.hpp"
#include "symbols/knowledge_tables.hpp"

namespace cb::decompile::environment {

namespace api = symbols::api_arguments;
namespace dsc = describe;
namespace ppc = formats::powerpc_image;

namespace {

// The names a 16-bit module goes by when its file is not named after it: the reading of an export's code is by the module's own name.
// (a driver exports under its interface's name, not its file's: Setup's display driver is VGA.DRV, module DISPLAY)
std::vector<std::string> files_of_module(std::string_view upper_name) {
    if (upper_name == "KERNEL") return {"krnl386.exe", "kernel.exe"};
    if (upper_name == "USER") return {"user.exe"};
    if (upper_name == "GDI") return {"gdi.exe"};
    if (upper_name == "DISPLAY") return {"vga.drv", "display.drv"};
    if (upper_name == "MOUSE") return {"msmous31.drv", "lmouse31.drv", "mouse.drv"};
    return {};
}

std::string lower_ascii(std::string_view s) { return text::lower(s); }

// The version of the reading of an export (api_arguments' arg_bytes, describe's returns and forwards): a table made by another reading
// is not used again. Changed with any of them.
constexpr std::string_view kReading = "api_arguments.arg_bytes/describe.returns/describe.forwards:typed-cpp-9";   // (2: a stub whose first move is a number under 10, written in decimal: Win95 USER.173; 5: a stub that jumps to another segment: Win95 KEYBOARD.1; 6: a module that is not there: ordinal_names.json; 7: arguments taken off the stack and others put on it: Win95 USER.55; 8: KEYBOARD.129 and .131 as published; 9: C++ of before 1998, how unoptimised functions leave, and members compared with their sign: Win95 WB32)

}  // namespace

std::string win16_scope(const base::Corpus& corpus) {
    // (the product's folder as Windows names a path: absolute, lower case, backslashes)
    std::string root = fs::to_text(std::filesystem::absolute(corpus.root()));
    std::replace(root.begin(), root.end(), '/', '\\');
    const std::string source = std::string(kReading) + lower_ascii(root);
    const crypto::Sha1Digest digest = crypto::sha1(ByteView(reinterpret_cast<const std::uint8_t*>(source.data()), source.size()));
    return corpus.current() + ":" + crypto::to_hex(digest).substr(0, 10) + "|";
}

// ---- the corpus's modules ---------------------------------------------------------------------------------------------------------

struct CorpusModules::Impl {
    explicit Impl(const base::Corpus& c) : corpus(c) {}

    // A 16-bit module as the reading of exports needs it.
    struct Ne {
        formats::ne::Module module;
        std::map<std::uint32_t, formats::ne::Entry> entries;   // fixed and moveable, by ordinal
        std::map<std::uint16_t, formats::ne::Segment> segments;
        std::string file;
    };

    const base::Corpus& corpus;
    std::mutex lock;
    std::map<std::string, std::shared_ptr<const api::ExportingModule>> pe_modules;   // by stem; null: none reads as a PE
    std::map<std::string, std::shared_ptr<const Ne>> ne_modules;                     // by name in capitals; null: none
    std::optional<std::map<std::string, std::filesystem::path>> ne_by_name;          // by the name a module gives itself

    std::shared_ptr<const Ne> read_ne(const std::filesystem::path& path) const {
        auto ne = std::make_shared<Ne>(Ne{formats::ne::Module::open_file(path), {}, {}, fs::to_text(path)});
        for (const formats::ne::Entry& e : ne->module.entries())
            if (e.kind == formats::ne::Entry::Kind::Fixed || e.kind == formats::ne::Entry::Kind::Moveable) ne->entries.insert_or_assign(e.ordinal, e);
        for (const formats::ne::Segment& s : describe::segments_read(ne->module)) ne->segments.insert_or_assign(s.index, s);
        return ne;
    }

    bool is_ne(const std::filesystem::path& path) const { return corpus.lane(path) == std::optional<base::Lane>(base::Lane::Ne); }

    // The 16-bit module that exports under `name` (capitals), found by its file, or null. Caller holds the lock.
    std::shared_ptr<const Ne> ne_by_file(const std::string& name) {
        if (const auto it = ne_modules.find(name); it != ne_modules.end()) return it->second;
        std::shared_ptr<const Ne> found;
        std::vector<std::string> candidates = files_of_module(name);
        for (const char* ext : {".dll", ".exe", ".drv"}) candidates.push_back(lower_ascii(name) + ext);
        for (const std::string& candidate : candidates) {
            const std::optional<std::filesystem::path> path = corpus.retail(candidate);
            if (!path || path->empty() || !is_ne(*path)) continue;
            try {
                found = read_ne(*path);
                break;
            } catch (const Error&) {   // (a file that does not read is not the module)
            }
        }
        ne_modules[name] = found;
        return found;
    }

    // The corpus's 16-bit modules by the name each gives itself (a file called mnmnet.dll can be the module MNMNET_): all opened, once.
    const std::map<std::string, std::filesystem::path>& named() {
        if (ne_by_name) return *ne_by_name;
        std::map<std::string, std::filesystem::path> found;
        for (const std::filesystem::path& path : corpus.modules(base::Lane::Ne)) {
            try {
                found.try_emplace(text::upper(formats::ne::Module::open_file(path).module_name()), path);
            } catch (const Error&) {
            }
        }
        ne_by_name = std::move(found);
        return *ne_by_name;
    }

    std::shared_ptr<const api::ExportingModule> pe_by_stem(const std::string& stem) {
        if (const auto it = pe_modules.find(stem); it != pe_modules.end()) return it->second;
        std::shared_ptr<const api::ExportingModule> found;
        for (const std::string_view ext : api::module_extensions()) {
            const std::optional<std::filesystem::path> path = corpus.retail(lower_ascii(stem) + std::string(ext));
            if (!path || path->empty()) continue;
            try {
                found = std::make_shared<const api::ExportingModule>(formats::pe::Image::open(*path));
                break;
            } catch (const Error&) {   // (not a PE)
            }
        }
        pe_modules[stem] = found;
        return found;
    }
};

CorpusModules::CorpusModules(const base::Corpus& corpus) : impl_(std::make_unique<Impl>(corpus)) {}
CorpusModules::~CorpusModules() = default;

std::shared_ptr<const api::ExportingModule> CorpusModules::find(std::string_view stem) {
    std::lock_guard hold(impl_->lock);
    return impl_->pe_by_stem(std::string(stem));
}

std::optional<api::Win16Exports::Found> CorpusModules::find(std::string_view module, std::uint32_t ordinal) {
    std::shared_ptr<const Impl::Ne> ne;
    {
        std::lock_guard hold(impl_->lock);
        ne = impl_->ne_by_file(text::upper(module));
    }
    if (!ne) return std::nullopt;
    Found found;
    found.file = ne->file;
    const auto entry = ne->entries.find(ordinal);
    if (entry == ne->entries.end()) return found;
    const auto segment = ne->segments.find(entry->second.segment);
    if (segment == ne->segments.end() || segment->second.is_data() || segment->second.file_offset == 0) return found;
    const ByteView file = ne->module.data();
    const auto code_of = [&](const formats::ne::Segment& s) -> Bytes {
        if (s.file_offset >= file.size()) return {};
        const ByteView part = file.subspan(s.file_offset, std::min<std::uint64_t>(s.length, file.size() - s.file_offset));
        Bytes code(part.begin(), part.end());
        // (memory past the file's bytes is zeros when loaded, and a linker leaves trailing zeros out of the file: Windows 1.01 GDI's
        // GetTextMetrics ends its segment with `retf 6` whose last byte, 00, is not in the file -- read short, it had no return)
        if (s.min_alloc > code.size()) code.resize(std::min<std::size_t>(s.min_alloc, 0x10000), 0);
        return code;
    };
    // (a thunk that puts a word of its own under the return address and goes on: what its callers push is what the body removes less
    // what it added -- Win95 USER.471, lstrcmpi, read as its body's `retf 0Ah` gave the C two arguments too many)
    dsc::NeDescription own;
    for (const auto& [index, s] : ne->segments)
        if (!s.is_data() && s.file_offset != 0) own.segment_bytes[index] = code_of(s);
    dsc::relocate_far_pointers(own, ne->module, entry->second.segment);
    const std::int64_t offset = entry->second.offset;
    api::ExportReturn how;
    if (const std::optional<std::int64_t> forwarded = dsc::forwards(own, entry->second.segment, offset, dsc::Distance::Far); forwarded && *forwarded >= 0)
        how.forwarded = static_cast<std::uint32_t>(*forwarded);
    if (const auto published = dsc::published_arguments(text::upper(module), ordinal)) how.forwarded = static_cast<std::uint32_t>(*published);
    const dsc::Return returned = dsc::returns(dsc::Code16(code_of(segment->second)), offset);
    how.far_return = returned.kind == std::optional<dsc::Distance>(dsc::Distance::Far);
    how.pop = returned.pops;
    found.what = how;
    return found;
}

std::optional<symbols::ordinals::ModuleExports::Table> CorpusModules::table(std::string_view stem_in) const {
    const std::string stem(stem_in);
    std::shared_ptr<const Impl::Ne> ne;
    std::shared_ptr<const api::ExportingModule> pe;
    std::optional<std::filesystem::path> pe_file;
    {
        std::lock_guard hold(impl_->lock);
        ne = impl_->ne_by_file(stem);
        if (!ne) {
            // a 32-bit module found by its file (before the 16-bit modules are searched by the names they give themselves, which opens every one)
            for (const std::string_view ext : api::module_extensions()) {
                const std::optional<std::filesystem::path> path = impl_->corpus.retail(lower_ascii(stem) + std::string(ext));
                if (path && !path->empty() && impl_->corpus.lane(*path) == std::optional<base::Lane>(base::Lane::Pe)) {
                    pe_file = *path;
                    break;
                }
            }
        }
        if (!ne && !pe_file) {
            const auto named = impl_->named().find(stem);
            if (named != impl_->named().end() && !named->second.empty()) {
                try {
                    ne = impl_->read_ne(named->second);
                } catch (const Error&) {
                }
            }
        }
    }
    Table out;
    if (ne) {
        // (the first name of each table is the module's own)
        const auto resident = ne->module.resident_names();
        const auto nonresident = ne->module.nonresident_names();
        for (std::size_t i = 1; i < nonresident.size(); ++i) out.names[nonresident[i].ordinal] = nonresident[i].name;
        for (std::size_t i = 1; i < resident.size(); ++i) out.names[resident[i].ordinal] = resident[i].name;
        out.file = lower_ascii(fs::to_text(std::filesystem::path(ne->file).filename()));
        out.sixteen_bit = true;
        return out;
    }
    if (pe_file) {
        try {
            for (const formats::pe::Export& e : formats::pe::Image::open(*pe_file).exports())
                if (e.name && !e.name->empty()) out.names[static_cast<std::uint32_t>(e.ordinal)] = *e.name;
            out.file = lower_ascii(fs::to_text(pe_file->filename()));
            return out;
        } catch (const Error&) {
        }
    }
    return std::nullopt;
}

// ---- the base's tables ------------------------------------------------------------------------------------------------------------

// (Without them a method reached only through its table was the end of the function before it, and had no convention: 712 of
// Bejeweled Twist's methods read their object as an unset `in_ECX`.)
std::set<std::int64_t> table_methods(const formats::pe::Image& pe) {
    std::set<std::int64_t> out;
    for (const std::uint32_t slot : symbols::cpp_classes::x86::table_slots(pe)) out.insert(static_cast<std::int64_t>(slot));
    return out;
}

std::set<std::int64_t> function_starts(const formats::pe::Image& pe) {
    std::set<std::int64_t> out = table_methods(pe);
    try {
        for (const formats::pe_functions::Function& f : formats::pe_functions::function_spans(pe)) out.insert(static_cast<std::int64_t>(f.start));
    } catch (const Error&) {   // (code the carve cannot read: the analysis finds its own)
    }
    return out;
}

describe::Knowledge::Conventions conventions_of(const analyze::conventions::Facts& facts) {
    describe::Knowledge::Conventions out;
    for (const auto& [va, fact] : facts) {
        if (fact.convention == "thiscall") out.thiscall.insert(va);
        if (!fact.arg_slots.empty()) {
            const auto& [offset, width] = *fact.arg_slots.rbegin();
            out.slot_args.emplace(va, (offset + std::max<std::int64_t>(width, 4) + 3) / 4);
        }
        // (Visual C++'s whole-program code: arguments in the registers the function reads before it writes them -- not EBX/EBP, the
        // saved ones, and not a function whose stack words are not known)
        if (fact.convention == "register" && !fact.reg_args.empty() && fact.reg_args.size() <= 3 && !fact.variadic &&
            std::none_of(fact.reg_args.begin(), fact.reg_args.end(), [](const std::string& r) { return r == "ebp" || r == "esp"; }))
            out.registers.emplace(va, fact.reg_args);
        if (!fact.any_value.empty()) out.any_value.emplace(va, fact.any_value);
        if (fact.convention == "fastcall") out.fastcall.insert(va);
        if (fact.result == analyze::conventions::ResultKind::Float) out.floats.emplace(va, fact.float_bytes);
        // (the arguments a cdecl function reads from its frame, or as many as its callers remove where all of them remove more: the last
        // one of the runtime library's _expandlocale is never read. A `...` function's callers pass more than it names, each call its own count)
        if ((fact.convention == "cdecl" || fact.convention == "register") && !fact.variadic && !fact.callers_differ && !fact.arg_slots.empty()) {
            const auto& [offset, width] = *fact.arg_slots.rbegin();
            const std::int64_t read = (offset + std::max<std::int64_t>(width, 4) + 3) / 4;
            const std::int64_t passed = fact.args && fact.arg_source == std::optional<std::string>("callers") ? std::max<std::int64_t>(*fact.args, read) : read;
            if (read > 0 && passed <= 16) out.cdecl_args.emplace(va, passed);
        }
    }
    return out;
}

// The functions whose result in EAX a caller reads. One that such a function calls last, its EAX untouched up to the return, gives it that result: it too.
// `kept`: the functions nothing in the module calls count as well -- MFC40's 5737, a list's search called by the programs alone, gave them nothing.
// (`keep_eax`: what a call before one of these left in EAX is there still)
std::set<std::int64_t> results_read(analyze::Image& image, const analyze::conventions::Facts& facts, bool kept, const std::set<std::int64_t>& keep_eax) {
    using analyze::conventions::ResultKind;
    std::set<std::int64_t> out;
    std::vector<std::int64_t> todo;
    const auto add = [&](std::int64_t va) {
        const auto fact = facts.find(va);
        if (fact != facts.end() && fact->second.result != ResultKind::Float && out.insert(va).second) todo.push_back(va);
    };
    const std::set<std::int64_t> exported(image.roots().begin(), image.roots().end());
    for (const auto& [va, fact] : facts)
        if (fact.callers_use != 0 || (kept && (fact.callers_ignore == 0 || exported.contains(va)))) add(va);
    while (!todo.empty()) {
        const analyze::Function& fn = image.function(todo.back());
        todo.pop_back();
        for (std::size_t k = 0; k < fn.insns.size(); ++k) {
            const analyze::Instruction& last = fn.insns[k];
            const bool leaves = last.flow == analyze::Flow::Jump && last.target && *last.target != fn.start && facts.contains(*last.target);
            if (leaves) add(*last.target);
            if (last.flow != analyze::Flow::Return) continue;
            for (std::size_t b = k; b-- > 0;) {   // (straight back: what a branch brings in is another return's or a guess)
                const analyze::Instruction& before = fn.insns[b];
                if (before.flow == analyze::Flow::Call && before.target) {
                    add(*before.target);
                    if (keep_eax.contains(*before.target)) continue;
                }
                if (before.flow != analyze::Flow::None || before.writes.contains("eax")) break;
            }
        }
    }
    return out;
}

describe::Knowledge::Conventions conventions_of(analyze::Image& image, const analyze::conventions::Facts& facts, describe::Knowledge& knowledge) {
    describe::Knowledge::Conventions out = conventions_of(facts);
    const auto bytes = [&](const std::string& name) -> std::optional<std::int64_t> {   // ("USER32!MessageBoxA", "SHELL32!#18")
        const std::size_t at = name.find('!');
        return at == std::string::npos ? std::nullopt : knowledge.win32_argument_bytes(name.substr(0, at), name.substr(at + 1));
    };
    for (const analyze::Va start : std::vector<analyze::Va>(image.functions())) {
        if (image.bits() == 32 && analyze::pointer_calls::hands_on(image.function(start))) out.hand_on.insert(start);
        std::int64_t arguments = 0;
        for (const auto& [site, call] : analyze::pointer_calls::of_function(image, start, facts, bytes, &arguments))
            out.pointer_calls[site] = {call.bytes, call.caller_removes, call.object, start, call.guessed, call.method, call.registers, call.field};
        // (an argument a function without a frame reads after its first call: MMSYS's 7C471400 writes the title of a tab to its second, and was one of a
        // single argument that read the other from nowhere. Or one with a frame that reads an argument by ESP before the frame is there: `push ebp /
        // mov edx, [esp+14h] / ... / mov ebp, esp` of the viewers' VwStreamOpen)
        const auto fact = facts.find(start);
        if (fact == facts.end() || arguments <= 0 || arguments > 64) continue;
        const analyze::conventions::Fact& f = fact->second;
        if ((f.convention != "cdecl" && f.convention != "register") || f.variadic || f.callers_differ) continue;
        std::int64_t read = arguments / 4;
        if (f.args && f.arg_source == std::optional<std::string>("callers")) read = std::max<std::int64_t>(read, *f.args);
        if (read > 16) continue;
        std::int64_t& known = out.cdecl_args[start];
        known = std::max(known, read);
    }
    if (image.bits() == 32)
        for (const analyze::Va start : std::vector<analyze::Va>(image.functions())) {
            const analyze::Function& fn = image.function(start);
            for (const analyze::JumpTable& table : fn.tables) {   // (HAL's HalBeginSystemInterrupt: `sub ecx, 30h / jmp [ecx*4 + table]`, and the table read past its end)
                const bool checked = table.bounded || table.targets.size() < 2 || std::ranges::any_of(fn.insns, [&](const analyze::Instruction& in) {
                    return in.addr < table.site && (in.mnemonic == "cmp" || in.mnemonic == "and" || in.mnemonic == "test");
                });
                if (!checked) out.unchecked_tables.emplace(table.site, std::vector<describe::Va>(table.targets.begin(), table.targets.end()));
            }
            if (analyze::pointer_calls::returns_a_word(fn)) out.word_results.insert(start);   // (VSW6 of Windows NT 4 reads its codes through a pointer to mGetByte)
            for (const auto& [site, count] : analyze::pointer_calls::counted_calls(fn)) {
                const auto call = std::ranges::find(fn.insns, site, &analyze::Instruction::addr);
                if (call == fn.insns.end() || out.pointer_calls.contains(site)) continue;
                // (an import that removes its own arguments is no C function, and of one known by its number alone that is not known here: RPCLTSCM's setsockopt,
                // WSOCK32's 19, was given one argument for the local its caller frees behind it)
                const auto removes_its_own = [&](const std::string& import) { return import.find("!#") != std::string::npos || bytes(import).value_or(0) != 0; };
                if (call->target) {
                    const auto fact = facts.find(*call->target);
                    if (fact != facts.end() && fact->second.thunk_of && fact->second.shape == analyze::conventions::Shape::ImportThunk && removes_its_own(*fact->second.thunk_of)) continue;
                    if (fact == facts.end() || (fact->second.convention && !fact->second.convention->empty() && *fact->second.convention != "cdecl")) continue;
                    if (out.cdecl_args.contains(*call->target) || out.floats.contains(*call->target)) continue;
                } else {
                    const analyze::Va slot = call->operands[0].value;
                    if (!image.is_import(slot) || removes_its_own(image.import_name(slot))) continue;
                }
                out.counted_calls[site] = {count, start};
            }
            // The C library's functions of no arguments: what was pushed before one is a later call's. (FINDSTR's `push 0 / push 3 / call __p__iob / add eax, 20h /
            // push eax / call printmessage` printed message 0: the 3, its help, had gone to __p__iob)
            for (const analyze::Instruction& in : fn.insns)
                if (in.flow == analyze::Flow::Call && !in.target && in.operands.size() == 1 && in.operands[0].base.empty() && in.operands[0].index.empty() && image.is_import(in.operands[0].value)) {
                    const std::string whole = image.import_name(in.operands[0].value);
                    const std::string_view name = std::string_view(whole).substr(whole.find('!') == std::string::npos ? 0 : whole.find('!') + 1);
                    if (analyze::pointer_calls::takes_nothing(name)) out.counted_calls[in.addr] = {0, start};
                }
        }
    if (image.bits() == 32) {
        out.keeps_eax = analyze::conventions::keep_eax(image, facts);
        out.results_read = results_read(image, facts, false, out.keeps_eax);
        out.results_kept = results_read(image, facts, true, out.keeps_eax);
        out.wide = analyze::conventions::wide_results(image, facts);
        if (image.has_pointers()) out.no_result = analyze::conventions::give_nothing(image, facts, out.results_kept);   // (else nothing says whose address is taken)
    }
    return out;
}

symbols::ordinals::ShippedTables shipped_tables(knowledge::Knowledge& knowledge) {
    symbols::ordinals::ShippedTables out;
    for (const auto& [module, entry] : knowledge.table("windows", "ordinal_names")) {
        if (entry.map() == nullptr) continue;
        symbols::ordinals::ShippedModule m;
        if (const knowledge::Value* from = entry.get("from"); from != nullptr && from->text() != nullptr) m.from = *from->text();
        if (const knowledge::Value* checked = entry.get("checked"); checked != nullptr && checked->list() != nullptr && checked->list()->size() == 2) {
            m.checked_yes = static_cast<std::uint32_t>((*checked->list())[0].integer().value_or(0));
            m.checked_no = static_cast<std::uint32_t>((*checked->list())[1].integer().value_or(0));
        }
        if (const knowledge::Value* from = entry.get("exports_from"); from != nullptr && from->text() != nullptr) m.exports_from = *from->text();
        for (const auto& [key, into] : {std::pair{"names", &m.names}, std::pair{"exports", &m.exports}})
            if (const knowledge::Value* names = entry.get(key); names != nullptr && names->map() != nullptr)
                for (const auto& [number, name] : *names->map())
                    if (const auto n = text::parse_int<std::uint32_t>(number, 10); n && name.text() != nullptr) (*into)[*n] = *name.text();
        if (const knowledge::Value* sizes = entry.get("argument_bytes"); sizes != nullptr && sizes->map() != nullptr)
            for (const auto& [number, bytes] : *sizes->map())
                if (const auto n = text::parse_int<std::uint32_t>(number, 10); n && bytes.integer()) m.argument_bytes[*n] = static_cast<std::uint32_t>(*bytes.integer());
        out[module] = std::move(m);
    }
    return out;
}

symbols::driver_services::Table driver_table(knowledge::Knowledge& knowledge) {
    return symbols::driver_services::Table::from_rows(knowledge.table("vxd", "device"), knowledge.table("vxd", "service_table"),
                                                      knowledge.table("vxd", "driver"), knowledge.table("vxd", "message"));
}

// ---- the environment ----------------------------------------------------------------------------------------------------------------

namespace {

std::vector<toolchain::ImportedName> read_imports(const std::filesystem::path& module) {
    std::vector<toolchain::ImportedName> out;
    for (const formats::pe::Import& i : formats::pe::Image::open(module).imports()) out.push_back({i.dll, i.name});
    return out;
}

// What the analyses find of a 32-bit module: its image, the calls between its functions, how each is called.
struct Analysis {
    analyze::Image image;
    analyze::call_graph::Graph graph;
    analyze::conventions::Facts facts;
    explicit Analysis(const formats::pe::Image& pe)
        : image(analyze::image::load_pe(pe, function_starts(pe))), graph(analyze::call_graph::build(image)),
          facts(analyze::conventions::functions(image, graph)) {}
};

}  // namespace

struct CorpusEnvironment::Impl {
    // What describing a module asks of the symbol tables.
    class Known final : public dsc::Knowledge {
    public:
        explicit Known(Impl& owner) : owner_(owner) {}
        std::optional<std::int64_t> win16_argument_bytes(std::string_view api_name) override {
            std::lock_guard hold(owner_.args_lock);
            api::Win16ExportsOrShipped exports(*owner_.modules, [this](std::string_view module, std::uint32_t ordinal) {
                return owner_.s.ordinals.shipped_argument_bytes(module, ordinal);
            });
            return widen(api::Win16Arguments(owner_.s.win16, exports).of(api_name));
        }
        std::optional<std::int64_t> win32_argument_bytes(std::string_view module, std::string_view api_name) override {
            std::lock_guard hold(owner_.args_lock);
            return widen(api::Win32Arguments(owner_.s.win32, owner_.scanner).stack_bytes(module, api_name));
        }
        std::optional<std::int64_t> declared_argument_bytes(std::string_view name) override {
            std::lock_guard hold(owner_.args_lock);
            return widen(owner_.s.win32.header_bytes(name));
        }
        std::optional<dsc::Declared> declared(std::string_view name) override {
            if (owner_.s.knowledge == nullptr) return std::nullopt;
            return dsc::declared_of(symbols::prototype(*owner_.s.knowledge, "win64", name));
        }
        std::optional<std::string> import_name(std::string_view module, std::uint32_t ordinal) override {
            return owner_.s.ordinals.identifier(module, ordinal);
        }
        std::string driver_service_label(std::uint32_t device, std::uint32_t service) override {
            return owner_.s.drivers != nullptr ? owner_.s.drivers->label(device, service) : dsc::Knowledge::driver_service_label(device, service);
        }
        std::set<std::string> imported_names(const std::filesystem::path& module) override {
            std::set<std::string> out;
            for (const auto& [name, dll] : *owner_.imports.of(module)) out.insert(name);
            return out;
        }
        Conventions conventions(const std::filesystem::path& module) override {
            std::lock_guard hold(owner_.analysis_lock);
            Analysis& found = owner_.analysis_of(module);
            return conventions_of(found.image, found.facts, *this);
        }
        std::optional<std::int64_t> pe_function_pop(const std::filesystem::path& module, std::uint32_t rva) override {
            std::lock_guard hold(owner_.args_lock);
            try {
                return widen(owner_.scanner.scan(*owner_.module_being_described(module), rva, 4));
            } catch (const Error&) {   // (code the scan cannot read: no pop count)
                return std::nullopt;
            }
        }
        std::map<dsc::Va, std::string> class_method_names(const std::filesystem::path& module) override { return analyze::classes::module_method_names(module); }

    private:
        static std::optional<std::int64_t> widen(const std::optional<std::uint32_t>& v) { return v ? std::optional<std::int64_t>(*v) : std::nullopt; }
        Impl& owner_;
    };

    explicit Impl(Sources sources)
        : s(std::move(sources)),
          modules(s.modules ? s.modules : std::make_shared<CorpusModules>(s.corpus)),
          imports(read_imports),
          scanner(*modules),
          known(*this) {}

    Sources s;
    std::shared_ptr<CorpusModules> modules;
    toolchain::ImportMaps imports;
    std::mutex args_lock;   // the stack scan and the argument memories: one at a time (the scanner keeps decoders, the memories a base)
    api::StackScanner scanner;
    std::map<std::filesystem::path, std::shared_ptr<const api::ExportingModule>> described_modules;
    Known known;

    // The analyses of the last 32-bit module asked about (the structures and the conventions are asked in turn for one module).
    std::mutex analysis_lock;
    std::filesystem::path analysed;
    std::unique_ptr<Analysis> analysis;

    Analysis& analysis_of(const std::filesystem::path& module) {
        if (!analysis || analysed != module) {
            analysis.reset();
            analysis = std::make_unique<Analysis>(formats::pe::Image::open(module));
            analysed = module;
        }
        return *analysis;
    }

    // The module as the stack scan reads it (the module being described, not one of the corpus's).
    std::shared_ptr<const api::ExportingModule> module_being_described(const std::filesystem::path& module) {
        auto& slot = described_modules[module];
        if (!slot) slot = std::make_shared<const api::ExportingModule>(formats::pe::Image::open(module));
        return slot;
    }

    // PowerPC images read (the last few: the facts, the functions and the names are asked in turn for one).
    std::mutex ppc_lock;
    std::map<std::filesystem::path, std::shared_ptr<const ppc::Image>> ppc_images;

    std::shared_ptr<const ppc::Image> ppc_image(const std::filesystem::path& module) {
        std::lock_guard hold(ppc_lock);
        auto& slot = ppc_images[module];
        if (!slot) {
            if (ppc_images.size() > 4) {
                for (auto it = ppc_images.begin(); it != ppc_images.end();) it = (it->first != module) ? ppc_images.erase(it) : std::next(it);
            }
            slot = std::make_shared<const ppc::Image>(ppc::Image::read(module));
        }
        return slot;
    }

    symbols::names::PowerPcNames ppc_names(const std::filesystem::path& module) {
        const std::shared_ptr<const ppc::Image> image = ppc_image(module);
        symbols::names::PowerPcNames out;
        if (image->entry() != 0) out.entry = image->entry();
        out.functions.assign(image->functions().begin(), image->functions().end());
        for (const ppc::VirtualMethod& m : ppc::virtual_methods(*image)) out.methods.push_back({m.address, m.class_name, m.slot});
        return out;
    }
};

CorpusEnvironment::CorpusEnvironment(Sources sources) : impl_(std::make_unique<Impl>(std::move(sources))) {}
CorpusEnvironment::~CorpusEnvironment() = default;

dsc::Knowledge& CorpusEnvironment::knowledge() { return impl_->known; }
const translate::native_l2::Library& CorpusEnvironment::library() { return impl_->s.library; }

std::map<std::string, std::string> CorpusEnvironment::import_dlls(const std::filesystem::path& module) {
    const auto found = impl_->imports.of(module);
    return std::map<std::string, std::string>(found->begin(), found->end());
}

std::optional<std::uint32_t> CorpusEnvironment::argument_bytes(std::string_view dll, std::string_view name) {
    std::lock_guard hold(impl_->args_lock);
    return api::Win32Arguments(impl_->s.win32, impl_->scanner).stack_bytes(dll, name);
}

std::optional<std::vector<struct_text::Structure>> CorpusEnvironment::recover_structures(const std::filesystem::path& module) {
    namespace st = struct_text;
    try {
        std::lock_guard hold(impl_->analysis_lock);
        Analysis& a = impl_->analysis_of(module);
        std::vector<st::Structure> out;
        for (const analyze::structures::Structure& found : analyze::structures::recover(a.image, a.graph, analyze::conventions::summary(a.facts))) {
            st::Structure t;
            t.name = found.name;
            for (const analyze::structures::Root& r : found.roots) {
                if (r.kind == analyze::structures::Root::Kind::Arg) t.roots.push_back({st::RootKind::Arg, static_cast<std::uint64_t>(r.at), r.index});
                else if (r.kind == analyze::structures::Root::Kind::This) t.roots.push_back({st::RootKind::This, static_cast<std::uint64_t>(r.at), std::nullopt});
            }
            out.push_back(std::move(t));
        }
        return out;
    } catch (const Error&) {   // (a module the analysis cannot read: no structures)
        return std::nullopt;
    }
}

dsc::PowerPcFacts CorpusEnvironment::powerpc_facts(const std::filesystem::path& module) {
    const std::shared_ptr<const ppc::Image> image = impl_->ppc_image(module);
    dsc::PowerPcFacts out;
    for (const ppc::Span& s : image->spans()) out.spans.push_back({s.va, s.file_offset, s.size});
    out.imports.insert(image->imports().begin(), image->imports().end());
    out.inlined.insert(image->inlined().begin(), image->inlined().end());
    // what run-time type information and the entry point name for certain
    for (const auto& [address, named] : symbols::names::powerpc_names(impl_->ppc_names(module))) out.names[static_cast<decompiler::Va>(address)] = named.name;
    return out;
}

std::vector<decompiler::Va> CorpusEnvironment::powerpc_functions(const std::filesystem::path& module) {
    const std::shared_ptr<const ppc::Image> image = impl_->ppc_image(module);
    return std::vector<decompiler::Va>(image->functions().begin(), image->functions().end());
}

void CorpusEnvironment::described(const std::filesystem::path& module, const dsc::PeDescription& description) {
    if (on_described) on_described(module, description);
}

// ---- over the knowledge base ------------------------------------------------------------------------------------------------------

namespace {

// What an environment over a knowledge base is made from, kept as long as the environment.
struct KnowledgeParts {
    std::unique_ptr<api::Win32Memory> win32;
    std::unique_ptr<api::Win16Memory> win16;
    std::shared_ptr<CorpusModules> modules;
    symbols::ordinals::Ordinals ordinals;
    symbols::driver_services::Table drivers;
    knowledge::Knowledge* base;

    KnowledgeParts(const base::Corpus& corpus, knowledge::Knowledge& kb)
        : win32(symbols::win32_memory(kb, win16_scope(corpus))),
          win16(symbols::win16_memory(kb, win16_scope(corpus))),
          modules(std::make_shared<CorpusModules>(corpus)),
          ordinals(*modules, shipped_tables(kb), [&kb](std::string_view name) { return symbols::spelling(kb, name); }),
          drivers(driver_table(kb)),
          base(&kb) {}
};

struct PartsHolder {
    std::unique_ptr<KnowledgeParts> parts;
};

class KnowledgeEnvironment final : private PartsHolder, public CorpusEnvironment {
public:
    KnowledgeEnvironment(std::unique_ptr<KnowledgeParts> p, const base::Corpus& corpus, const translate::native_l2::Library& library)
        : PartsHolder{std::move(p)},
          CorpusEnvironment(Sources{corpus, library, *parts->win32, *parts->win16, parts->ordinals, &parts->drivers, parts->modules, parts->base}) {}
};

}  // namespace

std::unique_ptr<CorpusEnvironment> CorpusEnvironment::over_knowledge(const base::Corpus& corpus, const translate::native_l2::Library& library,
                                                                    knowledge::Knowledge& knowledge) {
    return std::make_unique<KnowledgeEnvironment>(std::make_unique<KnowledgeParts>(corpus, knowledge), corpus, library);
}

}  // namespace cb::decompile::environment

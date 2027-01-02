// engine/lane_kit_build.cpp -- the module builder's services and the 16-bit gate's tables, wired (see lane_kit.hpp).
#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <utility>
#include <variant>

#include "decompile/cpp_program.hpp"
#include "decompile/describe.hpp"
#include "decompile/origin.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "emulate/emulator.hpp"
#include "emulate/windows16.hpp"
#include "engine/judge_program.hpp"
#include "engine/lane_kit_internal.hpp"
#include "formats/ne.hpp"
#include "formats/pe.hpp"
#include "formats/pe_functions.hpp"
#include "naming/workbench.hpp"
#include "toolchain/asm/assembly.hpp"
#include "verify/gate16/contract16.hpp"
#include "verify/lanes/win16.hpp"
#include "verify/lanes/win32.hpp"
#include "verify/reconstruct.hpp"
#include "source/pe_writer.hpp"
#include "store/judge_seat.hpp"
#include "symbols/knowledge_tables.hpp"

namespace cb::engine {

namespace stdfs = std::filesystem;
using namespace kit_detail;

namespace {

// ---- a module's interface, read from its own tables ------------------------------------------------------------------------------

// The name a module calls itself (a 16-bit module's own name, a 32-bit one's export table name without its extension), in capitals, as the module
// definition writes it; the file's own name when the module gives none.
std::string kit_module_name(std::string given, const stdfs::path& file) {
    std::replace(given.begin(), given.end(), '\0', ' ');   // (a name field padded with NULs or spaces)
    given = std::string(text::trim(given));
    return text::upper(given.empty() ? fs::to_text(file.stem()) : given);
}

build::definitions::Interface kit_interface_of(const stdfs::path& file, bool sixteen_bit) {
    namespace bd = build::definitions;
    bd::Interface iface;
    if (sixteen_bit) {
        const formats::ne::Module ne = formats::ne::Module::open_file(file);
        iface.kind = bd::ModuleKind::Win16;
        iface.library = (ne.header().flags & 0x8000) != 0;   // the header's library flag, not the file name
        iface.name = kit_module_name(ne.module_name(), file);
        iface.heap = ne.header().heap_size;
        iface.stack = ne.header().stack_size;
        const std::vector<formats::ne::Name> nonresident = ne.nonresident_names();
        if (nonresident.size() > 0) iface.description = nonresident[0].name;
        const std::vector<formats::ne::Segment> segments = ne.segments();
        std::map<std::uint32_t, std::pair<std::string, bool>> names;   // ordinal -> (name, resident)
        const std::vector<formats::ne::Name> resident = ne.resident_names();
        for (std::size_t i = 1; i < resident.size(); ++i) names.try_emplace(resident[i].ordinal, std::pair<std::string, bool>{resident[i].name, true});
        for (std::size_t i = 1; i < nonresident.size(); ++i) names.try_emplace(nonresident[i].ordinal, std::pair<std::string, bool>{nonresident[i].name, false});
        for (const formats::ne::Entry& e : ne.entries()) {
            if (e.kind == formats::ne::Entry::Kind::Unused) continue;
            const auto named = names.find(e.ordinal);
            const std::string name = named != names.end() ? named->second.first : std::string();
            if (name.empty() && (e.flags & 1) == 0) continue;   // an entry point for the module's own far calls, not an export
            bd::Export x;
            x.ordinal = e.ordinal;
            if (!name.empty()) x.name = name;
            x.address = cb::Far16{e.segment, e.offset};
            const formats::ne::Segment* seg = e.segment >= 1 && e.segment <= segments.size() ? &segments[e.segment - 1] : nullptr;
            x.kind = e.segment == 0xFE || seg == nullptr || seg->is_data() ? bd::ExportKind::Data : bd::ExportKind::Code;
            x.resident = named != names.end() && named->second.second;
            x.shared_data = (e.flags & 2) != 0;
            iface.exports.push_back(std::move(x));
        }
        // a 16-bit module's imports are read from its relocations
        const std::vector<std::string> refs = ne.module_refs();
        std::set<std::pair<std::string, std::variant<std::string, std::uint32_t>>> seen;
        for (const formats::ne::Segment& s : segments) {
            for (const formats::ne::Relocation& r : ne.relocations(s)) {
                if (const auto* ord = std::get_if<formats::ne::ImportOrdinalRef>(&r.target)) {
                    const std::string mod = ord->module >= 1 && ord->module <= refs.size() ? text::upper(refs[ord->module - 1]) : "?";
                    seen.insert({mod, std::variant<std::string, std::uint32_t>(static_cast<std::uint32_t>(ord->ordinal))});
                } else if (const auto* name = std::get_if<formats::ne::ImportNameRef>(&r.target)) {
                    const std::string mod = name->module >= 1 && name->module <= refs.size() ? text::upper(refs[name->module - 1]) : "?";
                    seen.insert({mod, std::variant<std::string, std::uint32_t>(ne.imported_name(name->name_offset))});
                }
            }
        }
        for (const auto& [mod, what] : seen) iface.imports.push_back({mod, what});
        return iface;
    }
    const formats::pe::Image pe = formats::pe::Image::open(file);
    iface.kind = bd::ModuleKind::Win32;
    iface.library = pe.header().is_dll();
    const formats::pe::ExportTable table = pe.export_table();
    iface.name = kit_module_name(stdfs::path(table.module).stem().string(), file);
    const formats::pe::DataDirectory dir = pe.directory(0);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> code;
    for (const formats::pe::Section& s : pe.sections())
        if (s.is_code()) code.push_back({s.virtual_address, s.virtual_address + std::max(s.virtual_size, s.raw_size)});
    for (const formats::pe::ExportSymbol& e : table.symbols) {
        bd::Export x;
        x.ordinal = static_cast<std::uint32_t>(e.ordinal);
        x.name = e.name;
        if (e.rva >= dir.rva && e.rva < dir.rva + dir.size) {   // inside the export table: a forwarder's text
            x.kind = bd::ExportKind::Forward;
            x.forward_target = e.forward.value_or("");
            x.address = std::uint64_t{0};
        } else {
            const bool is_code = std::any_of(code.begin(), code.end(), [&](const auto& r) { return r.first <= e.rva && e.rva < r.second; });
            x.kind = is_code ? bd::ExportKind::Code : bd::ExportKind::Data;
            x.address = pe.header().image_base + e.rva;
        }
        iface.exports.push_back(std::move(x));
    }
    std::ranges::sort(iface.exports, {}, &bd::Export::ordinal);
    std::set<std::pair<std::string, std::variant<std::string, std::uint32_t>>> seen;
    for (const formats::pe::Import& i : pe.imports()) {
        std::string mod = i.dll;
        if (const std::size_t dot = mod.rfind('.'); dot != std::string::npos) mod.resize(dot);
        mod = text::upper(mod);
        if (i.name.starts_with('#')) seen.insert({mod, std::variant<std::string, std::uint32_t>(static_cast<std::uint32_t>(std::stoul(i.name.substr(1))))});
        else seen.insert({mod, std::variant<std::string, std::uint32_t>(i.name)});
    }
    for (const auto& [mod, what] : seen) iface.imports.push_back({mod, what});
    return iface;
}

// ---- what the 16-bit gate needs of the decompiled module -------------------------------------------------------------------------

// {name: (bytes of arguments it removes, far)} from the description's F lines, which words and where each function is.
verify::gate16::IsolatedTables kit_tables_of(const decompile::c_text::Module16& m, const stdfs::path& original, decompile::describe::Knowledge& known) {
    verify::gate16::IsolatedTables out;
    if (m.description) {
        const std::string description = fs::read_text(m.description->path);   // (the lines are views into it)
        for (const std::string_view line : text::lines(description)) {
            const std::vector<std::string_view> p = text::split(line, '\t');
            if (p.size() > 4 && p[0] == "F") {
                const std::string_view pop = p[3];
                const std::string_view digits = !pop.empty() && pop[0] == '-' ? pop.substr(1) : pop;
                const bool numeric = !digits.empty() && std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; });
                out.funcs.insert_or_assign(std::string(p[2]), verify::gate16::IsolatedTables::Function{numeric ? std::stoll(std::string(pop)) : -1, p[4].find("far") != std::string_view::npos,
                                                                                                        p.size() > 5 && p[5] == "1"});
            }
        }
    }
    out.wide.assign(m.wide.begin(), m.wide.end());   // (a set: sorted)
    for (const auto& [va, name] : m.made.by_va()) {
        const auto where = m.where.find(static_cast<std::int64_t>(va));
        if (where != m.where.end()) out.place[name] = where->second;
    }
    add_declared_wide16(out, formats::ne::Module::open_file(original), known);
    return out;
}

}  // namespace

void kit_detail::add_declared_wide16(verify::gate16::IsolatedTables& tables, const formats::ne::Module& module, decompile::describe::Knowledge& known) {
    const auto four_bytes = [&](std::string_view name) {
        const auto declared = known.declared16(name);   // (LocalLock's `void NEAR *` is two bytes)
        return declared && declared->returns.find("NEAR") == std::string::npos && decompile::describe::returns_long16(declared->returns);
    };
    std::set<std::pair<std::uint32_t, std::uint32_t>> exported;
    for (const formats::ne::Entry& e : module.entries())
        if (e.kind != formats::ne::Entry::Kind::Unused && (e.flags & 1)) exported.emplace(e.segment, e.offset);
    for (const auto& [name, place] : tables.place)   // (in the order of the names)
        if (exported.contains({static_cast<std::uint32_t>(place.seg), static_cast<std::uint32_t>(place.off)}) && std::ranges::find(tables.wide, name) == tables.wide.end() && four_bytes(name))
            tables.declared_wide.push_back(name);
    if (tables.declared_wide.empty()) return;
    const std::vector<std::string> modules = module.module_refs();
    std::set<std::string> imports;
    for (const formats::ne::Segment& s : module.segments()) {
        for (const formats::ne::Relocation& r : module.relocations(s)) {
            if (const auto* by_ordinal = std::get_if<formats::ne::ImportOrdinalRef>(&r.target); by_ordinal != nullptr && by_ordinal->module >= 1 && by_ordinal->module <= modules.size()) {
                const std::string& from = modules[by_ordinal->module - 1u];
                if (const auto name = known.export_name(from, by_ordinal->ordinal); name && four_bytes(*name)) imports.insert(std::format("{}.@{}", from, by_ordinal->ordinal));
            } else if (const auto* by_name = std::get_if<formats::ne::ImportNameRef>(&r.target); by_name != nullptr && by_name->module >= 1 && by_name->module <= modules.size()) {
                const std::string name = module.imported_name(by_name->name_offset);
                if (four_bytes(name)) imports.insert(modules[by_name->module - 1u] + "." + name);
            }
        }
    }
    tables.wide_imports.assign(imports.begin(), imports.end());
}

// The gate's tables of a 16-bit module, made by the lane's preparation (the decompiler keeps what it decompiled: asked once it is cheap).
verify::gate16::IsolatedTables LaneKit::gate_tables(const stdfs::path& original) {
    const std::shared_ptr<const verify::lanes::Kind> lane = win16_lane();
    if (!lane) throw UsageError("the 16-bit lane is not set up: nothing to say of the module for the gate");
    const stdfs::path work = scratch() / "gate16_tables" / fs::to_text(original.filename());
    const std::unique_ptr<verify::lanes::Prepared> prepared = lane->prepare(original, work);
    return kit_tables_of(*static_cast<const verify::lanes::Win16Lane::PreparedWin16&>(*prepared).module, original, impl_->environment().knowledge());
}

verify::gate16::contract16::Describer LaneKit::describer16() {
    KitEnvironment& env = impl_->environment();
    return [&env](const stdfs::path& module) {
        namespace dsc = decompile::describe;
        const fs::ScopedTempDir work("contract16");
        const dsc::NeDescription d = dsc::describe16(formats::ne::Module::open_file(module), work.path(), env.knowledge());
        verify::gate16::contract16::Described out;
        for (const auto& [segment, bytes] : d.images) out.images[static_cast<unsigned>(segment)] = bytes;
        for (const auto& [va, name] : d.names) out.names[static_cast<std::uint32_t>(va)] = name;
        out.description = text::join(d.lines, "\n");
        out.returns = [](ByteView code, std::uint32_t offset, bool far) -> std::optional<std::int64_t> {
            const dsc::Code16 segment(Bytes(code.begin(), code.end()));
            const std::int64_t pops = dsc::returns(segment, offset, 600, far ? dsc::Distance::Far : dsc::Distance::Near).pops;
            return pops < 0 ? std::nullopt : std::optional<std::int64_t>(pops);
        };
        return out;
    };
}

build::module::Services LaneKit::module_services() {
    Impl& i = *impl_;
    i.need_windows_lists();   // (the builder makes modules of Windows only)
    build::functions::FunctionBuilder& builder = i.builder();
    KitEnvironment& env = i.environment();
    base::Corpus& corpus = *i.corpus;
    const config::Config& config = i.config;
    knowledge::Knowledge& kb = i.knowledge();
    const std::shared_ptr<const verify::lanes::Kind> win16 = win16_lane();
    const std::shared_ptr<const verify::lanes::Kind> win32 = win32_lane();
    const std::shared_ptr<verify::gate16::Isolated16> gate = std::make_shared<verify::gate16::Isolated16>(isolated16_spec());
    {
        std::lock_guard hold(i.lock);
        if (!i.prober_) {
            build::assembly::Tools t;
            t.assembler = toolchain::wincompiler::assembler();
            t.linker = toolchain::wincompiler::linker();
            i.prober_ = std::make_shared<build::assembly::Prober>(t, config.state() / "assembly_probes.json");
        }
    }

    build::module::Services s;
    s.builder = &builder;
    s.cache = i.build_cache_.get();
    s.prober = i.prober_.get();
    // (the 32-bit compiler is <compilers>/msvc-2.0/BIN: the others are beside it)
    s.microsoft_compilers = config.path("period_compiler").value_or(stdfs::path()).parent_path().parent_path();
    s.cpp_of_the_time = [&i](const stdfs::path& file) -> std::vector<std::pair<std::string, std::string>> {
        if (!decompile::cpp_program::written_in_cpp(formats::pe::Image::open(file))) return {};
        const fs::ScopedEnv of_the_time("CB_CPP_BEFORE_1998", "1");
        return i.decompiler().as_c(file).class_files;
    };
    s.retail = [&corpus](std::string_view name) { return corpus.retail(name); };
    s.kind_of = [&corpus](const stdfs::path& p) -> std::optional<std::string> {
        const std::optional<base::Lane> lane = corpus.lane(p);
        if (!lane) return std::nullopt;
        switch (*lane) {
        case base::Lane::Pe: return "pe";
        case base::Lane::Ne: return "ne";
        case base::Lane::Le: return "le";
        case base::Lane::Dos: return "dos";
        }
        return std::nullopt;
    };
    s.build_folder = [state = config.state()](std::string_view name) { return state / "build" / std::string(name); };
    s.kept_as_asm_file = config.checkout_root() / "config" / "build" / "kept_as_asm.txt";
    s.prepare = [win16, win32, &corpus](const stdfs::path& file, const stdfs::path& work) {
        build::module::Prepared out;
        const std::optional<base::Lane> lane = corpus.lane(file);
        if (lane && *lane == base::Lane::Ne && win16) {
            const std::unique_ptr<verify::lanes::Prepared> p = win16->prepare(file, work);
            out.functions = p->all_keys.size();
            out.win16 = static_cast<const verify::lanes::Win16Lane::PreparedWin16&>(*p).module;
        } else if (lane && *lane == base::Lane::Pe && win32) {
            const std::unique_ptr<verify::lanes::Prepared> p = win32->prepare(file, work);
            out.functions = p->all_keys.size();
            out.win32 = std::make_shared<decompile::c_text::Compilable32>(static_cast<const verify::lanes::Win32Lane::PreparedModule&>(*p).module);
        } else {
            throw UsageError("no lane prepares " + fs::to_text(file) + " as a module to build");
        }
        return out;
    };
    s.interface_of = [&corpus](const stdfs::path& file) {
        const std::optional<base::Lane> lane = corpus.lane(file);
        return kit_interface_of(file, lane && *lane == base::Lane::Ne);
    };
    s.origins16 = [&env, work = scratch() / "origin16"](const stdfs::path& file, const std::map<std::int64_t, std::string>& by_va) {
        const formats::ne::Module ne = formats::ne::Module::open_file(file);
        const decompile::origin::Result r = decompile::origin::module16(ne, work / fs::to_text(file.filename()), env.knowledge(), &by_va);
        return r.functions;
    };
    s.functions32 = [](const stdfs::path& file) {
        std::vector<std::uint64_t> out;
        for (const std::uint32_t a : verify::lanes::Win32Lane::functions(file)) out.push_back(a);
        return out;
    };
    s.assembly32 = [work = scratch() / "assembly32"](const stdfs::path& file) {
        source::pe_writer::Listing l = source::pe_writer::listing(file, work / fs::to_text(file.filename()));
        build::module::Assembly32 out;
        out.prelude = std::move(l.prelude);
        out.imports = std::move(l.imports);
        out.lines.reserve(l.lines.size());
        for (source::pe_writer::Listing::Line& line : l.lines) out.lines.push_back({line.at, line.section, line.label, std::move(line.text)});
        return out;
    };
    s.unproven32 = [this, &corpus, &env, config](const stdfs::path& file) {
        verify::reconstruct::Kinds kinds;
        if (auto lane = win32_lane()) kinds.add(std::move(lane), verify::lanes::Win32Lane::traits());
        // (an index of the module's own: several modules are built at once, each in its process)
        const stdfs::path kept = config.state() / "build32" / "judged" / (fs::to_text(file.filename()) + "-" + corpus.sha(file).value_or("unknown").substr(0, 12));
        fs::make_dirs(kept);
        store::FunctionStore store(kept / "functions.sqlite", kept / "db");
        verify::reconstruct::Services services = reconstruct_services(kinds, store);
        if (!store::in_judge_seat())   // (only the judge records a match, in this store as in any other)
            services.judge_program = [&](const stdfs::path& module, const verify::reconstruct::Made& made, const verify::reconstruct::Services& asked) {
                return judge_in_program(config, module, made, asked, hosting_workers(), kept);
            };
        const verify::reconstruct::Outcome done = verify::reconstruct::Reconstructor(std::move(services)).run(file);
        std::map<std::uint64_t, std::string> out;
        // (C has no way to hand a method its object in ECX: the call is written as if it took none. And a function's calls through a pointer are written
        // as of C functions where they all are, else as of functions that remove their own arguments, as Windows' do)
        const auto conventions = env.knowledge().conventions(file);
        const auto written_as_c = conventions.callers_of_c_pointers();
        for (const auto& [site, call] : conventions.pointer_calls)
            if (call.object || (call.caller_removes && !written_as_c.contains(call.function)) || call.bytes < 0)
                out[static_cast<std::uint64_t>(call.function)] = call.object           ? "it calls a method that takes its object in a register"
                                                                 : call.caller_removes ? "it calls a C function through a pointer, and another that is none"
                                                                                       : "it calls through a pointer, and nothing says with how many arguments";
        for (const store::Candidate& c : store.candidates(done.sha, done.profile)) {
            const std::uint64_t at = std::stoull(c.addr, nullptr, 16);
            const std::optional<store::Verdict> verdict = c.verdict ? store::parse_verdict(*c.verdict) : std::nullopt;
            const bool same = verdict == store::Verdict::Equivalent || verdict == store::Verdict::Consistent;
            if (!same) {
                out[at] = std::string(build::module::Services::kNotSeenRight) + (c.reason.empty() ? std::string(verdict ? store::word(*verdict) : "not judged") : c.reason);
                continue;
            }
            if (c.limits.find(verify::lanes::Win32Lane::kLeaves) != std::string::npos) out.try_emplace(at, std::string(build::module::Services::kLeavesAValue));
            if (c.limits.find(verify::lanes::Win32Lane::kNoHandler) != std::string::npos) out[at] = "it has a __try, and its handler was never seen to run";
            for (const std::string_view limit : {"fault-only", "low-coverage", "truncated"})
                if (c.limits.find(limit) != std::string::npos) {
                    out[at] = std::string(build::module::Services::kTooLittleRan) + std::string(limit);
                    break;
                }
        }
        return out;
    };
    s.import_lines32 = [&env](ByteView object, const stdfs::path& file, const std::set<std::string>& used) {
        return env.import_lines(file, std::vector<std::string>(used.begin(), used.end()))(object);
    };
    s.call_export = [&i, &corpus, &kb](const stdfs::path& file, std::string_view kind, const build::definitions::Export& e, const stdfs::path& beside) -> build::module::CallOutcome {
        ArgumentSizes& sizes = i.sizes();
        if (kind == "pe") {
            emulate::emulator::Environment tracer_env;
            tracer_env.resolve = [&corpus](std::string_view name) { return corpus.resolve(name); };
            tracer_env.prototype = [&kb](std::string_view name) -> std::optional<symbols::prototypes::Prototype> {
                const symbols::prototypes::Prototype* p = symbols::prototype(kb, "win32", name);
                return p != nullptr ? std::optional<symbols::prototypes::Prototype>(*p) : std::nullopt;
            };
            emulate::emulator::Tracer tracer(std::move(tracer_env));
            emulate::emulator::TraceOptions o;
            o.args = std::vector<std::uint32_t>{0, 0, 0, 0};
            // everything of the image that is not code: the emulator maps a module's code itself and reads anything else as zeros unless given
            const formats::pe::Image pe = formats::pe::Image::open(file);
            for (const formats::pe::Section& s : pe.sections())
                if (s.raw_size != 0 && (s.characteristics & 0x20000020u) == 0 && s.raw_ptr + s.raw_size <= pe.data().size()) {
                    const ByteView raw = pe.data().subspan(s.raw_ptr, s.raw_size);
                    o.mem_init.push_back({static_cast<std::uint32_t>(pe.header().image_base + s.virtual_address), Bytes(raw.begin(), raw.end())});
                }
            o.stub_externals = true;
            // (a module that nothing says the size of: the stack is off after the call, and what follows is chance. MSNP32's exports call MPR's by number)
            std::map<std::string, std::optional<std::int64_t>> read;
            o.argc = [&](const emulate::native_trace::ImportName& n) {
                const std::optional<std::int64_t> known = sizes.argc(n.dll, n.name);
                if (known || beside.empty()) return known;
                const auto [at, is_new] = read.try_emplace(n.dll + "!" + n.name);
                if (is_new) at->second = sizes.argc_in(beside, n.dll, n.name);
                return at->second;
            };
            try {
                const emulate::Run r = tracer.recorded(fs::to_text(file), emulate::emulator::FuncSelector(std::get<std::uint64_t>(e.address)), o);
                const emulate::Register* eax = r.results.find("EAX");
                std::optional<std::int64_t> value;
                if (eax != nullptr && std::holds_alternative<std::uint64_t>(*eax)) value = static_cast<std::int64_t>(std::get<std::uint64_t>(*eax));
                return {r.ended(), value};
            } catch (const NotFoundError&) {
                throw;   // (no emulator library is not "the emulator gave up")
            } catch (const Error& ex) {   // the emulator giving up is a result too
                return {std::string("error: ") + typeid(ex).name(), std::nullopt};
            }
        }
        if (kind == "ne") {
            emulate::native_trace::Governor governor;
            emulate::windows16::Runner runner(win16_environment_of(kb, sizes, governor, file));
            emulate::windows16::ProbeOptions o;
            o.function = emulate::windows16::Ordinal{e.ordinal};
            // (zeros for more words than Windows' functions take: with none, their arguments are the sixteen bytes above the stack's start and what is past the
            // segment's end. NETDI's NDIREGQUERYVALUE pushes two of them in one `push dword [bp+14h]` and faulted there; two `push word` wrapped round)
            o.arity = 32;
            emulate::Run r = runner.recorded(file, o);
            if (r.ended() == "truncated") {   // a long loop: with room to end, there is a result to compare
                o.insn_cap = 200 * emulate::emulator::kMaxInsns;
                r = runner.recorded(file, o);
            }
            const emulate::Register* ax = r.results.find("AX");
            std::optional<std::int64_t> value;
            if (ax != nullptr && std::holds_alternative<std::uint64_t>(*ax)) value = static_cast<std::int64_t>(std::get<std::uint64_t>(*ax));
            return {r.ended(), value};
        }
        throw UnsupportedError("build/module", 0, "a module of kind " + std::string(kind) + " is not called here");
    };
    s.gate_check = [this, gate](const stdfs::path& file, const stdfs::path& folder, const std::vector<std::string>& names) {
        std::vector<build::module::GateResult> out;
        verify::gate16::Isolated16Options options;
        options.tables = gate_tables(file);
        for (const verify::gate16::Isolated16Answer& c : gate->check(file, folder, names, options)) {
            build::module::GateResult r;
            r.name = c.name;
            r.verdict = c.verdict == store::Verdict::Inconclusive ? build::module::GateResult::Verdict::Inconclusive
                        : c.verdict == store::Verdict::Divergent  ? build::module::GateResult::Verdict::Divergent
                                                                    : build::module::GateResult::Verdict::Same;
            r.why = r.verdict == build::module::GateResult::Verdict::Same ? c.why + (c.why.empty() ? "" : ", ") + c.ran : c.why;
            out.push_back(std::move(r));
        }
        return out;
    };
    // The calls as both modules' instructions make them: what is taken off the stack after each, and how much is pushed for it. (It was not wired,
    // and SETUPX.132's arguments, never taken off, went by: the check above answers a call as the description believes)
    s.gate_contract = [this](const stdfs::path& file, const stdfs::path& folder, const stdfs::path& image, const std::vector<std::string>& names) {
        return verify::gate16::contract16::mismatches(describer16(), file, folder, image, names);
    };
    s.checks_lack = [&i](bool is_16) -> std::string {
        const std::string program = fs::program_file("pcodecheck");
        emulate::pcode::LifterSet* lifters = i.lifters();
        if (lifters == nullptr) return program;
        if (lifters->get(is_16 ? emulate::pcode::Mode::X86Real16 : emulate::pcode::Mode::X86Flat32) == nullptr) return program + " (it is there, but does not start or lacks its specification)";
        return {};
    };
    s.gate_stamp = [&i, &kb] {
        ArgumentSizes& sizes = i.sizes();
        emulate::pcode::LifterSet* lifters = i.lifters();
        // (and the checker's and the runner's revisions: checker 2 names a callback passed to Windows by its function, 3 a local's address passed with DS, 4 the calls in the order made and a pointer's overlapping pair, 5 a stored far pointer to one of
        // the module's functions as that function, 6 a run again over other bytes below the frame (a local read and never set), 7 the arguments of a call that leaves them to its caller, 8 GetProcAddress answers with a function that can be called, 9-13 runs whose calls answer differently and the arguments of the functions that leave them to their caller; emulators 2 ends a run at a call that never returns, FatalExit, 4 loads any selector value as real mode did,
        // 5 only for real-mode modules; checker 61: a byte written with the value it had counts unless it was read first; checker 60: many values in the registers a function takes its arguments in, a full record judged without its memory; emulators 17: a stand-in at a segment's last byte; checker 51 and emulators 15: DOS3Call's carry, a word counted up from
        // call to call, running on past a segment's code, and places in a frame that are each build's own)
        std::string text = "gate16 checker 73, emulators 22, explorers; compiler ours";
        // (checker 73 and emulators 22: the registers DOS3Call is called with, and not only those of `int 21h`)
        // (checker 71: an import ours alone names, an export declared with four bytes that returns them and whose C does not, a record handed on ends before the saved DS and before ours' own locals)
        // (checker 70: what a call through a pointer is handed, and a text in a code segment whose address is a plain number or moved)
        // (checker 69 and emulators 21: all eight bytes of a double that is stored)
        // (checker 68: what a call is handed the address of; checker 67: every case of a jump through a table, a word with a high byte where one is read, a function named in a table of the code segment; checker 66: a byte that is compared with one from 80h on, or with another byte, is given such a one)
        // (checker 65: what lies at a place among the function's own arguments is compared only where the original can take the address of one; emulators 20: lstrlen
        // answers what a text there can have for a length)
        // (checker 64: a number is an import or one of the module's functions only where the module can have that address; a byte a call leaves in a local is one byte,
        // not two; a function's address an input holds is the build's; emulators 19: floating-point instructions with a fix-up run as they are)
        // (checker 57: the calls beside the original's, over one jump to the frame's end and with a segment pushed first thing; 58: nothing behind a pointer looks
        // like an import's address, and a text read on over the data's pointers is ended before them)
        // (and what the compiler, the assembler and the linker in this program are made of: an edit to one of them changes the program that is judged)
        for (const std::string& flag : build::functions::cflags16()) text += " " + flag;
        text += build::functions::made_by() + build::functions::linked_by();
        text += " sizes " + sizes.win16_table_text();
        text += lifters != nullptr ? " lifter " + base::cache::tool_id(lifters->config().exe) : " no lifter";
        (void)kb;
        return base::cache::key({text});
    };
    // the names of the module's placeholders, as `names <module>` lists them: an export's, a body's named once, a symbol file's, a runtime
    // library's, the same body's in another module (never one only proposed); an import by number by its exporting module's name
    s.readable_names = [&corpus, &config, &kb](const stdfs::path& file) {
        build::module::ReadableNames out;
        try {
            naming::Workbench bench(symbols::Environment{&corpus, &config});
            const symbols::names::ModuleNames named = bench.namer().of_module(file);
            for (const symbols::names::FunctionName& f : named.functions)
            {
                if (f.source != "(none)" && !f.name.starts_with("sub_") && text::is_identifier(f.name)) {
                    out.functions[text::lower(f.key)] = f.name;
                    out.sources[text::lower(f.key)] = f.source;
                }
                if (f.source != "export") continue;
                // (by the headers' spelling: a 16-bit export's name is in capitals, LZSEEK for LZSeek)
                const symbols::prototypes::Prototype* p = symbols::prototype(kb, "win16", f.name);
                if (p == nullptr) p = symbols::prototype(kb, "win16", symbols::spelling(kb, f.name));
                if (p != nullptr) {
                    std::vector<std::pair<std::string, std::string>> params;
                    for (const symbols::prototypes::Parameter& a : p->parameters) params.emplace_back(a.type, a.name);
                    std::string header = p->header;
                    // the 16-bit headers (OpenWatcom's, the Windows 1 SDK's) leave most parameters unnamed: the Windows SDK's declaration of
                    // the same function names them, where it has as many (its ANSI form for one of text: LoadString, LoadStringA); the 16-bit
                    // types stay, they say the words
                    if (std::ranges::any_of(params, [](const auto& a) { return a.second.empty(); })) {
                        const std::string proper = symbols::spelling(kb, f.name);
                        const symbols::prototypes::Prototype* sdk_proto = symbols::prototype(kb, "win64", proper);
                        if (sdk_proto == nullptr) sdk_proto = symbols::prototype(kb, "win64", proper + "A");
                        if (sdk_proto != nullptr && sdk_proto->parameters.size() == params.size()) {
                            bool filled = false;
                            for (std::size_t k = 0; k < params.size(); ++k)
                                if (params[k].second.empty() && text::is_identifier(sdk_proto->parameters[k].name)) {
                                    params[k].second = sdk_proto->parameters[k].name;
                                    filled = true;
                                }
                            if (filled) header += " (names: " + sdk_proto->header + ")";
                        }
                    }
                    out.parameters[f.name] = std::move(params);
                    out.headers[f.name] = header;
                }
            }
            for (const symbols::names::FunctionName& g : named.data)
                if (text::is_identifier(g.name)) {
                    out.globals[text::lower(g.key)] = g.name;
                    out.sources[text::lower(g.key)] = g.source;
                }
            for (const symbols::names::ImportName& i : named.imports)
                if (i.ordinal && text::is_identifier(i.name)) {
                    out.imports[{text::upper(i.module), *i.ordinal}] = i.name;
                    out.sources[std::format("{}.{}", text::upper(i.module), *i.ordinal)] = i.source;
                }
        } catch (const Error&) {   // (no symbol tables: the build's own names stay)
        }
        return out;
    };
    s.build_apart = [this](const std::string& module, const std::optional<stdfs::path>& outdir, bool call) { return build_apart(module, outdir, call); };
    s.project_build_folder = [&config](const stdfs::path& file) {
        // (a folder of this name that is not ours -- they lie on the desktop, perhaps -- is left alone)
        const stdfs::path root = config.converted_root(), named = root / file.stem();
        std::error_code ec;
        bool ours = !stdfs::exists(named, ec);
        for (const char* mark : {"project.json", "build/RECOVERY.md", "build/source/RECOVERY.md"}) ours = ours || stdfs::exists(named / mark, ec);
        return (ours ? named : root / (fs::to_text(file.stem()) + "-codebreaker")) / "build";
    };
    s.workers = [&config] { return static_cast<int>(parallel::workers(config.worker_policy())); };
    s.log = [](std::string_view line) {   // (flushed: a build's lines must show as they happen when the output goes to a file)
        std::fprintf(stdout, "%.*s\n", static_cast<int>(line.size()), line.data());
        std::fflush(stdout);
    };
    return s;
}

}  // namespace cb::engine

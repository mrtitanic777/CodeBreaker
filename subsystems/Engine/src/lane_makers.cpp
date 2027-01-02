// engine/lane_makers.cpp -- what makes the builds the lanes judge: the decompiler, the source writers and the compilers, wired (see lane_kit.hpp).
//
// The lanes ask for a build through functions they are given. Those functions are here, and only `install_lane_makers` names them, so a program that
// does not call it links none of what they use.
#include <format>
#include <mutex>
#include <set>

#include "build/module.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "decompile/c_text.hpp"
#include "decompile/decompiler.hpp"
#include "engine/decompile_many.hpp"
#include "engine/lane_kit_internal.hpp"
#include "java/production.hpp"
#include "source/console_writer.hpp"
#include "source/dos_writer.hpp"
#include "source/le_writer.hpp"

namespace cb::engine {

namespace stdfs = std::filesystem;
using namespace kit_detail;

namespace {

build::functions::Texts texts_of(const translate::l2::Made& made) {
    build::functions::Texts texts;
    for (const auto& [name, text] : made.texts()) texts[name] = text;
    return texts;
}

// One build's answer, as lines of tokens: the report, the image, the folder, and what the builds found.
int kit_build_share(const jobs::Args& args) {
    jobs::TokenReader in(fs::read_text(fs::from_text(args.at(0))));
    config::Config config = read_settings(in);
    const std::string module = in.text(), outdir = in.text();
    const bool call = in.integer() != 0;
    LaneKit kit(std::move(config));
    const build::module::ModuleBuilder builder(kit.module_services());
    build::module::BuildOptions options;
    if (!outdir.empty()) options.outdir = fs::from_text(outdir);
    options.call = call;
    options.log = [](std::string_view) {};
    const build::module::Built b = builder.build(module, options);
    jobs::TokenWriter out;
    out.text(b.report()).text(b.image ? fs::to_text(*b.image) : std::string()).text(b.folder ? fs::to_text(*b.folder) : std::string());
    const auto pairs = [&](const auto& map) {
        out.integer(static_cast<std::int64_t>(map.size()));
        for (const auto& [k, v] : map) out.text(k).text(v);
    };
    pairs(b.gated);
    pairs(b.rejected);
    out.integer(static_cast<std::int64_t>(b.placed_c.size()));
    for (const std::string& n : b.placed_c) out.text(n);
    out.integer(static_cast<std::int64_t>(b.moved_c.size()));
    for (const std::string& n : b.moved_c) out.text(n);
    fs::write_text(fs::from_text(args.at(1)), out.str());
    return 0;
}

}  // namespace

struct KitMakers {

static void win32(LaneKit& kit, verify::lanes::Win32Lane::Services& services) {
    decompile::decompiler::Decompiler& decompiler = kit.decompiler();
    build::functions::FunctionBuilder& builder = kit.builder();
    KitEnvironment& env = kit.impl_->environment();
    services.compilable = [&decompiler](const stdfs::path& module, const std::vector<decompile::c_text::Va>& functions, const stdfs::path& work) {
        return decompile::c_text::compilable32(decompiler, module, functions, work);
    };
    services.hand_on = [&env](const stdfs::path& module) {
        const std::set<decompile::c_text::Va> found = env.knowledge().conventions(module).hand_on;
        return std::vector<std::uint64_t>(found.begin(), found.end());
    };
    services.results_read = [&env](const stdfs::path& module) {
        const std::set<decompile::c_text::Va> found = env.knowledge().conventions(module).results_read;
        return std::vector<std::uint64_t>(found.begin(), found.end());
    };
    services.pointer_calls = [&env](const stdfs::path& module) {
        std::map<std::uint64_t, std::int64_t> out;
        for (const auto& [site, call] : env.knowledge().conventions(module).pointer_calls)
            if (call.bytes >= 0 && call.bytes % 4 == 0) out[static_cast<std::uint64_t>(site)] = call.caller_removes ? 0 : call.bytes / 4;
        return out;
    };
    services.build_dll = [&builder, &env, tools = services.tools, ow = kit.impl_->openwatcom()](
                             const stdfs::path& module, const decompile::c_text::Compilable32& made, const std::vector<std::string>& order, const stdfs::path& work) {
        build::functions::Texts texts;
        for (const auto& [name, text] : made.texts) texts[name] = text;
        build::functions::Build32Input input{.header = made.preamble, .texts = texts, .order = order, .outdir = work};
        for (const std::string_view flag : decompile::c_text::cflags()) input.cflags.emplace_back(flag);
        // where the functions the build lacks are jumped to: every function the module has, by the name the decompiler gives it
        const formats::pe_functions::PeCarve carve = formats::pe_functions::PeCarve::open(module);
        std::set<std::string> imported;
        for (const auto& [slot, import] : carve.imports()) imported.insert(import.name);
        const std::vector<std::uint32_t> addresses = verify::lanes::Win32Lane::functions(module);
        const std::vector<decompile::c_text::Va> starts(addresses.begin(), addresses.end());
        for (const auto& [va, name] : decompile::describe::function_names(carve.image(), starts, imported)) input.originals[name] = static_cast<std::uint64_t>(va);
        // the link lines an object file of THIS module needs for the imports its code calls: what it imports by name and by number is its own
        build::functions::Tools32 module_tools = tools;
        module_tools.import_lines = env.import_lines(module, made.imports, ow);
        return builder.build32(module_tools, input);
    };
}

static void win16(LaneKit& kit, verify::lanes::Win16LaneSpec& spec) {
    decompile::decompiler::Decompiler& decompiler = kit.decompiler();
    build::functions::FunctionBuilder& builder = kit.builder();
    const toolchain::watcom::OpenWatcom ow = kit.impl_->openwatcom();
    // the module decompiled and made compilable
    spec.compilable = [&decompiler](const stdfs::path& module, const stdfs::path& work) {
        return std::make_shared<decompile::c_text::Module16>(decompile::c_text::compilable16(decompiler, module, work, decompile::c_text::Policy::from_environment()));
    };
    // OpenWatcom's 16-bit tools
    build::functions::Tools16 tools;
    tools.wcc = {ow.tool("wcc"), ow.environment(toolchain::watcom::Target::Win16)};
    tools.wlink = ow.tool("wlink");
    tools.wasm = ow.tool("wasm");
    tools.lib_dir = ow.lib_dir(toolchain::watcom::Target::Win16);
    tools.interrupt_routines = [](const std::set<int>& vectors) {
        return decompile::c_text::interrupt_routines({vectors.begin(), vectors.end()});
    };
    spec.build_dll = [&builder, tools](const decompile::c_text::Module16& m, const stdfs::path& work, const std::map<int, Bytes>& code_images) {
        const OrderedMap<std::string, std::string> made_texts = m.made.texts();
        build::functions::Texts texts;
        for (const auto& [name, text] : made_texts) texts[name] = text;
        build::functions::Build16Input in{.header = m.made.header(), .texts = texts, .order = m.made.order(), .outdir = work};
        for (const auto& [symbol, import] : m.imports) in.imports[symbol] = {import.first, static_cast<std::uint32_t>(import.second), {}};
        for (const auto& [symbol, import] : m.named_imports) in.imports[symbol] = {import.first, 0, import.second};
        in.pascal_imports = m.pascal_imports;
        for (const auto& [seg, bytes] : m.segments) in.segments[static_cast<int>(seg)] = bytes;
        for (const auto& [va, name] : m.made.by_va()) {
            const auto where = m.where.find(static_cast<std::int64_t>(va));
            if (where == m.where.end()) continue;
            in.code_segment[name] = static_cast<int>(where->second.seg);
            in.labels[name] = std::format("{:x}:{:x}", where->second.seg, where->second.off);
        }
        for (const decompile::c_text::Interrupt& interrupt : m.interrupts) in.interrupts.insert(static_cast<int>(interrupt.vector));
        for (const auto& [seg, text] : m.code_data) in.code_data[static_cast<int>(seg)] = text;
        in.code_image = code_images;
        const build::functions::Built16 b = builder.build16(tools, in);
        verify::lanes::Win16LaneSpec::Rebuilt r;
        r.dll = b.dll;
        r.where = b.where;
        r.dropped = b.dropped;
        r.objects = b.objects;
        return r;
    };
}

static void win64(LaneKit& kit, const build::functions::X64Tools& tools, verify::lanes::Win64Lane::Services& services) {
    decompile::decompiler::Decompiler& decompiler = kit.decompiler();
    build::functions::FunctionBuilder& builder = kit.builder();
    services.compilable = [&decompiler](const stdfs::path& module, const stdfs::path& work) { return decompile::c_text::compilable_x64(decompiler, module, work); };
    services.build_dll = [&builder, tools](const decompile::c_text::ModuleX64& m, const std::vector<std::string>& order, const stdfs::path& work, std::uint64_t base) {
        // (functions of the System V convention: clang's alone to compile. Without one they are left out, and the others built as ever)
        if (!m.system_v.empty()) {
            if (const auto clang = verify::lanes::Win64Lane::find_clang(tools))
                return builder.build_x64(*clang, m.made.header(), texts_of(m.made), order, work, base, std::nullopt, m.cplusplus);
            std::vector<std::string> others;
            for (const std::string& n : order)
                if (!m.system_v.contains(n)) others.push_back(n);
            auto built = builder.build_x64(tools, m.made.header(), texts_of(m.made), others, work, base, std::nullopt, m.cplusplus);
            for (const std::string& n : m.system_v) built.dropped[n] = "its calling convention is Unix's, which needs clang (Visual Studio's installer has it)";
            return built;
        }
        return builder.build_x64(tools, m.made.header(), texts_of(m.made), order, work, base, std::nullopt, m.cplusplus);
    };
}

static void powerpc(LaneKit& kit, const build::functions::PowerPcTools& tools, verify::lanes::PowerPcLane::Services& services) {
    decompile::decompiler::Decompiler& decompiler = kit.decompiler();
    build::functions::FunctionBuilder& builder = kit.builder();
    services.compilable = [&decompiler](const stdfs::path& module, const stdfs::path& work) { return decompile::c_text::compilable_powerpc(decompiler, module, work); };
    services.build_dll = [&builder, tools](const decompile::c_text::ModulePPC& m, const std::vector<std::string>& order, const stdfs::path& work, std::uint64_t base) {
        std::vector<std::string> externs;
        for (const auto& entry : m.externs) externs.push_back(entry.first);
        return builder.build_powerpc(tools, m.made.header(), texts_of(m.made), order, externs, work, base);
    };
}

static void driver(const build::driver::Tools& tools, verify::lanes::DriverLaneSpec& spec) {
    // The driver written back as assembly source (one NASM file that assembles to the file) and built by the assembler.
    spec.writer = [](const stdfs::path& module, const stdfs::path& out_dir) {
        verify::lanes::Written w;
        fs::make_dirs(out_dir);
        const source::le_writer::Result r = source::le_writer::reconstruct(module, out_dir, {});
        w.source = r.source;
        w.linked = r.image.has_value();
        w.same = r.same;
        if (r.image) w.built = *r.image;
        if (!r.log.empty()) w.notes.push_back(r.log);
        return w;
    };
    // A source folder of the driver kit's macros built by OpenWatcom's wasm and wlink, checked against the original.
    spec.build_source = [tools](const stdfs::path& source, const stdfs::path& original, const stdfs::path& out) {
        fs::make_dirs(out);
        const build::driver::BuildResult r = build::driver::build(tools, {.source = source, .work = out, .original = original});
        verify::lanes::DriverLaneSpec::Rebuilt rebuilt;
        rebuilt.linked = r.linked;
        rebuilt.log = r.log;
        if (r.path) rebuilt.image = *r.path;
        return rebuilt;
    };
}

static verify::lanes::Writer dos(LaneKit& kit, const toolchain::watcom::OpenWatcom& ow) {
    source::dos_writer::Options options = source::dos_writer::options_for(ow, kit.config().state() / "assembly_probes.json");
    options.build_windows = [&kit](const stdfs::path& program, const stdfs::path& outdir) {   // a DOS+Windows file: its Windows module built whole
        source::dos_writer::WindowsBuild w;
        try {
            const build::module::ModuleBuilder builder(kit.module_services());
            build::module::BuildOptions build_options;
            build_options.outdir = outdir / "windows";
            build_options.log = [](std::string_view) {};
            const build::module::Built b = builder.build(fs::to_text(program), build_options);
            w.linked = b.linked();
            w.functions = b.functions;
            std::set<std::string> stand_ins(b.absent.begin(), b.absent.end());
            for (const auto& [name, why] : b.rejected) stand_ins.insert(name);
            w.stand_ins.assign(stand_ins.begin(), stand_ins.end());
            w.undefined = b.undefined;
            for (const auto& x : b.imports_extra) w.extra_imports.push_back(x.module + "." + x.text());
            w.ran = b.ran.size();
            for (const build::module::RanExport& r : b.ran) w.ran_same += r.same;
            w.error = b.error;
        } catch (const Error& e) {
            w.error = e.what();
        }
        return w;
    };
    return [options](const stdfs::path& module, const stdfs::path& out) {
        verify::lanes::Written w;
        fs::make_dirs(out);
        const source::dos_writer::Result r = source::dos_writer::reconstruct(module, out, options);
        if (!r.sources.empty()) w.source = r.sources.front();
        for (const auto& [address, f] : r.functions) w.functions[address] = f.name;
        w.linked = r.linked;
        w.same = r.same;
        w.notes = r.notes;
        if (r.image) w.built = *r.image;
        return w;
    };
}

static verify::lanes::JavaLane::Convert java(const config::Config& config, const java::JavaData& data) {
    // One conversion at a time: an assembly shares its profile sets and project hooks between conversions.
    // It is made by the first: a download unpacks the Java data then (base/shipped.hpp), not for every check of something else.
    struct Turn {
        std::mutex lock;
        std::unique_ptr<java::assembly::Assembly> assembly;
    };
    return [config, data, turn = std::make_shared<Turn>()](const stdfs::path& java_dir, const stdfs::path& out_dir) {
        std::lock_guard hold(turn->lock);
        if (!turn->assembly) turn->assembly = java::production::make_assembly(config, data);
        return turn->assembly->converter(std::string(verify::lanes::JavaLane::kCppStandard))(java_dir, out_dir);
    };
}

static source::image_writer::Written console(std::string_view console, const stdfs::path& module, const stdfs::path& out) {
    return source::console_writer::reconstruct(console, module, out);
}

static std::map<std::string, std::pair<std::string, std::string>> identify(LaneKit& kit, const stdfs::path& module) {
    return kit.impl_->environment().identify(module);
}

static void workers(jobs::WorkerKinds& kinds) {
    kinds.add("lane-build", kit_build_share);
    decompile_many::register_worker_kind(kinds);   // (it decompiles: the judge must not have it)
}

};

void install_lane_makers() {
    static constexpr LaneMakers makers{KitMakers::win32, KitMakers::win16, KitMakers::win64,   KitMakers::powerpc,  KitMakers::driver,
                                       KitMakers::dos,   KitMakers::java,  KitMakers::console, KitMakers::identify, KitMakers::workers};
    set_lane_makers(makers);
}

}  // namespace cb::engine

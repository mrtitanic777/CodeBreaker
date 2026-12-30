// recompile/command.cpp -- see command.hpp.
#include "recompile/command.hpp"

#include <algorithm>
#include <memory>
#include <mutex>

#include <nlohmann/json.hpp>

#include "base/shipped.hpp"
#include "platforms/converted.hpp"
#include "core/cli.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/log.hpp"
#include "core/parallel.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"
#include "decompile/vmx128.hpp"
#include "formats/x360_module_image.hpp"
#include "formats/xex.hpp"
#include "formats/xex_imports.hpp"
#include "recompile/disassemble.hpp"
#include "recompile/driver.hpp"
#include "recompile/import_names.hpp"
#include "recompile/standalone.hpp"
#include "recompile/title.hpp"
#include "recompile/title_config.hpp"
#include "recompile/xenon.hpp"

namespace cb::recompile::command {

namespace {

namespace pi = formats::powerpc_image;
namespace stdfs = std::filesystem;
namespace rcfg = cb::recompile::config;

formats::xex::Tools xex_tools(const cb::config::Config& config) {
    formats::xex::Tools tools;
    tools.unpacked_dir = config.state() / "unpacked" / "xex";
    return tools;
}

stdfs::path converted_root(const cb::config::Config& config) { return config.converted_root(); }

xenon::Config xenon_config(const cb::config::Config& config) {
    xenon::Config c;
    c.checkout_root = config.checkout_root();
    c.state_dir = config.state();
    c.visual_studio = config.path("visual_studio");
    c.ppc_binutils = config.path("ppc_binutils");
    return c;
}

// The functions a module exports (its XEX security info's export table: {+0x20 high half of the addresses, +0x24 count, +0x28
// ordinal base, +0x2C offsets}, an address being (high << 16) + offset, 0 for none). Other modules call them through pointers the
// export lookup hands out, so nothing in the image need call them, and a leaf function has no .pdata entry either.
std::vector<std::uint32_t> exported_functions(const stdfs::path& basic, const pi::Image& image) {
    std::vector<std::uint32_t> out;
    if (!formats::xex::probe(basic)) return out;
    try {
        const std::optional<std::uint32_t> table = formats::xex::read_header(basic).export_table;
        if (!table) return out;
        const auto word = [&image](std::uint32_t at) -> std::optional<std::uint32_t> {
            const ByteView b = image.bytes_at(at, 4);
            if (b.size() < 4) return std::nullopt;
            return (static_cast<std::uint32_t>(b[0]) << 24) | (static_cast<std::uint32_t>(b[1]) << 16) | (static_cast<std::uint32_t>(b[2]) << 8) | b[3];
        };
        const std::optional<std::uint32_t> high = word(*table + 0x20), count = word(*table + 0x24);
        if (!high || !count || *count > 0x10000) return out;
        for (std::uint32_t i = 0; i < *count; ++i) {
            const std::optional<std::uint32_t> offset = word(*table + 0x2C + i * 4);
            if (!offset || *offset == 0 || (*offset & 3) != 0) continue;
            const std::uint32_t address = (*high << 16) + *offset;
            if (address >= image.code_begin() && address < image.code_end()) out.push_back(address);   // a data export is no function
        }
    } catch (const Error&) {   // a module without a readable export table has no exports to add
    }
    return out;
}

// The recompiler's tool chain for a title's project.
x360project::Recompiler make_recompiler(const Environment& environment, xenon::Xenon& tool) {
    const cb::config::Config& config = environment.config;
    x360project::Recompiler r;
    try {
        r.visual_studio = tool.visual_studio();
    } catch (const ToolError&) {   // the Build script names it; a title can still be recompiled without
    }
    r.codebreaker = shipped::xbox360_root(config.checkout_root(), config.state());
    r.runtime = x360project::choose_runtime(config.path("xbox360_runtime"), r.codebreaker);
    r.write_basic = [&environment](const stdfs::path& xex, const stdfs::path& out) {
        formats::xex::write_basic(xex_tools(environment.config), xex, out);
    };
    r.module_image = [](const stdfs::path& xex) { return formats::x360image::from_xex_bytes(fs::read_file(xex)); };
    r.write_switch_tables = [&environment](const stdfs::path& file, const stdfs::path& basic, const std::optional<std::string>& analysed) {
        const pi::Image image = read_image(basic, environment);
        const rcfg::WrittenTables written = rcfg::write_switch_tables(file, code_image(image), analysed);
        return x360project::Recompiler::SwitchTables{written.found, written.added};
    };
    r.make_config = [&environment](const stdfs::path& basic, std::string_view out_dir, std::string_view switch_tables, std::string_view file_path) {
        const pi::Image image = read_image(basic, environment);
        disassemble::Disassembler dis(vector_decoder());
        rcfg::Title title = config_title(image);
        title.seeds = exported_functions(basic, image);
        rcfg::MakeOptions options;
        options.out_dir = std::string(out_dir);
        options.switch_tables = std::string(switch_tables);
        options.file_path = std::string(file_path);
        return rcfg::make(title, dis, basic, options);
    };
    r.savegprlr_14_address = [&environment](const stdfs::path& basic) -> std::uint32_t {
        const pi::Image image = read_image(basic, environment);
        disassemble::Disassembler dis(vector_decoder());
        const rcfg::Addresses helpers = rcfg::helpers(config_title(image), dis);
        const auto at = helpers.find("savegprlr_14_address");
        return at == helpers.end() ? 0 : at->second;
    };
    // A module the title ships is a program to translate when its image has code and an exception table (.pdata: the runtime and
    // the recompiler's function finder both need one), is not managed code (an IL assembly: its PE has a CLR header, data
    // directory 14, and its "code" is not PowerPC) and is more than a resource stub.
    r.has_native_code = [&environment](const stdfs::path& basic) {
        try {
            const pi::Image image = read_image(basic, environment);
            if (!image.has_code() || image.extents().empty()) return false;
            // The resource modules of a managed title (every .NET assembly and .nlp table of Terraria is one) carry the same small
            // native stub: nothing in it to translate or to export. A real program is larger or exports something.
            constexpr std::uint32_t kStubCode = 32 * 1024;
            const bool exports = std::ranges::any_of(image.sections(), [](const pi::Section& s) { return s.name == ".edata"; });
            if (image.code_end() - image.code_begin() < kStubCode && !exports) return false;
            const ByteView dos = image.bytes_at(image.base(), 0x40);
            if (dos.size() < 0x40) return true;
            const auto le32 = [](ByteView b, std::size_t at) { return static_cast<std::uint32_t>(b[at]) | (static_cast<std::uint32_t>(b[at + 1]) << 8) | (static_cast<std::uint32_t>(b[at + 2]) << 16) | (static_cast<std::uint32_t>(b[at + 3]) << 24); };
            const ByteView pe = image.bytes_at(image.base() + le32(dos, 0x3C), 0x18 + 0x60 + 15 * 8);
            // PE signature, 20-byte file header, optional header: 96 bytes of fields (PE32), then the data directories
            constexpr std::size_t kClrDirectory = 0x18 + 0x60 + 14 * 8;
            return !(pe.size() >= kClrDirectory + 8 && le32(pe, kClrDirectory) != 0);
        } catch (const Error&) {
            return false;
        }
    };
    return r;
}

}  // namespace

pi::Image read_image(const stdfs::path& file, const Environment& environment) {
    return formats::xex::probe(file) ? pi::Image::read_xex(xex_tools(environment.config), file) : pi::Image::read(file);
}

discover::Image discovery_image(const pi::Image& image) {
    discover::Image out;
    out.code_begin = image.code_begin();
    out.code_end = image.code_end();
    out.entry = image.entry();
    const ByteView code = image.bytes_at(out.code_begin, out.code_end - out.code_begin);
    out.code.assign(code.begin(), code.end());
    for (const pi::Section& section : image.sections()) {
        const ByteView bytes = image.bytes_at(section.va, section.size);
        out.sections.push_back({section.name, section.va, section.characteristics, Bytes(bytes.begin(), bytes.end())});
    }
    for (const auto& [start, extent] : image.extents()) out.extents[start] = extent.size;
    for (const auto& [address, name] : image.imports()) out.imports.insert(address);
    return out;
}

switches::CodeImage code_image(const pi::Image& image) {
    switches::CodeImage out;
    out.base = image.base();
    const std::uint32_t hi = image.code_end();
    const ByteView data = image.bytes_at(image.base(), hi - image.base());
    out.data.assign(data.begin(), data.end());
    out.code_begin = image.code_begin();
    out.code_end = hi;
    for (const auto& [start, extent] : image.extents()) out.functions.push_back({start, start + extent.size});
    std::sort(out.functions.begin(), out.functions.end(), [](const auto& a, const auto& b) { return a.begin < b.begin; });
    return out;
}

rcfg::Title config_title(const pi::Image& image) {
    rcfg::Title title;
    title.image = discovery_image(image);
    for (const auto& [address, name] : image.run_names()) title.run_names[address] = name;
    return title;
}

namespace {

// The title as the one recompiler reads it (recompile/driver): config_title's, with the module's exports, its memory as loaded and its
// import records (each thunk named as the runtime names its __imp__ function).
rcfg::Title driver_title(const stdfs::path& basic, const pi::Image& image) {
    rcfg::Title title = config_title(image);
    title.seeds = exported_functions(basic, image);
    title.base = image.base();
    if (image.memory_layout()) {
        const ByteView file = image.file();
        title.memory.assign(file.begin(), file.end());
    } else {   // (a file laid out by sections: each where it loads)
        std::uint64_t end = image.base();
        for (const pi::Section& s : image.sections()) end = std::max<std::uint64_t>(end, std::uint64_t{s.va} + s.size);
        // (an .xex's basefile is as long as the image is in memory: its last page goes on past the last section, and the runtime holds
        // the module it loads against this size)
        if (formats::xex::probe(basic)) end = std::max<std::uint64_t>(end, std::uint64_t{image.base()} + image.file().size());
        title.memory.assign(static_cast<std::size_t>(end - image.base()), 0);
        for (const pi::Section& s : image.sections()) {
            const ByteView bytes = image.bytes_at(s.va, s.size);
            std::copy(bytes.begin(), bytes.end(), title.memory.begin() + static_cast<std::ptrdiff_t>(s.va - image.base()));
        }
    }
    if (formats::xex::probe(basic)) {
        for (const formats::xex_imports::Import& i : formats::xex_imports::imports(fs::read_file(basic), image, {})) {
            if (i.slot) title.imports.push_back({*i.slot, false, {}});
            if (i.thunk) title.imports.push_back({*i.thunk, true, import_symbol(i.library, i.ordinal)});
        }
    }
    return title;
}

// A module (`basic`, any form of .xex) as the one recompiler writes it, into `out`: the p-code translator on `sla`, counting into
// `counted`, with the switch tables of the file `switch_tables` (none when empty). -> what it had to say, a line each.
std::vector<std::string> write_module(const Environment& environment, const stdfs::path& sla, const stdfs::path& context_header,
                                      const std::shared_ptr<xenon::Translation>& counted, const stdfs::path& basic, const stdfs::path& switch_tables,
                                      const stdfs::path& out, const std::string& suffix, bool suffix_function_names) {
    const pi::Image image = read_image(basic, environment);
    const rcfg::Title title = driver_title(basic, image);
    disassemble::Disassembler dis(vector_decoder());
    driver::Options options;
    if (!switch_tables.empty()) options.switches = rcfg::parse_switch_entries(fs::read_text(switch_tables), fs::to_text(switch_tables));
    options.context_header = text::replace_all(fs::read_text(context_header), "\r\n", "\n");   // (as a text-mode read gives it)
    options.symbol_suffix = suffix;
    options.suffix_function_names = suffix_function_names;
    driver::Written written = driver::write_program(title, dis, options, xenon::pcode_workers(sla, counted));
    for (const emit::File& f : written.files) fs::write_text(out / fs::from_text(f.name), f.text);
    return std::move(written.log);
}

// The one recompiler's program writer for `recompile-project`: the p-code translator on `sla`, counting into `counted`.
x360project::Recompiler::WriteProgram pcode_program(const Environment& environment, stdfs::path sla, stdfs::path context_header,
                                                    std::shared_ptr<xenon::Translation> counted) {
    return [&environment, sla = std::move(sla), context_header = std::move(context_header), counted = std::move(counted)](
               const stdfs::path& basic, const stdfs::path& switch_tables, const stdfs::path& out, const std::string& suffix) {
        std::string log;
        for (const std::string& line : write_module(environment, sla, context_header, counted, basic, switch_tables, out, suffix, !suffix.empty()))
            log += line + "\n";
        return log;
    };
}

}  // namespace

disassemble::VectorDecoder vector_decoder() {
    return [](std::uint32_t word) -> std::optional<std::pair<std::string, std::string>> {
        if (const auto decoded = decompile::vmx128::decode(word)) return std::make_pair(decoded->mnemonic, decoded->operands);
        return std::nullopt;
    };
}

namespace {

// What `recompile` needs of the one recompiler besides the image: the Xenon's SLEIGH description, and the runtime's context header
// (ppc_context.h) the output is written against and checked with.
struct PcodeKit {
    stdfs::path sla;
    stdfs::path context_header;
};

PcodeKit pcode_kit(const cb::config::Config& config, const xenon::Xenon& tool) {
    PcodeKit kit;
    (void)config;
    kit.sla = tool.sla();
    kit.context_header = tool.context_header();
    return kit;
}

// The runtime's context header as the program's own copy has it (LF, as a text-mode read gives it).
std::string context_header_text(const PcodeKit& kit) { return text::replace_all(fs::read_text(kit.context_header), "\r\n", "\n"); }

// Whether the files of `folder` compile with clang-cl, as the runtime's projects do (the Visual Studio install, its environment).
standalone::CompileCheck compile_check(xenon::Xenon& tool, const stdfs::path& folder, std::span<const std::string> files, unsigned jobs) {
    try {
        const standalone::Compiler compiler{tool.clang_cl(), tool.msvc_env(), tool.simde_dir()};
        return standalone::check_compiles(folder, files, compiler, jobs);
    } catch (const ToolError& e) {   // (no Visual Studio, or no clang-cl in it: nothing to check with)
        return {std::nullopt, e.what()};
    }
}

// `--check`'s report; the exit code (0: it compiles, 1: it does not or there is nothing to say).
int report_check(const standalone::CompileCheck& check) {
    if (check.compiles.value_or(false)) out("compiles\n");
    else if (check.compiles) out("does not compile:\n{}\n", check.message);
    else out("{}\n", check.message);
    return check.compiles.value_or(false) ? 0 : 1;
}

// `codebreaker recompile --runtime FOLDER`
int write_runtime(const std::string& folder, const PcodeKit& kit) {
    for (const emit::File& f : standalone::runtime_files(context_header_text(kit))) fs::write_text(fs::from_text(folder) / fs::from_text(f.name), f.text);
    out("wrote the runtime's headers to {}\n", folder);
    return 0;
}

// `codebreaker recompile <image> --at ADDR`: one function, as a file of its own.
int recompile_function(const cli::Args& a, const pi::Image& image, const PcodeKit& kit, xenon::Xenon& tool, const std::optional<stdfs::path>& file) {
    const std::uint32_t at = *a.integer<std::uint32_t>("--at");
    const std::uint32_t size = a.integer<std::uint32_t>("--size").value_or(0x100);
    if (at < image.code_begin() || at - image.code_begin() > image.code_end() - image.code_begin()) throw UsageError(std::format("0x{:08X} is not in the code", at));
    const std::uint32_t room = image.code_end() - at;
    const ByteView code = image.bytes_at(at, std::min<std::uint64_t>(std::uint64_t{size} + 4, room));   // (a word more: the one after the function)
    const pcode_emit::Translator translator(kit.sla);
    const driver::WordDecoder decode = driver::sleigh_words(translator);
    const auto counts = std::make_shared<standalone::Counts>();
    const standalone::One one = standalone::write_one(
        at, code, size, standalone::trapping(xenon::pcode_translator(translator, std::make_shared<xenon::Translation>()), decode, counts), decode);
    if (file) fs::write_text(*file, one.text);
    out("sub_{:08X}: {}/{} instructions translated, {} not, {} labels, {} calls\n", at, counts->translated, counts->instructions, counts->declined, one.labels,
        one.called.size());
    if (!a.flag("--check")) return 0;
    fs::ScopedTempDir dir("cb-recompile");
    for (const emit::File& f : standalone::runtime_files(context_header_text(kit))) fs::write_text(dir.path() / fs::from_text(f.name), f.text);
    fs::write_text(dir.path() / "f.cpp", one.text);
    return report_check(compile_check(tool, dir.path(), std::vector<std::string>{"f.cpp"}, 1));
}

// `codebreaker recompile <image> --all`: the program, as `recompile-project` writes it (recompile/driver).
int recompile_program(const cli::Args& a, const stdfs::path& binary, const pi::Image& image, const Environment& environment, const PcodeKit& kit,
                      xenon::Xenon& tool, const std::optional<stdfs::path>& folder) {
    const cb::config::Config& config = environment.config;
    const rcfg::Title title = driver_title(binary, image);
    driver::Options options;
    const switches::Found found = switches::find(code_image(image));
    options.switches = rcfg::parse_switch_entries(switches::format_file(found.tables), "the switch tables");
    options.context_header = context_header_text(kit);
    if (const auto limit = a.integer<std::size_t>("--limit")) options.limit = *limit;
    const pcode_emit::Translator translator(kit.sla);
    const driver::WordDecoder decode = driver::sleigh_words(translator);
    const auto counts = std::make_shared<standalone::Counts>();
    disassemble::Disassembler dis(vector_decoder());
    const driver::Written written = driver::write_program(
        title, dis, options, standalone::trapping(xenon::pcode_translator(translator, std::make_shared<xenon::Translation>()), decode, counts), decode);
    out("{} functions, {}/{} instructions translated ({:.1f}%), {} not\n", written.functions, counts->translated, counts->instructions,
        100.0 * static_cast<double>(counts->translated) / static_cast<double>(std::max<std::size_t>(1, counts->instructions)), counts->declined);

    // -o names the folder; without it the program goes into the binary's project folder
    store::converted::Store store(converted_root(config));
    std::optional<store::converted::Project> project;
    stdfs::path target;
    if (folder) {
        target = *folder;
    } else {
        project = store.project(binary);
        target = project->src() / "recompile";
    }
    fs::make_dirs(target);
    std::vector<std::string> sources;
    for (const emit::File& f : written.files) {
        fs::write_text(target / fs::from_text(f.name), f.text);
        if (f.name.ends_with(".cpp")) sources.push_back(f.name);
    }
    if (project) project->record("recompile", {target}, "every function as C++ on the Xbox 360 runtime's context (the p-code translator), with its headers and function table");
    out("wrote {} files to {}\n", written.files.size(), fs::to_text(target));
    if (!a.flag("--check")) return 0;
    const unsigned jobs = a.integer<unsigned>("--jobs").value_or(static_cast<unsigned>(parallel::workers()));
    return report_check(compile_check(tool, target, sources, jobs));
}

}  // namespace

int recompile(std::span<const std::string> args, const Environment& environment) {
    const cb::config::Config& config = environment.config;
    xenon::Xenon tool(xenon_config(config));
    const PcodeKit kit = pcode_kit(config, tool);
    const cli::Command command{
        "recompile",
        "Xbox 360 PowerPC recompiled to C++ that runs on a PC (the p-code translator)",
        {cli::Positional{"image", "a PowerPC image or an .xex (not needed with --runtime)", /*required=*/false},
         cli::Option{"--all", "", "recompile every function"},
         cli::Option{"--at", "", "recompile the function at this address", cli::Arg::Value, "ADDR"},
         cli::Option{"--size", "", "its size", cli::Arg::Value, "N", "0x100"},
         cli::Option{"--out", "-o", "--all: write the program's files into this folder (without it: the binary's project folder); --at: write the C++ to this file", cli::Arg::Value, "PATH"},
         cli::Option{"--limit", "", "--all: only the first N functions", cli::Arg::Value, "N"},
         cli::Option{"--jobs", "-j", "--check: compile this many files at a time", cli::Arg::Value, "N"},
         cli::Option{"--check", "", "compile the output with clang-cl against the runtime's ppc_context.h (exit 1 when it does not)"},
         cli::Option{"--runtime", "", "write the runtime's headers (ppc_config.h, ppc_context.h, ppc_recomp_shared.h) into this folder and stop", cli::Arg::Value, "FOLDER"}},
        [&](const cli::Args& a) -> int {
            if (const std::optional<std::string> folder = a.value("--runtime")) return write_runtime(*folder, kit);
            const std::optional<std::string> image_arg = a.value("image");
            if (!image_arg) throw UsageError("an image is needed (or --runtime)");
            const stdfs::path binary = fs::from_text(*image_arg);
            const std::optional<stdfs::path> out_path = a.value("--out") ? std::optional<stdfs::path>(fs::from_text(*a.value("--out"))) : std::nullopt;
            if (!a.flag("--all") && !a.value("--at")) throw UsageError("--all, or --at ADDR, says what to recompile");
            const pi::Image image = read_image(binary, environment);
            return a.flag("--all") ? recompile_program(a, binary, image, environment, kit, tool, out_path) : recompile_function(a, image, kit, tool, out_path);
        },
        {}, {}, {}};
    const cli::Cli program("codebreaker", {command});
    std::vector<std::string> line = {"recompile"};
    line.insert(line.end(), args.begin(), args.end());
    try {
        return program.run(line);
    } catch (const UsageError& e) {   // (the command was misused: say so, exit 2)
        cb::err("{}\n", e.what());
        return 2;
    }
}

x360project::BuildResult build_project(const stdfs::path& folder, const Environment& environment, const x360project::OnLine& on_line) {
    x360project::BuildResult cannot;
    cannot.no_tools = true;
    if (!sys::kWindows) {
        cannot.why = "An Xbox 360 game is built on Windows.";
        return cannot;
    }
    const cb::config::Config& config = environment.config;
    const stdfs::path own = shipped::xbox360_root(config.checkout_root(), config.state());   // (put right after an update)
    if (const auto problem = x360project::runtime_problem(x360project::choose_runtime(config.path("xbox360_runtime"), own))) {
        cannot.why = *problem;
        return cannot;
    }
    for (const stdfs::directory_entry& entry : stdfs::directory_iterator(folder)) {
        const std::string file = fs::to_text(entry.path().filename());
        if (!file.starts_with("Build-") || !file.ends_with(".bat")) continue;
        return x360project::build(folder, file.substr(6, file.size() - 10), static_cast<unsigned>(parallel::workers()), on_line);
    }
    throw Error("no Build- script in " + fs::to_text(folder));
}

int recompile_project(std::span<const std::string> args, const Environment& environment) {
    return recompile_project(args, environment, [](std::string_view line) { out("{}\n", line); });
}

int recompile_project(std::span<const std::string> args, const Environment& environment, const std::function<void(std::string_view)>& say) {
    const cb::config::Config& config = environment.config;
    xenon::Xenon tool(xenon_config(config));
    project::CommandHooks hooks{.recompiler = {}, .locate_title = {}, .store = store::converted::Store(converted_root(config))};
    hooks.recompiler = make_recompiler(environment, tool);
    hooks.pcode_program = [&environment, sla = tool.sla(), header = tool.context_header()](std::shared_ptr<xenon::Translation> counted) {
        return pcode_program(environment, sla, header, std::move(counted));
    };
    hooks.locate_title = [](const stdfs::path& path) -> std::optional<project::TitleFiles> {
        std::optional<title::Title> found = title::locate(path);
        if (!found) return std::nullopt;
        auto shared = std::make_shared<title::Title>(std::move(*found));
        project::TitleFiles files;
        files.name = shared->name();
        files.source = fs::to_text(shared->source());
        files.xex = shared->read_xex();
        files.unpack = [shared](const stdfs::path& folder) { return shared->unpack(folder); };
        return files;
    };
    return project::run_command(hooks, args, say);
}

namespace {

// `codebreaker xenon-recompile <config.toml>`: a title configuration in XenonRecomp's TOML (recompile/title_config: the Dashboard's
// modules) through the one recompiler, into a fresh folder, then into its out_directory_path only the files that changed.
void recompile_config(const stdfs::path& toml, const Environment& environment, xenon::Xenon& tool) {
    const title_config::TitleConfig c = title_config::read(toml);
    fs::make_dirs(c.out_directory.parent_path());
    fs::ScopedTempDir tmp("recompile", c.out_directory.parent_path());
    // a patched module: the patch applied first (kept at patched_file_path when the configuration names one)
    stdfs::path module = c.file;
    if (c.patch || c.patched) {
        const Bytes bytes = title_config::module_bytes(c);
        if (c.patched) {
            module = *c.patched;
        } else {
            module = tmp.path() / "patched.xex";
            fs::write_file(module, bytes);
        }
    }
    const pi::Image image = read_image(module, environment);
    const rcfg::Title title = driver_title(module, image);
    std::vector<rcfg::SwitchEntry> switches;
    if (c.switch_tables) switches = rcfg::parse_switch_entries(fs::read_text(*c.switch_tables), fs::to_text(*c.switch_tables));
    const PcodeKit kit = pcode_kit(environment.config, tool);
    const driver::Options options = title_config::options(c, std::move(switches), context_header_text(kit));
    disassemble::Disassembler dis(vector_decoder());
    const auto counted = std::make_shared<xenon::Translation>();
    const driver::Written written = [&] {
        try {
            return driver::write_program(title, dis, options, xenon::pcode_workers(kit.sla, counted));
        } catch (const ToolError& e) {
            // why the translator declined (the instruction and its reason), with the word the driver names
            std::string why;
            for (const auto& [what, n] : counted->declined_by) why += std::format("; {}", what);
            throw Error(e.what() + why);
        }
    }();
    const stdfs::path fresh = tmp.path() / "ppc";
    fs::make_dirs(fresh);
    for (const emit::File& f : written.files) fs::write_text(fresh / fs::from_text(f.name), f.text);
    const xenon::SyncResult result = xenon::sync_written(fresh, c.out_directory);
    // the log: the analysis's counts, then the warnings (only those counted, as XenonRecomp counted its warning lines)
    std::size_t warnings = 0;
    for (const std::string& line : written.log) {
        out("{}\n", line);
        if (!line.starts_with("analysis: ")) ++warnings;
    }
    out("{} functions; {} files generated, {} changed, {} stale removed{}; {} warning lines\n", written.functions, result.generated, result.changed,
        result.stale.size(), result.stale.empty() ? std::string() : ": " + text::join(result.stale, " "), warnings);
}

}  // namespace

int xenon_recompile(std::span<const std::string> args, const Environment& environment) {
    const bool help = args.size() == 1 && (args[0] == "--help" || args[0] == "-h");
    if (args.size() != 1 || help) {
        out("usage: codebreaker xenon-recompile <config.toml>\n");
        return help ? kExitOk : kExitUsage;
    }
    xenon::Xenon tool(xenon_config(environment.config));
    try {
        recompile_config(fs::from_text(args[0]), environment, tool);
    } catch (const UsageError& e) {
        out("{}\n", e.what());
        return kExitUsage;
    } catch (const Error& e) {
        out("{}\n", e.what());
        return kExitFailed;
    }
    return kExitOk;
}

Runner recompile_runner(const Environment& environment) {
    return [environment](std::span<const std::string> args) { return recompile(args, environment); };
}
Runner recompile_project_runner(const Environment& environment) {
    return [environment](std::span<const std::string> args) { return recompile_project(args, environment); };
}
Runner xenon_recompile_runner(const Environment& environment) {
    return [environment](std::span<const std::string> args) { return xenon_recompile(args, environment); };
}

}  // namespace cb::recompile::command

// cb-unity: alone (helpers named for what they do here)
// port/port_command.cpp -- see port_command.hpp.
#include "port/port_command.hpp"

#include <algorithm>
#include <format>
#include <system_error>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/log.hpp"
#include "core/parallel.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"
#include "port/port_program.hpp"
#include "port/sanitize_run.hpp"
#include "port/tool_report.hpp"
#include "port/tool_tree.hpp"

namespace cb::port::tool {

namespace stdfs = std::filesystem;

namespace {

// The old runtime: what the passes read of it, and what only the command does.
struct Runtime {
    pre_ansi::Profile profile;
    RuntimeWays ways;
    OrderedMap<std::string, std::string> notes;   // what may differ: topic -> text
    int int_bits = 16;
    bool char_signed = false;
    bool c_underscore = true;
};

bool flag(const Json& doc, const char* key, bool otherwise) {
    const auto it = doc.find(key);
    return it != doc.end() && it->is_boolean() ? it->get<bool>() : otherwise;
}

Runtime runtime_named(const stdfs::path& folder, const std::string& name) {
    const stdfs::path file = folder / fs::from_text(name + ".json");
    if (!stdfs::is_regular_file(file)) {
        std::vector<std::string> there;
        for (const stdfs::directory_entry& e : stdfs::directory_iterator(folder)) there.push_back(fs::to_text(e.path().stem()));
        std::sort(there.begin(), there.end());
        throw UsageError("port: no runtime is called " + name + "; there are " + text::join(there, ", "));
    }
    Runtime r;
    r.profile = pre_ansi::Profile::load(fs::to_text(file));
    const Json doc = json::load(file);
    r.ways.profile_name = r.profile.name;
    r.ways.text_mode = flag(doc, "text_mode", false);
    r.ways.exit_status = flag(doc, "exit_status", true);
    r.char_signed = flag(doc, "char_signed", false);
    r.c_underscore = flag(doc, "c_underscore", true);
    if (const auto w = doc.find("widths"); w != doc.end() && w->is_object()) r.int_bits = w->value("int", 16);
    if (const auto n = doc.find("notes"); n != doc.end() && n->is_object())
        for (const auto& [topic, text] : n->items())
            if (text.is_string()) r.notes.insert_or_assign(topic, text.get<std::string>());
    return r;
}

// BINMODE.OBJ linked first (project.json's first_objects): every file binary by default.
void heed_first_objects(Runtime& runtime, const stdfs::path& source) {
    for (const stdfs::path& file : {source / "project.json", source / "src" / "project.json"}) {
        if (!stdfs::is_regular_file(file)) continue;
        const Json doc = json::load(file);
        const auto firsts = doc.find("first_objects");
        if (firsts == doc.end() || !firsts->is_array()) continue;
        for (const Json& object : *firsts) {
            if (!object.is_string()) continue;
            const std::string path = object.get<std::string>();
            if (text::upper(path.substr(path.find_last_of("/\\") + 1)) != "BINMODE.OBJ") continue;
            runtime.ways.console_text = runtime.ways.text_mode;
            runtime.ways.text_mode = false;
            runtime.notes.insert_or_assign("binmode", "linked with BINMODE.OBJ: files open binary by default (no \\r\\n for \\n), so here");
        }
    }
}

OrderedMap<std::string, std::string> member_types(const std::optional<stdfs::path>& file) {
    OrderedMap<std::string, std::string> members;
    if (!file) return members;
    const Json doc = json::load(*file);
    if (const auto it = doc.find("members"); it != doc.end() && it->is_object())
        for (const auto& [member, type] : it->items())
            if (type.is_string()) members.insert_or_assign(member, type.get<std::string>());
    return members;
}

struct Chosen {
    std::string name;
    const Compiler* spec = nullptr;
    std::optional<stdfs::path> cc;
};

Chosen choose_compiler(const Compilers& compilers, const Options& options) {
    const std::vector<std::string> names = options.compiler.empty() ? std::vector<std::string>{"gcc", "clang", "msvc"} : std::vector<std::string>{options.compiler};
    Chosen first;
    for (const std::string& name : names) {
        const auto it = compilers.find(name);
        if (it == compilers.end() || it->second.build.empty()) throw UsageError("port: no compiler is called " + name);
        Chosen c{name, &it->second, find_compiler(it->second.find, options.cc)};
        if (c.cc) return c;
        if (!first.spec) first = c;
    }
    return first;
}

const Compiler* compiler_named(const Compilers& compilers, const std::string& name) {
    const auto it = compilers.find(name);
    return it == compilers.end() ? nullptr : &it->second;
}

}  // namespace

std::string PortOutcome::line(const stdfs::path& out) const {
    return std::format("{}: {} files ported, {} left out (the old runtime), {} rounds; {} errors, {} warnings; {}", fs::to_text(out), files, left_out,
                       rounds, errors, warnings, built ? "BUILT " + fs::to_text(program) : "not built");
}

PortOutcome port_program(const Options& options, const PortEnvironment& environment) {
    if (!stdfs::is_directory(options.source)) throw NotFoundError(options.source, 2, "the folder of the program's source");
    Runtime runtime = runtime_named(environment.data / "runtimes", options.runtime);
    heed_first_objects(runtime, options.source);
    const Compilers compilers = load_compilers(environment.data / "compilers.json", environment.settings);
    const Chosen compiler = choose_compiler(compilers, options);
    const Compiler* clang = compiler_named(compilers, "clang");
    const std::optional<stdfs::path> clang_program = clang ? find_compiler(clang->find) : std::nullopt;

    const SourceTree tree = read_tree(options.source);
    if (tree.c.empty()) throw UsageError("port: no C is in " + fs::to_text(options.source) + " (nor in its src folder)");
    const stdfs::path& out = options.out;
    stdfs::create_directories(out);
    const MemoryGuard guard(out, environment.max_memory_gb);
    write_platform_layer(out, environment.data / "platform", runtime.ways);

    pre_ansi::PortedProgram program({.files = tree.c,
                                     .profile = runtime.profile,
                                     .members = member_types(options.types),
                                     .bss = read_bss(options.source),
                                     .ds = read_symbols(options.source)});
    const auto write = [&] {
        Files texts = program.write();
        for (const auto& [name, text] : texts) fs::write_file(out / fs::from_text(name), as_bytes(text));   // (its bytes: latin-1 as it was read)
        return texts;
    };

    // the program's own assembly, over the C as far as it goes: the types the assembly needs
    std::map<std::string, Role> roles;
    for (const auto& [name, text] : tree.assembler) roles[name] = asm_role(text, runtime.profile);
    AsmPorting assembly;
    if (std::any_of(roles.begin(), roles.end(), [](const auto& r) { return r.second.kind != AsmKind::Runtime; })) {
        std::vector<std::string> texts, originals;
        for (const auto& [name, text] : write())
            if (name.ends_with(".c") || name.ends_with(".h")) texts.push_back(text);
        for (const auto& [name, text] : program.original_files()) originals.push_back(text);
        AsmOptions how;
        how.c_underscore = runtime.c_underscore;
        how.old_assembler = options.asm16;
        if (options.asm16 && environment.dos)
            how.run_old_assembler = [&](const stdfs::path& folder, std::string_view arguments) {
                (void)environment.dos().run(*options.asm16, folder, text::trim(arguments), {});
            };
        if (const Compiler* ml64 = compiler_named(compilers, "ml64")) how.ml64 = find_compiler(ml64->find);
        how.out = out;
        AsmSink sink = program.assembly_sink();
        assembly = port_assembler_modules(sink, texts, originals, tree.assembler, tree.assembler_paths, roles, runtime.profile, how);
        program.take_assembly(std::move(sink), assembly.prototypes);
    }

    // the rounds: the port's compiler, then clang's eyes too (gcc does not check a call of an old-style definition)
    std::vector<CheckedCompiler> checkers;
    if (compiler.cc) checkers.push_back({compiler.spec, *compiler.cc, fs::to_text(compiler.cc->filename())});
    if (compiler.name != "clang" && clang_program) checkers.push_back({clang, *clang_program, fs::to_text(clang_program->filename())});
    CheckHooks hooks;
    hooks.write = write;
    hooks.mend = [&](const Files& texts, const std::vector<Diagnostic>& said) {
        Files as_said = texts;
        return program.mend(as_said, said);
    };
    hooks.say = environment.say;
    CheckResult checked = run_check_rounds(*environment.results, checkers, out, hooks, environment.jobs);
    if (checkers.empty()) checked.texts = write();

    // what a compiler does not complain of: the 8086's arithmetic, the records kept as bytes, what only a run shows
    if (program.int16() && program.keep_arithmetic(*environment.results, clang_program, out)) checked.texts = write();
    if (clang_program && program.keep_old_layouts(*environment.results, *clang_program, out)) {
        checked.texts = write();
        if (const std::size_t lost = program.lost_old_layout(checked.texts); lost && environment.say)
            environment.say(std::format("port: {} old-layout lines did not reach the port (PORT.md)", lost));
    }
    std::vector<std::string> sources;
    for (const auto& kv : checked.texts)
        if (kv.first.ends_with(".c")) sources.push_back(kv.first);
    std::sort(sources.begin(), sources.end());
    PortOutcome done;
    done.files = sources.size();
    sources.emplace_back("dosrt.c");
    sources.insert(sources.end(), assembly.objects.begin(), assembly.objects.end());

    std::vector<std::string> sanitized;
    if (options.cases) {
        const verify::Services services{.cache = environment.results};
        SanitizeSetup setup{.results = environment.results, .compilers = &compilers, .compiler = compiler.name, .out = out, .sources = sources,
                            .cases = *options.cases, .services = &services, .jobs = environment.jobs};
        SanitizeHooks run;
        run.write = [&] { (void)write(); };
        run.mend = [&](const std::vector<sanitize::Report>& reports) { return program.mend_faults(reports); };
        sanitized = sanitize_loop(setup, run);
        (void)write();
    }

    done.program = out / (sys::kWindows ? "program.exe" : "program");
    std::error_code ignored;
    stdfs::remove(done.program, ignored);   // (an old build is not this port's: a check would run it)
    BuildResult built;
    if (compiler.cc)
        built = build(*environment.results, *compiler.spec, *compiler.cc, compiler.spec->build, out, sources, done.program, environment.jobs);
    done.built = built.ok;
    fs::write_text(out / "build.sh", build_script(compiler.name, *compiler.spec, compiler.cc ? fs::to_text(compiler.cc->filename()) : "",
                                                  fs::to_text(done.program.filename()), sources));
    done.left_out = program.left_out().size();
    done.rounds = checked.rounds;
    for (const Diagnostic& d : checked.diagnostics) {
        done.errors += d.kind == "error";
        done.warnings += d.kind == "warning";
    }
    write_report(out, {.source = options.source,
                       .compiler = compiler.name,
                       .compiler_path = compiler.cc,
                       .left_out = program.left_out(),
                       .roles = roles,
                       .notes = program.notes(),
                       .assembler_notes = assembly.notes,
                       .sanitizer_notes = sanitized,
                       .behaviour = runtime.notes,
                       .int_bits = runtime.int_bits,
                       .char_signed = runtime.char_signed,
                       .diagnostics = checked.diagnostics,
                       .rounds = checked.rounds,
                       .built = built.ok,
                       .build_log = built.log});
    return done;
}

cli::Command port_command(std::function<PortEnvironment()> make) {
    cli::Command c;
    c.name = "port";
    c.summary = "an old DOS program's C (1982-1990) made one that a compiler of today builds, for Windows and Linux";
    c.area = "Port";
    c.description =
        "SOURCE is read, never written: its C (*.c, *.h, in it or its src folder) and assembly (*.asm, in it or its asm\n"
        "folder). OUT gets the port: the sources as today's C, a layer that stands in for DOS and the old C library, a\n"
        "build script, the program built, and PORT.md: every change made and why, and what is left to look at.";
    c.params = {
        cli::Positional{"source", "the folder of the program's source"},
        cli::Positional{"out", "the folder the port is written to (not inside the source's)"},
        cli::Option{"--compiler", "", "gcc, clang or msvc, or one of your own in settings.json (default: the first of them there is)", cli::Arg::Value, "NAME"},
        cli::Option{"--cc", "", "the compiler's program", cli::Arg::Value, "FILE"},
        cli::Option{"--runtime", "", "the C library it was written for: dos_c_early (default), dos_lattice, dos_msc2, dos_msc3", cli::Arg::Value, "NAME"},
        cli::Option{"--cases", "", "a cases file (see port-check): each case is run with AddressSanitizer, and what it finds is mended", cli::Arg::Value, "FILE"},
        cli::Option{"--types", "", "{\"members\": {\"struct.member\": \"type\"}}: members the source declares otherwise than the program uses them", cli::Arg::Value, "FILE"},
        cli::Option{"--asm16", "", "the DOS assembler the program was made with: its listing places the assembly's tables", cli::Arg::Value, "FILE"},
    };
    c.handler = [make = std::move(make)](const cli::Args& a) -> int {
        std::vector<std::string> words = {std::string(a.required("source")), std::string(a.required("out"))};
        for (const char* option : {"--compiler", "--cc", "--runtime", "--cases", "--types", "--asm16"})
            if (const auto v = a.value(option)) words.insert(words.end(), {option, std::string(*v)});
        Options options = parse_options(words);
        if (!a.value("--compiler")) options.compiler.clear();   // (none asked for: the first there is)
        parallel::throttle(0, true);
        const PortOutcome done = port_program(options, make());
        out("{}\n", done.line(options.out));
        return done.built ? kExitOk : kExitFailed;
    };
    return c;
}

}  // namespace cb::port::tool

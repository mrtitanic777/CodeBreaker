// recompile/xenon.cpp -- see xenon.hpp.

#include "recompile/xenon.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <mutex>
#include <set>

#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"
#include "recompile/ppc_tests.hpp"
#include "decompile/isa_sleigh.hpp"

namespace cb::recompile::xenon {
namespace {

// A program's output as text: UTF-8 (what the tools speak), line ends as \n.
std::string output_text(const Bytes& raw) {
    return text::replace_all(text::sanitize_utf8(as_text(raw)), "\r\n", "\n");
}

// The last `n` characters (the part of a long output that says why it failed).
std::string tail(std::string_view s, std::size_t n) { return std::string(s.size() > n ? s.substr(s.size() - n) : s); }

struct Run {
    std::uint32_t code = 0;
    std::string out, err;
};

Run run_program(const Config& config, std::vector<std::string> argv, const std::optional<stdfs::path>& cwd, const Environment* env,
                std::chrono::minutes timeout) {
    process::ProcessSpec spec;
    spec.argv = std::move(argv);
    spec.cwd = cwd;
    if (env) spec.env = *env;
    spec.timeout = timeout;
    const process::ProcessResult r = config.runner ? config.runner(spec) : process::run(spec);
    if (r.timed_out) throw TimeoutError(spec.argv.front(), output_text(r.out) + output_text(r.err));
    return {r.exit_code, output_text(r.out), output_text(r.err)};
}

std::string slashes(const stdfs::path& p) { return fs::to_text(p); }   // the assembler and objdump want '/'

bool is_hidden(const stdfs::path& p) {
    const std::string name = p.filename().string();
    return !name.empty() && name[0] == '.';
}

bool same_content(const stdfs::path& a, const stdfs::path& b) {
    std::error_code ec;
    if (stdfs::file_size(a, ec) != stdfs::file_size(b, ec) || ec) return false;
    return fs::read_file(a) == fs::read_file(b);
}

// A line `out_directory_path = "..."` of the configuration (at the start of the line): the text inside the quotes.
struct OutLine {
    bool matches = false;
    std::string value;
    bool has_value = false;
};
OutLine parse_out_line(std::string_view line) {
    constexpr std::string_view kKey = "out_directory_path";
    OutLine r;
    if (!line.starts_with(kKey)) return r;
    std::string_view rest = line.substr(kKey.size());
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
    if (rest.empty() || rest.front() != '=') return r;
    r.matches = true;
    rest.remove_prefix(1);
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
    if (rest.empty() || rest.front() != '"') return r;
    rest.remove_prefix(1);
    const auto close = rest.find('"');
    if (close == std::string_view::npos) return r;
    r.value = std::string(rest.substr(0, close));
    r.has_value = true;
    return r;
}

constexpr std::array<std::string_view, 2> kSkipTests = {"ppc_testing_native_thunks", "seq_jumptable_constants"};

// The mnemonics CB_PCODE_ONLY or CB_PCODE_EXCEPT names (comma-separated).
std::set<std::string, std::less<>> listed_mnemonics(const char* name) {
    std::set<std::string, std::less<>> out;
    if (const std::optional<std::string> v = env::get(name)) {
        for (const std::string_view m : text::split(*v, ',')) {
            if (!text::trim(m).empty()) out.emplace(text::trim(m));
        }
    }
    return out;
}

}  // namespace

std::span<const std::string_view> skipped_instruction_tests() { return kSkipTests; }

std::optional<std::string> out_directory_path(std::string_view toml_text) {
    for (const std::string_view line : text::split(toml_text, '\n')) {
        const OutLine l = parse_out_line(line);
        if (l.has_value) return l.value;
    }
    return std::nullopt;
}


emit::Translator pcode_translator(const pcode_emit::Translator& translator, std::shared_ptr<Translation> counted) {
    return [&translator, counted = std::move(counted), only = listed_mnemonics("CB_PCODE_ONLY"), except = listed_mnemonics("CB_PCODE_EXCEPT")](
               std::uint32_t address, std::uint32_t word, std::uint32_t next_word, const emit::Names& n) -> std::optional<emit::Translated> {
        const pcode_emit::Names names{n.r, n.f, n.v, n.cr, n.ctr, n.xer, n.lr, n.msr, n.reserved, n.jump, n.call, n.call_indirect, n.jump_indirect};
        std::string why;
        const std::string mnemonic = translator.mnemonic(address, word);
        std::optional<pcode_emit::Statements> s;
        // the description's instructions Xenon has none of (POWER's rlmi, the PowerPC 440's multiply-accumulates): a word that reads
        // as one is data read as code, an illegal instruction on the console too, so a trap
        static const std::set<std::string, std::less<>> kNotXenon{"rlmi", "rlmi.", "mullhwu", "mullhwu.", "machhwsu", "machhwsu."};
        if (kNotXenon.contains(mnemonic)) {
            ++counted->translated;
            ++counted->written[mnemonic];
            return emit::Translated{std::format("\t__builtin_debugtrap(); // {} is not a Xenon instruction\n", mnemonic)};
        }
        if (!only.empty() && !only.contains(mnemonic)) why = "not in CB_PCODE_ONLY";
        else if (except.contains(mnemonic)) why = "in CB_PCODE_EXCEPT";
        else s = translator.instruction(address, word, next_word, names, &why);
        if (!s) {
            ++counted->declined;
            ++counted->why[why];
            ++counted->declined_by[mnemonic + ": " + why];
            return std::nullopt;
        }
        ++counted->translated;
        ++counted->written[mnemonic];
        return emit::Translated{std::move(s->text), s->fpu, s->vmx};
    };
}

driver::Workers pcode_workers(const stdfs::path& sla, std::shared_ptr<Translation> counted) {
    return [sla, counted = std::move(counted)] {
        // (the decompiler core reads a description through tables it shares: one translator made at a time, as every reader is)
        const auto translator = [&] {
            std::lock_guard one(source::isa::loading_lock());
            return std::make_shared<const pcode_emit::Translator>(sla);
        }();
        const auto own = std::make_shared<Translation>();
        driver::Worker w;
        w.translate = [translator, t = pcode_translator(*translator, own)](std::uint32_t address, std::uint32_t word, std::uint32_t next_word,
                                                                           const emit::Names& n) { return t(address, word, next_word, n); };
        w.decode = [translator, d = driver::sleigh_words(*translator)](std::uint32_t address, std::uint32_t word) { return d(address, word); };
        w.finish = [own, counted] {
            counted->translated += own->translated;
            counted->declined += own->declined;
            for (const auto& [k, n] : own->why) counted->why[k] += n;
            for (const auto& [k, n] : own->written) counted->written[k] += n;
            for (const auto& [k, n] : own->declined_by) counted->declined_by[k] += n;
        };
        return w;
    };
}

SyncResult sync_written(const stdfs::path& fresh, const stdfs::path& out_dir) {
    SyncResult result;
    fs::make_dirs(out_dir);
    std::set<std::string> made;
    for (const auto& entry : stdfs::directory_iterator(fresh)) {
        if (entry.is_regular_file()) made.insert(entry.path().filename().string());
    }
    result.generated = made.size();
    for (const std::string& name : made) {
        const stdfs::path dst = out_dir / name;
        const stdfs::path src = fresh / name;
        if (!stdfs::exists(dst) || !same_content(src, dst)) {
            stdfs::copy_file(src, dst, stdfs::copy_options::overwrite_existing);
            cb::fs::set_last_write_time(dst, cb::fs::last_write_time(src));   // (as shutil.copy2: the copy keeps the time)
            ++result.changed;
        }
    }
    for (const auto& entry : stdfs::directory_iterator(out_dir)) {
        const std::string name = entry.path().filename().string();
        if (!made.contains(name)) result.stale.push_back(name);
    }
    std::sort(result.stale.begin(), result.stale.end());
    for (const std::string& name : result.stale) {
        std::error_code ec;
        if (stdfs::is_regular_file(out_dir / name, ec)) stdfs::remove(out_dir / name, ec);
    }
    return result;
}

Xenon::Xenon(Config config) : config_(std::move(config)) {}

stdfs::path Xenon::visual_studio() const {
    if (config_.visual_studio && !config_.visual_studio->empty()) return *config_.visual_studio;
    if (const auto found = tools::visual_studio()) return *found;
    throw ToolError("vswhere", 0, "", "no Visual Studio with the C++ x64 tools found (setting visual_studio)");
}

stdfs::path Xenon::clang_cl() const {
    const stdfs::path path = visual_studio() / "VC" / "Tools" / "Llvm" / "x64" / "bin" / "clang-cl.exe";
    std::error_code ec;
    if (!stdfs::is_regular_file(path, ec)) {
        throw ToolError("clang-cl", 0, "",
                        "clang-cl is not installed: add \"C++ Clang Compiler for Windows\" in the Visual Studio Installer");
    }
    return path;
}

const Environment& Xenon::msvc_env() {
    if (msvc_env_) return *msvc_env_;
    const stdfs::path bat = visual_studio() / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
    // cmd cannot take a quoted batch file and a redirection on its own command line through an argv, so the two
    // lines go into a small batch file of ours (UTF-8 output, so that environment values survive).
    const stdfs::path script = config_.state_dir / "xenon" / "msvc_env.cmd";
    fs::write_file_atomic(script, as_bytes(std::format("@echo off\r\nchcp 65001 >nul\r\ncall \"{}\" >nul && set\r\n", bat.string())));
    const std::string shell = env::get("ComSpec").value_or("cmd.exe");
    const Run r = run_program(config_, {shell, "/d", "/c", script.string()}, std::nullopt, nullptr, config_.tool_timeout);
    Environment env;
    for (const std::string_view line : text::lines(r.out)) {
        const auto eq = line.find('=');
        if (eq == std::string_view::npos || eq == 0) continue;   // (the hidden per-drive entries start with '=')
        env[std::string(line.substr(0, eq))] = std::string(line.substr(eq + 1));
    }
    // a vcvars64.bat that gives no environment is an error that names it (an empty environment would fail the build for a
    // reason that did not)
    if (env.empty()) throw ToolError("vcvars64.bat", r.code, r.out + r.err, "gave no environment");
    msvc_env_ = std::move(env);
    return *msvc_env_;
}

InstructionTestResult Xenon::instruction_tests(const InstructionTestOptions& options) {
    const pcode_emit::Translator translator(sla());
    const auto counted = std::make_shared<Translation>();
    InstructionTestResult r = instruction_tests(pcode_translator(translator, counted), driver::sleigh_words(translator), options);
    r.translation = *counted;
    return r;
}

InstructionTestResult Xenon::instruction_tests(const emit::Translator& translate, const driver::WordDecoder& decode,
                                               const InstructionTestOptions& options) {
    if (!config_.ppc_binutils || config_.ppc_binutils->empty()) {
        throw ToolError("powerpc-none-elf-as", 0, "", "no PowerPC binutils (setting ppc_binutils)");
    }
    const stdfs::path binutils = *config_.ppc_binutils;
    const stdfs::path as = binutils / "powerpc-none-elf-as.exe";
    const stdfs::path objdump = binutils / "powerpc-none-elf-objdump.exe";
    const stdfs::path objcopy = binutils / "powerpc-none-elf-objcopy.exe";
    std::error_code ec;
    if (!stdfs::is_regular_file(as, ec)) throw ToolError("powerpc-none-elf-as", 0, "", "no PowerPC binutils at " + fs::to_text(binutils) + " (setting ppc_binutils)");
    const stdfs::path work = options.work.value_or(config_.state_dir / "ppc_tests");
    const stdfs::path objs = work / "bin", out = work / "out";
    for (const stdfs::path& d : {objs, out}) {
        fs::remove_tree(d);
        fs::make_dirs(d);
    }

    // the tests: tests_dir/<group>/<name>.s, in path order
    std::vector<stdfs::path> sources;
    for (const auto& group : stdfs::directory_iterator(tests_dir(), ec)) {
        if (!group.is_directory() || is_hidden(group.path())) continue;
        for (const auto& file : stdfs::directory_iterator(group.path())) {
            std::string ext = file.path().extension().string();
            if (file.is_regular_file() && text::lower(ext) == ".s") sources.push_back(file.path());
        }
    }
    std::sort(sources.begin(), sources.end(), [](const stdfs::path& a, const stdfs::path& b) { return fs::to_text(a) < fs::to_text(b); });

    std::vector<ppc_tests::Test> tests;
    for (const stdfs::path& s : sources) {
        std::string name = s.stem().string();
        const bool wanted = options.names.empty() || std::find(options.names.begin(), options.names.end(), name) != options.names.end();
        if (!wanted || std::find(kSkipTests.begin(), kSkipTests.end(), name) != kSkipTests.end()) continue;
        // (two groups may test one instruction: each file has a name of its own, or the second's functions replace the first's)
        const auto same_name = [&name](const ppc_tests::Test& t) { return t.name == name; };
        if (std::any_of(tests.begin(), tests.end(), same_name)) name = s.parent_path().filename().string() + "_" + name;
        const stdfs::path o = objs / (name + ".o"), text_bin = objs / (name + ".text");
        const Run asm_run = run_program(config_, {as.string(), "-a32", "-be", "-mregnames", "-mpower7", "-maltivec", "-mvsx", "-mvmx128", "-R",
                                         "-o" + slashes(o), slashes(s)},
                                        std::nullopt, nullptr, config_.tool_timeout);
        if (asm_run.code != 0) {
            throw ToolError("powerpc-none-elf-as", asm_run.code, asm_run.err,
                            "assembling " + name + " failed: " + std::string(text::trim(asm_run.err).substr(0, 300)));
        }
        // its code (.text, at address 0) and its listing (the label of each function)
        const Run copied = run_program(config_, {objcopy.string(), "-O", "binary", "-j", ".text", slashes(o), slashes(text_bin)}, std::nullopt, nullptr,
                                       config_.tool_timeout);
        if (copied.code != 0) throw ToolError("powerpc-none-elf-objcopy", copied.code, copied.err, "reading the code of " + name + " failed");
        const Run dump = run_program(config_, {objdump.string(), "--adjust-vma=0x100000", "-Mpower7", "-Mvmx128", "-D", "-EB", slashes(o)}, std::nullopt,
                                     nullptr, config_.tool_timeout);
        tests.push_back({name, fs::read_file(text_bin), fs::read_text(s), dump.out});
    }

    const ppc_tests::Program program = ppc_tests::write(tests, translate, decode);
    InstructionTestResult result;
    result.skipped = program.left_out;
    std::vector<std::string> generated;
    for (const emit::File& f : program.files) {
        fs::write_text(out / f.name, f.text);
        generated.push_back(fs::to_text(out / f.name));
    }

    const stdfs::path exe = work / "ppc_tests.exe";
    std::vector<std::string> cc = {clang_cl().string(), "/nologo", "/std:c++20", "/O1", "/fp:strict", "-fno-strict-aliasing", "-march=" + options.march,
                                   "-Wno-everything", "/I" + context_header().parent_path().string(), "/I" + simde_dir().string(),
                                   "/Fe" + exe.string(), "/Fo" + work.string() + "\\"};
    cc.insert(cc.end(), generated.begin(), generated.end());
    const Run compiled = run_program(config_, std::move(cc), work, &msvc_env(), config_.compile_timeout);
    if (compiled.code != 0) throw ToolError("clang-cl", compiled.code, tail(compiled.out + compiled.err, 4000), "building the instruction tests failed");

    const Run ran = run_program(config_, {exe.string()}, work, nullptr, config_.tool_timeout);
    std::set<std::string> failed;
    for (const std::string_view line : text::lines(ran.out)) {
        if (text::trim(line).empty()) continue;
        result.mismatches.emplace_back(line);
        failed.emplace(text::split_ws(line).front());
    }
    result.tested = tests.size() - result.skipped.size();
    result.failed.assign(failed.begin(), failed.end());
    return result;
}

}  // namespace cb::recompile::xenon

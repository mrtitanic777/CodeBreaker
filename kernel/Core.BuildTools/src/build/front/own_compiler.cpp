#include "build/own_compiler.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

#include "build/codegen16/codegen16.hpp"
#include "build/codegen32/codegen32.hpp"
#include "build/front/assembly_call.hpp"
#include "build/front/compile.hpp"
#include "build/front/cplusplus/cplusplus.hpp"
#include "build/front/librarian.hpp"
#include "build/front/link_line.hpp"
#include "build/tool_files.hpp"
#include "build/tools.hpp"
#include "core/dos_name.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"

namespace cb::build::tools {
namespace {

constexpr const char* kDirectives = "cl.lnk";       // in memory only

std::string_view value_of(const Environment& variables, const char* name) {
    const auto at = variables.find(name);
    return at == variables.end() ? std::string_view() : std::string_view(at->second);
}

// a;b;c
std::vector<std::string> folders_of(std::string_view all) {
    std::vector<std::string> out;
    while (!all.empty()) {
        const std::size_t end = std::min(all.find(';'), all.size());
        if (end != 0) out.emplace_back(all.substr(0, end));
        all.remove_prefix(std::min(end + 1, all.size()));
    }
    return out;
}

// Our own assembler. What it refuses (a listing of some kinds) goes to MASM as the caller has it, in one of the folders of PATH: masm.exe, or else ml.exe.
std::pair<int, std::string> assemble_in(const std::filesystem::path& folder, const Environment& variables, const std::vector<std::string>& arguments) {
    Run own = assemble(front::ml_arguments(arguments), folder, variables);
    if (own.out.find("fatal error A1013") == std::string::npos) return {own.exit_code, std::move(own.out)};
    for (const bool is_ml : {false, true}) {
        std::vector<std::string> all = is_ml ? front::ml_arguments(arguments) : arguments;
        all.insert(all.begin(), is_ml ? "ml.exe" : "masm.exe");
        try {
            process::ProcessSpec started;
            started.argv = std::move(all);
            started.cwd = folder;
            started.env = variables;
            started.err = process::Capture::Merge;
            const process::ProcessResult done = process::run(started);
            return {static_cast<int>(done.exit_code), std::string(done.out.begin(), done.out.end())};
        } catch (const ToolError&) {
            // (it is not there)
        }
    }
    return {own.exit_code, std::move(own.out)};
}

// (a source names its files as Windows does, and may write another case than the file has)
std::filesystem::path there(const std::filesystem::path& folder, const std::string& name) { return fs::from_text(fs::dos_name(fs::to_text(folder / name))); }

front::Host host_in(const std::filesystem::path& folder, const Environment& variables) {
    front::Host host;
    host.read = [folder](const std::string& name) -> std::optional<std::string> {
        const std::filesystem::path path = there(folder, name);
        if (const std::string_view* given = tool_files::find(fs::to_text(path.lexically_normal()))) return std::string(*given);
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error)) return std::nullopt;
        std::ifstream file(path, std::ios::binary);
        if (!file) return std::nullopt;
        return std::string(std::istreambuf_iterator<char>(file), {});
    };
    host.changed = [folder](const std::string& name) -> std::optional<std::time_t> {
        std::error_code error;
        const auto when = std::filesystem::last_write_time(there(folder, name), error);
        constexpr std::int64_t kTicks = 10'000'000;      // (of a second)
        return error ? std::nullopt : std::optional(static_cast<std::time_t>(fs::kept_time(when) / kTicks));
    };
    host.write = [folder](const std::string& name, const std::vector<std::uint8_t>& bytes) {
        std::ofstream file(there(folder, name), std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return file.good();
    };
    host.remove = [folder](const std::string& name) {
        std::error_code error;
        std::filesystem::remove(there(folder, name), error);
    };
    host.assemble = [folder, variables](const std::vector<std::string>& arguments) { return assemble_in(folder, variables, arguments); };
    host.standard_folders = folders_of(value_of(variables, "INCLUDE"));
    host.library_folders = folders_of(value_of(variables, "LIB"));
    host.link = [folder](const std::vector<std::string>& directives, const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& more) {
        // (as a file of directives: what stands on its command line is read differently)
        std::string text;
        for (const std::string& d : directives) text += d + "\n";
        tool_files::Table files;
        files.give(fs::to_text(folder / kDirectives), text);
        for (const auto& [name, bytes] : more) files.give(fs::to_text(folder / name), {reinterpret_cast<const char*>(bytes.data()), bytes.size()});     // (the bytes stay the plan's)
        const tool_files::Scope scope(files);
        const Run linked = link({"@" + std::string(kDirectives)}, folder, {});
        return std::pair(linked.exit_code, linked.out + linked.err);
    };
    // (CB_OWN_CODE_SMALL_STEPS=1: every 16-bit function in small steps, to test what takes over when nothing better does)
    host.generators_16.optimizing = [in_small_steps = value_of(variables, "CB_OWN_CODE_SMALL_STEPS") == "1"](codegen16::Function& f) {
        f.in_small_steps = f.in_small_steps || in_small_steps;
        codegen16::Result made = codegen16::generate(f);
        if (!made.fault.empty() && env::flag("CB_OWN_CODE_WHY")) std::fprintf(stderr, "the function of line %d: %s\n", f.line, made.fault.c_str());
        return made;
    };
    // (CB_OWN_CODE_WHOLE=1: every function by the generator that takes them all, to test it)
    if (value_of(variables, "CB_OWN_CODE_WHOLE") != "1") host.generators_32.optimizing = [](codegen16::Function& f) { return codegen32::generate(f); };
    host.generators_32.whole = [](codegen32::whole::Function& f) { return codegen32::whole::generate(f); };
    host.generators_32.is_whole_better = [](codegen32::whole::Function& f) { return codegen32::whole::is_better_in_loops(f); };
    host.cpp = [](front::Unit& u, const std::string& source) { return front::cplusplus::make_cpp_parts(u, source); };
    return host;
}

Run run_of(const front::Compiled& made) {
    Run run;
    run.exit_code = made.exit_code;
    run.out = made.out;
    return run;
}
front::Machine machine_of(Bits bits) { return bits == Bits::Sixteen ? front::Machine::Bits16 : front::Machine::Bits32; }

}  // namespace

Run compile_c(Bits bits, const std::vector<std::string>& arguments, const std::filesystem::path& folder, const Environment& variables) {
    const front::Host host = host_in(folder, variables);
    front::CommandLine line = front::CommandLine::parse(arguments, machine_of(bits), host.read, value_of(variables, "CL"));
    // (CB_OWN_CODE_COFF=1: the code of a rebuild in an object that the tests can run)
    if (value_of(variables, "CB_OWN_CODE_COFF") == "1") line.target.in_omf = false;
    return run_of(front::compile(line, host));
}

Run link_c(Bits bits, const std::vector<std::string>& arguments, const std::filesystem::path& folder, const Environment& variables) {
    const front::Host host = host_in(folder, variables);
    return run_of(front::compile(front::parse_link_line(arguments, machine_of(bits), host.read, value_of(variables, "LINK")), host));
}

Run library_c(Bits bits, const std::vector<std::string>& arguments, const std::filesystem::path& folder) { return run_of(front::run_librarian(arguments, machine_of(bits), host_in(folder, {}))); }

Run import_library_c(const std::vector<std::string>& arguments, const std::filesystem::path& folder) { return run_of(front::run_import_librarian16(arguments, host_in(folder, {}))); }

}  // namespace cb::build::tools

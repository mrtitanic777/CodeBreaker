// own_front.cpp -- see own_front.hpp.
#include "build/own_front.hpp"

#include <mutex>
#include <set>
#include <utility>

#include "build/c_library.hpp"
#include "build/own_tools.hpp"
#include "build/period_link.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "tool_calls.hpp"
#include "toolchain/old_names.hpp"
#include "toolchain/wincompiler.hpp"

namespace cb::build::own_front {

namespace {

std::optional<Processor> target_of(const std::filesystem::path& compiler) {
    std::string name = text::lower(fs::to_text(compiler.filename()));
    if (name.ends_with(".exe")) name.resize(name.size() - 4);
    const std::string_view tool = toolchain::old_names::tool_today(name);
    if (tool == toolchain::wincompiler::kCompiler16) return Processor::i86;
    if (tool == toolchain::wincompiler::kCompiler32) return Processor::i386;
    return std::nullopt;
}

// Those that are one switch of cl's, or none: its compiler does that anyway, or it is only about what is said. (-zc: texts in the code's segment. The
// decompiler's C has no texts in quotes, and tables of switches are there anyway.)
constexpr std::pair<std::string_view, std::string_view> kSwitches[] = {
    {"-ms", "/AS"},   {"-mm", "/AM"},   {"-mc", "/AC"},  {"-ml", "/AL"},  {"-mh", "/AH"}, {"-ecc", "/Gd"}, {"-ecd", "/Gz"}, {"-zl", "/Zl"},     {"-w0", "/w"},
    {"-s", "/Gs"},    {"-os", "/Os"},   {"-oh", "/Oh"},  {"-ot", "/Ot"},  {"-od", "/Od"}, {"-ox", "/Ox"},  {"-zW", "/Gw"},  {"-of+", "/Oy-"},   {"-fpi87", "/FPi87"},
    {"-zc", ""},      {"-obmilr", ""},  {"-zmsc", ""},   {"-zq", ""},     {"-j", ""},     {"-zfp", ""},    {"-zgp", ""},    {"-zastd=c99", ""}, {"-bt=dos", ""},
    {"-bt=nt", ""},   {"-zu", ""},       {"-zmss", "/O1"}, {"-oilr", "/Oi"},   {"-4r", "/G4"},
};

}  // namespace

// A run in which the compiler itself broke is one that failed, like an error in the C: only this function is refused, and the module goes on.
ToolOutcome compile_as_cl(Processor target, const std::vector<std::string>& arguments, const std::filesystem::path& folder,
                         const std::map<std::string, std::string>& environment) {
    if (!tool_calls::calls().available) throw Error("the own compiler is the kernel's (Core.dll), and this program has none with it");
    try {
        return tool_calls::run("the own compiler", arguments, folder, environment, [&](CbToolRun& given) {
            return tool_calls::calls().compile(target == Processor::i86 ? CB_COMPILER_OWN_16 : CB_COMPILER_OWN_32, &given);
        });
    } catch (const Error& e) {
        ToolOutcome broken;
        broken.exit_code = 2;
        broken.out = std::string("fatal error C1001: ") + e.what();
        return broken;
    }
}

namespace {

void install_assembler() {
    auto run = [](const std::vector<std::string>& args, const std::filesystem::path& folder, const std::map<std::string, std::string>& env) {
        return tool_calls::run("the own assembler", args, folder, env, [](CbToolRun& given) { return tool_calls::calls().run_own_tool(CB_ASSEMBLER_X86, &given); });
    };
    for (const std::string_view name : {toolchain::wincompiler::kAssembler, toolchain::old_names::kAssembler})
        tool_calls::install({{std::string(name) + ".exe", run}, {std::string(name), run}});
}

}  // namespace

bool takes(const std::filesystem::path& compiler) { return target_of(compiler).has_value(); }

void install_tools() {
    static std::once_flag once;
    std::call_once(once, [] {
        period_link::install();
        install_assembler();
    });
}

std::string include_folders(const std::map<std::string, std::string>& environment) {
    const auto given = environment.find("INCLUDE");
    return given != environment.end() && !given->second.empty() ? given->second : fs::to_text(c_library::include_folder());
}

std::vector<std::string> switches(Processor target, std::span<const std::string> given) {
    std::vector<std::string> out = {"/c", "/NF"};     // (the rebuild links and reads OMF, the builds' own format, and has no C library for floating numbers)
    bool has_signed_characters = false, has_other_stack = false;
    for (const std::string& s : given) {
        if (!s.starts_with('-')) {
            out.push_back(s);
            continue;
        }
        has_signed_characters |= s == "-j";
        has_other_stack |= s == "-zu";
        const std::string_view all = s;
        const auto known = std::ranges::find(kSwitches, all, &std::pair<std::string_view, std::string_view>::first);
        if (known != std::ranges::end(kSwitches)) {
            if (!known->second.empty()) out.emplace_back(known->second);
        } else if (s.starts_with("-d")) {
            out.push_back("/D" + s.substr(2));
        } else if (s.starts_with("-i=")) {
            out.push_back("/I" + s.substr(3));
        } else if (s.starts_with("-vc=")) {
            out.push_back("/vc" + s.substr(4));   // (a switch cl does not have: the version of Visual C++)
        } else if (s.starts_with("-fo=")) {
            out.push_back("/Fo" + s.substr(4));
        } else if (s.starts_with("-nt=")) {
            out.push_back("/NT" + s.substr(4));
        } else if (s.starts_with("-nc=")) {
            out.push_back("/NC" + s.substr(4));   // (a switch cl does not have: the class of the code's segment)
        } else if (s.starts_with("-zfh=") && s.size() > 5 && target == Processor::i86) {
            out.push_back("/NH" + s.substr(5));   // (nor this one: the routine that makes the functions' frames)
        } else if (s.size() == 2 && s[1] >= '0' && s[1] <= '6') {
            out.push_back("/G" + s.substr(1));
        } else if (!s.starts_with("-e=")) {
            throw Error("the own front end does not know the switch " + s);
        }
    }
    if (has_other_stack) {
        for (std::string& s : out)
            if (s.starts_with("/A")) s += 'w';
    }
    if (!has_signed_characters) out.emplace_back("/J");   // (a build's char has no sign, cl's has)
    if (target == Processor::i386) std::erase_if(out, [](const std::string& s) { return s.starts_with("/A"); });
    return out;
}

namespace {

// For C that asks whether #pragma aux is understood: the decompiler's does by the old name.
void define_who_compiles(std::vector<std::string>& arguments) {
    for (const std::string_view macro : {toolchain::wincompiler::kMacro, toolchain::old_names::kMacro}) arguments.push_back("/D" + std::string(macro));
}

// `run`: the compile itself, with cl's arguments.
std::map<std::string, std::string> with_headers(std::map<std::string, std::string> environment) {
    environment["INCLUDE"] = include_folders(environment);
    return environment;
}

template <class Run>
ToolOutcome compile_with(Processor target, std::span<const std::string> given, Run run_it) {
    std::vector<std::string> arguments;
    try {
        arguments = switches(target, given);
        define_who_compiles(arguments);
    } catch (const Error& e) {   // (one function's own switch: that function is refused)
        ToolOutcome refused;
        refused.exit_code = 2;
        refused.out = std::string("Command line error D2021 : ") + e.what();
        return refused;
    }
    ToolOutcome run = run_it(arguments);
    if (run.out.find("D4002") != std::string::npos) run.exit_code = 2;   // (a switch it passed over: the code is not what was asked for)
    return run;
}

}  // namespace

ToolOutcome compile(const std::filesystem::path& compiler, std::span<const std::string> given, const std::filesystem::path& folder,
                   const std::map<std::string, std::string>& environment) {
    const Processor target = target_of(compiler).value();
    return compile_with(target, given, [&](const std::vector<std::string>& arguments) { return compile_as_cl(target, arguments, folder, with_headers(environment)); });
}

ToolOutcome compile_alone(Processor target, std::span<const std::string> given, const std::filesystem::path& folder) {
    std::map<std::string, std::string> variables = own_tools::variables();
    std::erase_if(variables, [](const auto& v) { return v.first != "INCLUDE"; });   // (CL holds switches of cl's, not of a build's)
    ToolOutcome run = compile_with(target, given, [&](const std::vector<std::string>& arguments) {
        return own_tools::run(own_tools::Tool::Compiler, target, arguments, folder, variables);
    });
    // (cl names each file that it compiles, a build with -zq does not want them)
    if (std::ranges::find(given, "-zq") != given.end()) {
        std::string rest;
        for (const std::string_view line : text::lines(run.out)) {
            const std::filesystem::path said = fs::from_text(text::rtrim(line)).filename();
            const auto is_name = [&](const std::string& s) { return !s.starts_with('-') && fs::from_text(s).filename() == said; };
            if (!std::ranges::any_of(given, is_name)) rest += std::string(line) + "\n";
        }
        run.out = rest;
    }
    return run;
}

std::vector<std::string> never_set(const std::filesystem::path& compiler, std::span<const std::string> given, const std::string& source,
                                   const std::filesystem::path& folder, const std::map<std::string, std::string>& environment) {
    const Processor target = target_of(compiler).value();
    std::vector<std::string> arguments;
    try {
        arguments = switches(target, given);
    } catch (const Error&) {   // (the function is refused when it is compiled)
        return {};
    }
    define_who_compiles(arguments);
    arguments.insert(arguments.end(), {"/NV", source});
    const ToolOutcome run = compile_as_cl(target, arguments, folder, with_headers(environment));
    static const Regex named(R"( : never set: (\w+)$)");
    std::set<std::string> found;
    for (const std::string_view line : text::lines(run.out))
        if (const auto m = named.search(text::rtrim(line))) found.emplace(m->group(1));
    return {found.begin(), found.end()};
}

std::optional<Complaint> first_error(std::string_view messages, std::string_view source) {
    static const Regex with_place(R"(^(.*?)(?:\((\d+)\))? : (?:fatal )?error (C\d+: .*)$)");
    static const Regex alone(R"(^(?:(?:fatal )?error (C\d+: .*)|Command line \w+ (D\d+ : .*))$)");
    for (const std::string_view raw : text::lines(messages)) {
        const std::string_view line = text::rtrim(raw);
        if (const auto m = alone.match(line)) return Complaint{0, std::string(m->group(1).empty() ? m->group(2) : m->group(1))};
        const auto m = with_place.match(line);
        if (!m) continue;
        if (m->group(1) == source) return Complaint{text::parse_int<std::size_t>(m->group(2)).value_or(0), std::string(m->group(3))};
        return Complaint{0, std::string(line)};
    }
    return std::nullopt;
}

}  // namespace cb::build::own_front

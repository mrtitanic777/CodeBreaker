// recompile/standalone.cpp -- see standalone.hpp.
#include "recompile/standalone.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <map>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/process.hpp"
#include "core/text.hpp"

namespace cb::recompile::standalone {
namespace {

constexpr std::uint32_t kWord = 4;

// The branch fields of an instruction word (as recompile/emit reads them).
constexpr std::uint32_t op(std::uint32_t w) { return (w >> 26) & 0x3F; }
constexpr std::int32_t branch_offset(std::uint32_t w) { return static_cast<std::int32_t>(((w & 0x3FFFFFC) ^ 0x2000000) - 0x2000000); }   // b
constexpr std::int32_t cond_offset(std::uint32_t w) { return static_cast<std::int32_t>(((w & 0xFFFC) ^ 0x8000) - 0x8000); }           // bc
constexpr std::uint32_t kOpB = 0x12, kOpBc = 0x10;

std::uint32_t big_endian_word(ByteView bytes, std::size_t at) {
    return (static_cast<std::uint32_t>(bytes[at]) << 24) | (static_cast<std::uint32_t>(bytes[at + 1]) << 16) |
           (static_cast<std::uint32_t>(bytes[at + 2]) << 8) | bytes[at + 3];
}

std::string function_name(std::uint32_t address) { return std::format("sub_{:X}", address); }

}  // namespace

emit::Translator trapping(emit::Translator inner, driver::WordDecoder decode, std::shared_ptr<Counts> counts) {
    return [inner = std::move(inner), decode = std::move(decode), counts = std::move(counts)](
               std::uint32_t address, std::uint32_t word, std::uint32_t next_word, const emit::Names& names) -> std::optional<emit::Translated> {
        ++counts->instructions;
        if (std::optional<emit::Translated> written = inner(address, word, next_word, names)) {
            ++counts->translated;
            return written;
        }
        ++counts->declined;
        const emit::Word w = decode(address, word);
        return emit::Translated{std::format("\t__builtin_trap(); // not translated: {} {}\n", w.mnemonic, w.operands), false, false};
    };
}

One write_one(std::uint32_t address, ByteView code, std::uint32_t size, const emit::Translator& translate, const driver::WordDecoder& decode) {
    One one;
    const std::size_t readable = std::min<std::size_t>(size - size % kWord, code.size() - code.size() % kWord);
    const std::uint32_t end = address + static_cast<std::uint32_t>(readable);

    emit::Function fn;
    fn.base = address;
    fn.size = static_cast<std::uint32_t>(readable);
    fn.name = function_name(address);
    std::set<std::uint32_t> labels;
    for (std::size_t at = 0; at < readable; at += kWord) {
        const std::uint32_t word = big_endian_word(code, at);
        const std::uint32_t here = address + static_cast<std::uint32_t>(at);
        fn.words.push_back(decode(here, word));
        const bool is_b = op(word) == kOpB, is_bc = op(word) == kOpBc;
        if (!is_b && !is_bc) continue;
        const bool links = (word & 1) != 0, absolute = (word & 2) != 0;
        const std::int32_t offset = is_b ? branch_offset(word) : cond_offset(word);
        const std::uint32_t target = absolute ? static_cast<std::uint32_t>(offset) : here + static_cast<std::uint32_t>(offset);
        if (links || target < address || target >= end) one.called.insert(target);   // a call, or a branch out: a tail call
        else labels.insert(target);
    }
    if (code.size() >= readable + kWord) fn.word_after = big_endian_word(code, readable);
    one.words = fn.words.size();
    one.labels = labels.size();

    const emit::Settings settings = driver::register_settings();
    fn.registers.non_argument_as_local = settings.non_argument_as_local;
    fn.registers.non_volatile_as_local = settings.non_volatile_as_local;
    fn.registers.cr_as_local = settings.cr_as_local;
    fn.registers.ctr_as_local = settings.ctr_as_local;
    fn.registers.xer_as_local = settings.xer_as_local;
    fn.registers.reserved_as_local = settings.reserved_as_local;
    fn.registers.skip_lr = settings.skip_lr;
    fn.registers.skip_msr = settings.skip_msr;

    emit::Program program;
    program.functions.emplace(address, fn.name);
    for (const std::uint32_t called : one.called) program.functions.emplace(called, function_name(called));
    program.translate = translate;
    program.warn = [&one](const std::string& line) { one.log.push_back(line); };
    const std::optional<std::string> body = emit::write_function(fn, program);
    if (!body) throw ToolError("recompile", 0, "", std::format("the instruction translator declines a word of {} (0x{:X})", fn.name, address));

    one.text = "#include \"ppc_recomp_shared.h\"\n\n";
    for (const std::uint32_t called : one.called) {
        if (called != address) one.text += std::format("PPC_EXTERN_FUNC({});\n", function_name(called));
    }
    if (!one.called.empty()) one.text += "\n";
    one.text += *body;
    return one;
}

std::vector<emit::File> runtime_files(std::string_view context_header) {
    emit::Layout layout;
    layout.context_header = std::string(context_header);
    std::vector<emit::File> files = emit::write_files(driver::register_settings(), layout, 0, [](std::size_t) { return std::string(); });
    std::erase_if(files, [](const emit::File& f) { return f.name.ends_with(".cpp"); });   // (the function table: a program with no functions has none to map)
    return files;
}

// ---- compiling the output ---------------------------------------------------------------------------------------------------

CompileCheck check_compiles(const std::filesystem::path& folder, std::span<const std::string> files, const Compiler& compiler, unsigned jobs) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(compiler.program, ec)) return {std::nullopt, "no C++ compiler (clang-cl, from the Visual Studio install)"};
    if (!std::filesystem::is_directory(compiler.simde, ec)) return {std::nullopt, "the SIMDe headers are not in the tree (src/recompile/xenonrecomp/thirdparty/simde)"};
    fs::ScopedTempDir objects("cb-recompile");
    const std::vector<std::string> names(files.begin(), files.end());
    parallel::ThreadPool threads(std::max(1u, jobs));
    const auto compile = [&](const std::string& name) -> CompileCheck {
        process::ProcessSpec spec;
        spec.argv = {fs::to_text(compiler.program), "/nologo", "/std:c++20", "/Od", "-fno-strict-aliasing", "-Wno-everything", "/I" + fs::to_text(folder),
                     "/I" + fs::to_text(compiler.simde), "/c", "/Fo" + fs::to_text(objects.path() / (name + ".obj")), fs::to_text(folder / fs::from_text(name))};
        spec.env = compiler.environment;
        spec.timeout = std::chrono::minutes(30);
        const process::ProcessResult r = process::run(spec);
        std::string message = text::sanitize_utf8(as_text(r.out)) + text::sanitize_utf8(as_text(r.err));   // (clang-cl reports errors on stdout)
        if (message.size() > 3000) message.resize(3000);
        return {r.exit_code == 0, std::move(message)};
    };
    const std::vector<CompileCheck> results = parallel::parallel_map(threads, names, compile);
    for (std::size_t i = 0; i < results.size(); ++i) {
        if (!results[i].compiles.value_or(false)) return {false, (names.size() > 1 ? names[i] + ":\n" : std::string()) + results[i].message};
    }
    return {true, {}};
}

}  // namespace cb::recompile::standalone

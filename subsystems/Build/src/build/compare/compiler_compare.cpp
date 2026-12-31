#include "build/compare/compiler_compare.hpp"

#include <algorithm>
#include <chrono>
#include <format>

#include "build/own_compiler.hpp"
#include "build/tools.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"
#include "formats/omf.hpp"
#include "symbols/libraries/coff.hpp"
#include "toolchain/microsoft_switches.hpp"

namespace cb::build::compare {

namespace stdfs = std::filesystem;

namespace {

// The bytes after a function's end that only bring the next one to an even address.
void drop_padding(FunctionCode& f) {
    const auto ends_function = [&](std::size_t n) {   // ret, retf, and both with a count
        const auto at = [&](std::size_t back) { return n >= back ? f.code[n - back] : std::uint8_t{0}; };
        return at(1) == 0xC3 || at(1) == 0xCB || at(3) == 0xC2 || at(3) == 0xCA;
    };
    const std::size_t n = f.code.size();
    if (n > 1 && f.filled[n - 1] == 0 && (f.code[n - 1] == 0x90 || f.code[n - 1] == 0x00) && ends_function(n - 1)) {
        f.code.pop_back();
        f.filled.pop_back();
    }
}

std::string first_error(std::string_view said, int exit_code = 0) {
    for (const std::string_view line : text::lines(said))
        if (line.find("rror") != std::string_view::npos) return std::string(text::trim(line));
    const std::string_view all = text::trim(said);
    return all.empty() ? std::format("refused without a word, exit code {}", exit_code) : std::string(all);
}

std::vector<stdfs::path> c_files(const stdfs::path& folder) {
    std::vector<stdfs::path> out;
    for (const auto& entry : stdfs::directory_iterator(folder))
        if (entry.is_regular_file() && text::iequals(fs::to_text(entry.path().extension()), ".c")) out.push_back(entry.path());
    std::sort(out.begin(), out.end());
    return out;
}

// What stands between two 32-bit functions of one section: nop, int 3, zeros, and with /Ox instructions of two to seven bytes that change nothing.
const std::vector<std::vector<std::uint8_t>>& fillers_32() {
    static const std::vector<std::vector<std::uint8_t>> all = {
        {0x8D, 0xA4, 0x24, 0, 0, 0, 0}, {0x8D, 0x9B, 0, 0, 0, 0}, {0x05, 0, 0, 0, 0}, {0x8D, 0x64, 0x24, 0}, {0x8D, 0x49, 0}, {0x8B, 0xFF}, {0x90}, {0xCC}, {0x00}};
    return all;
}

// Takes away what stands behind the function's end: its last return, or its last table of jumps.
void drop_padding_32(FunctionCode& f) {
    const auto returns_at = [&](std::size_t end) { return f.code[end - 1] == 0xC3 || (end >= 3 && f.code[end - 3] == 0xC2); };
    const auto ends_with = [&](std::size_t end, const std::vector<std::uint8_t>& filler) {
        if (filler.size() >= end) return false;
        for (std::size_t i = 0; i < filler.size(); ++i)
            if (f.filled[end - filler.size() + i] != 0 || f.code[end - filler.size() + i] != filler[i]) return false;
        return true;
    };
    std::size_t end = f.code.size();
    while (!returns_at(end)) {
        const auto& all = fillers_32();
        const auto filler = std::find_if(all.begin(), all.end(), [&](const auto& one) { return ends_with(end, one); });
        if (filler == all.end()) break;
        end -= filler->size();
    }
    f.code.resize(end);
    f.filled.resize(end);
}

Functions functions_of_32(ByteView object) {
    Functions out;
    for (symbols::libraries::Function& made : symbols::libraries::coff::functions(object)) {
        FunctionCode f{std::move(made.code), std::move(made.mask)};
        if (f.code.empty()) continue;
        f.filled.resize(f.code.size(), 0);
        for (std::uint8_t& filled : f.filled) filled = filled != 0 ? 1 : 0;
        drop_padding_32(f);
        // (_name: C; _name@8: stdcall; @name@8: fastcall)
        std::string_view bare = made.name;
        if (bare.starts_with('_') || bare.starts_with('@')) bare.remove_prefix(1);
        out.insert_or_assign(std::string(bare.substr(0, bare.find('@'))), std::move(f));
    }
    return out;
}

// The parts of a file's text a compile's folder needs: the file itself and every header beside it.
void copy_sources(const stdfs::path& folder, std::string_view source_name, const stdfs::path& to) {
    fs::write_file(to / fs::from_text(source_name), fs::read_file(folder / fs::from_text(source_name)));
    for (const auto& entry : stdfs::directory_iterator(folder))
        if (entry.is_regular_file() && text::iequals(fs::to_text(entry.path().extension()), ".h"))
            fs::write_file(to / entry.path().filename(), fs::read_file(entry.path()));
}

}  // namespace

stdfs::path Lane::record_of(const stdfs::path& source) const {
    stdfs::path p = source;
    return p.replace_extension(record.empty() ? ".expected" : "." + record + ".expected");
}

std::string Lane::agreed_file() const { return record.empty() ? "agreed.txt" : "agreed." + record + ".txt"; }

bool same_code(const FunctionCode& a, const FunctionCode& b) {
    if (a.code.size() != b.code.size()) return false;
    for (std::size_t i = 0; i < a.code.size(); ++i) {
        if ((a.filled[i] != 0) != (b.filled[i] != 0)) return false;
        if (a.filled[i] == 0 && a.code[i] != b.code[i]) return false;
    }
    return true;
}

std::string code_text(const FunctionCode& code) {
    std::string out;
    for (std::size_t i = 0; i < code.code.size(); ++i) {
        if (i) out += ' ';
        out += code.filled[i] ? std::string("..") : std::format("{:02x}", static_cast<unsigned>(code.code[i]));
    }
    return out;
}

FunctionCode code_from_text(std::string_view text) {
    FunctionCode out;
    for (const std::string_view word : text::split_ws(text)) {
        const bool filled = word == "..";
        const auto value = filled ? std::optional<unsigned>(0) : text::parse_int<unsigned>(word, 16);
        if (word.size() != 2 || !value) throw FormatError("expected code", out.code.size(), "a byte is two hexadecimal digits or '..'");
        out.code.push_back(static_cast<std::uint8_t>(*value));
        out.filled.push_back(filled ? 1 : 0);
    }
    return out;
}

Functions functions_of(ByteView object, Lane::Bits bits) {
    if (bits == Lane::Bits::ThirtyTwo) return functions_of_32(object);
    Functions out;
    for (const auto& [name, bytes] : formats::omf::function_bytes(object)) {
        FunctionCode f{bytes.code, Bytes(bytes.code.size(), 0)};
        for (const std::uint64_t at : bytes.fixup_mask)
            if (at < f.filled.size()) f.filled[at] = 1;
        drop_padding(f);
        // (_name: C; NAME: pascal; @name: a fastcall one)
        std::string_view bare = name;
        if (bare.starts_with('_') || bare.starts_with('@')) bare.remove_prefix(1);
        out.insert_or_assign(text::lower(bare), std::move(f));
    }
    return out;
}

std::vector<Compiled> parse_expected(std::string_view text) {
    std::vector<Compiled> out;
    for (const std::string_view raw : text::lines(text)) {
        const std::string_view line = text::trim(raw);
        if (line.empty()) continue;
        if (line.starts_with("# ")) {
            out.push_back({std::string(line.substr(2)), {}, {}});
            continue;
        }
        const std::size_t space = line.find(' ');
        if (out.empty() || space == std::string_view::npos) throw FormatError("expected code", 0, "a function is its name and its bytes, after its switches");
        if (line.starts_with("! ")) out.back().refused = std::string(line.substr(2));
        else out.back().functions.insert_or_assign(std::string(line.substr(0, space)), code_from_text(line.substr(space + 1)));
    }
    return out;
}

std::string expected_text(const std::vector<Compiled>& compiled) {
    std::string out;
    for (const Compiled& c : compiled) {
        out += "# " + c.switches + "\n";
        if (!c.refused.empty()) out += "! " + c.refused + "\n";
        for (const auto& [name, code] : c.functions) out += name + " " + code_text(code) + "\n";
    }
    return out;
}

std::vector<std::string> switches_of(std::string_view source, std::string_view fallback) {
    constexpr std::string_view kStart = "/* switches:";
    const std::size_t end = source.find("*/");
    if (!source.starts_with(kStart) || end == std::string_view::npos) return {std::string(fallback)};
    std::vector<std::string> out;
    const std::string_view list = source.substr(kStart.size(), end - kStart.size());
    for (const std::string_view set : text::split(list, ';'))
        if (!text::trim(set).empty()) out.emplace_back(text::trim(set));
    return out;
}

Compiled compile_ours(const stdfs::path& folder, std::string_view source_name, std::string_view switches, const Lane& lane) {
    const bool is_32 = lane.is_32();
    const fs::ScopedTempDir work("cbcc");
    copy_sources(folder, source_name, work.path());
    Compiled out{std::string(switches), {}, {}};
    if (lane.own_front) {
        std::vector<std::string> own{"/c", "/Zl", "/Foo.obj", std::string(source_name)};
        for (const std::string_view word : text::split_ws(switches)) own.emplace_back(word);
        const tools::Run run = tools::compile_c(is_32 ? tools::Bits::ThirtyTwo : tools::Bits::Sixteen, own, work.path());
        if (run.exit_code == 0) out.functions = functions_of(fs::read_file(work.path() / "o.obj"), lane.bits);
        else out.refused = first_error(run.out);
        return out;
    }
    std::vector<std::string> args = is_32 ? toolchain::compiler_arguments_32(switches) : toolchain::compiler_arguments(switches);
    args.push_back("-fo=o.obj");
    args.emplace_back(source_name);
    const tools::Run run = tools::compile(is_32 ? tools::Compiler::I386 : tools::Compiler::I86, args, work.path());
    if (run.exit_code == 0) out.functions = functions_of(fs::read_file(work.path() / "o.obj"), lane.bits);
    else out.refused = first_error(run.out + run.err);
    return out;
}

std::string microsoft_object(const stdfs::path& microsoft, const stdfs::path& folder, std::string_view source_name, std::string_view switches) {
    const stdfs::path root = stdfs::absolute(microsoft).lexically_normal();
    if (!stdfs::is_regular_file(root / "BIN" / "CL.EXE")) throw NotFoundError(root / "BIN" / "CL.EXE", 2, "Microsoft's compiler");
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(root / "BIN" / "CL.EXE"), "/nologo", "/c", "/W0"};
    for (const std::string_view f : text::split_ws(switches)) spec.argv.emplace_back(f);
    spec.argv.insert(spec.argv.end(), {"/FoO.OBJ", std::string(source_name)});
    spec.cwd = folder;
    spec.env_remove = sys::environment_names();   // (a long environment stops it)
    spec.env = {{"PATH", fs::to_text(root / "BIN")}, {"INCLUDE", fs::to_text(root / "INCLUDE")}, {"TMP", "."}, {"TEMP", "."},
                {"SystemRoot", env::get("SystemRoot").value_or("C:\\Windows")}};
    spec.timeout = std::chrono::minutes(2);
    const process::ProcessResult ran = process::run(spec);
    if (ran.ok() && stdfs::is_regular_file(folder / "O.OBJ")) return {};
    // (the compiler names the source on a line of its own, whatever comes of it; what its second pass says is lost when both outputs are one)
    std::string said;
    for (const std::string all = text::from_latin1(ran.out) + "\n" + text::from_latin1(ran.err); const std::string_view line : text::lines(all))
        if (!text::iequals(text::trim(line), source_name)) said += std::string(line) + "\n";
    return ran.timed_out ? "timed out" + (text::trim(said).empty() ? std::string() : ": " + first_error(said)) : first_error(said, ran.exit_code);
}

Compiled compile_microsoft(const stdfs::path& microsoft, const stdfs::path& folder, std::string_view source_name, std::string_view switches,
                           Lane::Bits bits) {
    const fs::ScopedTempDir work("cl16");
    copy_sources(folder, source_name, work.path());
    Compiled out{std::string(switches), {}, microsoft_object(microsoft, work.path(), source_name, switches)};
    if (out.refused.empty()) out.functions = functions_of(fs::read_file(work.path() / "O.OBJ"), bits);
    return out;
}

std::vector<Row> compare_folder(const stdfs::path& folder, std::size_t jobs, const Lane& lane) {
    std::vector<stdfs::path> files = c_files(folder);
    std::erase_if(files, [&](const stdfs::path& f) { return !stdfs::is_regular_file(lane.record_of(f)); });
    std::vector<std::vector<Row>> of_file(files.size());
    parallel::ThreadPool pool(std::max<std::size_t>(jobs, 1));
    parallel::parallel_for(pool, files.size(), [&](std::size_t i) {
        const std::string name = fs::to_text(files[i].filename());
        for (const Compiled& expected : parse_expected(fs::read_text(lane.record_of(files[i])))) {
            if (!expected.refused.empty()) continue;
            const Compiled ours = compile_ours(folder, name, expected.switches, lane);
            for (const auto& [function, code] : expected.functions) {
                Row row{name, expected.switches, function, code, std::nullopt, ours.refused, false};
                if (const FunctionCode* made = ours.functions.find(function)) {
                    row.ours = *made;
                    row.same = same_code(*made, code);
                }
                of_file[i].push_back(std::move(row));
            }
        }
    });
    std::vector<Row> out;
    for (std::vector<Row>& rows : of_file) std::move(rows.begin(), rows.end(), std::back_inserter(out));
    return out;
}

Recorded record_folder(const stdfs::path& microsoft, const stdfs::path& folder, std::string_view fallback, std::size_t jobs, const Lane& lane) {
    const std::vector<stdfs::path> files = c_files(folder);
    std::vector<Recorded> of_file(files.size());
    parallel::ThreadPool pool(std::max<std::size_t>(jobs, 1));
    parallel::parallel_for(pool, files.size(), [&](std::size_t i) {
        std::vector<Compiled> made;
        for (const std::string& switches : switches_of(fs::read_text(files[i]), fallback)) {
            made.push_back(compile_microsoft(microsoft, folder, fs::to_text(files[i].filename()), switches, lane.bits));
            of_file[i].files += 1;
            of_file[i].refused += !made.back().refused.empty();
            of_file[i].functions += made.back().functions.size();
        }
        fs::write_text(lane.record_of(files[i]), expected_text(made));
    });
    Recorded sum;
    for (const Recorded& r : of_file) {
        sum.files += r.files;
        sum.refused += r.refused;
        sum.functions += r.functions;
    }
    return sum;
}

std::string agreement_line(const Row& row) { return row.file + "\t" + row.switches + "\t" + row.function; }

std::vector<std::string> report_lines(const std::vector<Row>& rows, const Lane& lane) {
    struct Count {
        std::size_t same = 0, all = 0, refused = 0;
    };
    OrderedMap<std::string, Count> groups;
    Count sum;
    for (const Row& r : rows) {
        Count& group = groups[std::format("{:<16} {:<18}", r.file, r.switches)];
        for (Count* c : {&group, &sum}) {
            c->same += r.same;
            c->all += 1;
            c->refused += !r.ours.has_value();
        }
    }
    const auto line = [](std::string_view name, const Count& c) {
        return std::format("{:<36} {:4} of {:4}{}", name, c.same, c.all, c.refused ? std::format("   ({} not compiled)", c.refused) : "");
    };
    std::vector<std::string> out;
    for (const auto& [name, count] : groups) out.push_back(line(name, count));
    out.push_back(line(lane.is_32() ? "the same as Microsoft's " + lane.record : "the same as Microsoft C 8", sum));
    return out;
}

}  // namespace cb::build::compare

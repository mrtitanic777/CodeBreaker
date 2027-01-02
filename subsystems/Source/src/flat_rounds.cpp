// source/flat_rounds.cpp -- the NASM side of the whole-file x86 writers (flat_rounds.hpp).

#include "source/flat_rounds.hpp"

#include <algorithm>
#include <format>

#include "toolchain/x86asm/x86asm.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "source/x86_dialect.hpp"

namespace cb::source::flat_rounds {

namespace {

bool upper_hex(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); });
}

}  // namespace

Bytes read_all(const std::filesystem::path& path) { return fs::read_file(path); }

std::string tail(std::string_view said, std::size_t n) { return std::string(said.size() > n ? said.substr(said.size() - n) : said); }

Assembled assemble(std::string_view source, const std::filesystem::path& work_given, std::string_view name) {
    // (absolute: the assembler makes a relative name full against `cwd`, which would name the folder twice)
    const std::filesystem::path work = std::filesystem::absolute(work_given);
    Assembled out;
    const std::filesystem::path asm_file = work / (std::string(name) + ".asm");
    const std::filesystem::path image = work / std::string(name);
    std::string map_name = std::string(name) + ".map";   // (named to the assembler without its folder: a [map] line ends a name at a space)
    std::ranges::replace(map_name, ' ', '_');
    out.map = work / map_name;
    fs::make_dirs(work);
    const auto text = text::to_latin1("[map symbols " + map_name + "]\n" + std::string(source));
    fs::write_file(asm_file, text);   // (the source is kept: the writers hand it over)
    std::filesystem::remove(image);
    std::filesystem::remove(out.map);
    // x86asm, CodeBreaker's own assembler (build/x86asm), in memory: the image and the map come back as data. A file the
    // source pulls in by name (`incbin` of a stub) is read from the disk.
    build::x86asm::Request request;
    request.cwd = work.generic_string();
    request.args = {"-f", "bin", "-w-all", "-w+label-orphan", "-o", fs::to_text(image), fs::to_text(asm_file)};
    request.files[asm_file.generic_string()] = Bytes(text.begin(), text.end());
    request.read = [](const std::string& path) -> std::optional<Bytes> {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(fs::from_text(path), ec)) return std::nullopt;
        return fs::read_file(fs::from_text(path));
    };
    const build::x86asm::Result r = build::x86asm::assemble(request);
    for (const auto& [file, bytes] : r.files) fs::write_file(work / fs::from_text(file), bytes);   // (the map's name is relative)
    out.said = r.messages;
    if (r.exit == 0 && std::filesystem::is_regular_file(image)) out.file = image;
    return out;
}

LabelMap read_map(const std::filesystem::path& path) {
    LabelMap labels;
    const std::string content = fs::read_text(path);   // (the lines are views into it: it must outlive the loop)
    for (const std::string_view line : text::lines(content)) {
        const std::vector<std::string_view> parts = text::split_ws(line);
        if (parts.size() != 3 || !upper_hex(parts[0]) || !upper_hex(parts[1])) continue;
        const auto place = text::parse_int<std::uint64_t>(parts[0], 16);
        const auto address = text::parse_int<std::uint64_t>(parts[1], 16);
        if (place && address) labels[std::string(parts[2])] = Label{*address, *place};
    }
    return labels;
}

std::vector<std::size_t> error_lines(std::string_view said) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < said.size(); ++i) {
        if (said[i] != ':') continue;
        std::size_t j = i + 1;
        while (j < said.size() && said[j] >= '0' && said[j] <= '9') ++j;
        if (j == i + 1) continue;
        // (a word NASM does not know, alone on its line, is a label to it: it says so for every one, and calls only a few an error)
        const std::string_view line = said.substr(j, said.find('\n', j) - j);
        if (!line.starts_with(": error") && !(line.starts_with(": warning") && line.find("label-orphan") != std::string_view::npos)) continue;
        if (const auto n = text::parse_int<std::size_t>(said.substr(i + 1, j - i - 1))) out.push_back(*n);
        i = j - 1;
    }
    return out;
}

bool sections_overlap(std::string_view said) {
    const std::size_t at = said.find("fatal: sections ");
    return at != std::string_view::npos && said.substr(at, said.find('\n', at) - at).find(" overlap!") != std::string_view::npos;
}

MasmFile write_masm(std::string_view nasm_text, const std::filesystem::path& work, std::string_view name) {
    const x86_dialect::Printed printed = x86_dialect::to_masm(nasm_text);
    MasmFile out;
    out.source = work / (std::string(name) + ".masm.asm");
    fs::write_file(out.source, as_bytes(printed.text));
    out.verified = printed.verified;
    out.as_bytes = printed.as_bytes;
    out.note = printed.note;
    return out;
}

ReportText report(const std::filesystem::path& program, const FlatReport& r) {
    const std::size_t n = std::max<std::size_t>(1, r.instructions);
    ReportText out;
    out.text = std::format("{}: {} instructions, {} ({}%) written as bytes; {} round{}; {}\n  source: {}\n", program.filename().string(), r.instructions,
                           r.raw, 100 * r.raw / n, r.rounds, r.rounds == 1 ? "" : "s",
                           r.same ? "builds back THE SAME" : r.built ? "built, differs" : "not built", fs::to_text(r.source));
    if (r.masm) {
        out.text += std::format("  masm:   {} ({}{}{})\n", fs::to_text(r.masm->source), r.masm->verified ? "assembles back to the same instructions in x86asm's MASM mode" : "not checked as a whole",
                                r.masm->as_bytes ? std::format("; {} instructions as bytes", r.masm->as_bytes) : std::string(), r.masm->note.empty() ? std::string() : "; " + r.masm->note);
    }
    out.exit_code = r.same ? 0 : 1;
    return out;
}

}  // namespace cb::source::flat_rounds

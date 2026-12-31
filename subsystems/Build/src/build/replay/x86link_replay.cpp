// build/replay/x86link_replay.cpp -- see x86link_replay.hpp.
#include "build/replay/x86link_replay.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <utility>

#include <nlohmann/json.hpp>

#include "build/period_link.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "build/replay/paths.hpp"
#include "build/replay/replay_case.hpp"

namespace cb::build::x86link::replay {

namespace stdfs = std::filesystem;

namespace {

// The messages as compared: CRLF as LF, the banner's first line (it names wlink's build time) left out.
std::string messages(std::string text) {
    text = text::replace_all(text, "\r\n", "\n");
    std::string out;
    for (std::string_view line : text::lines(text)) {
        if (line.starts_with("Open Watcom Linker Version") || line.starts_with("Created on:") || line.starts_with("Link time:")) continue;   // (the build and the time)
        out += std::string(line) + "\n";
    }
    return out;
}

// A PE image with the fields that say when it was linked cleared: the COFF header's TimeDateStamp and the optional header's
// CheckSum (which covers the stamp). wlink.exe writes the link's time there, so two links of the same input differ only in
// them; every other byte is compared.
Bytes without_link_time(Bytes image) {
    auto u32 = [&](std::size_t at) -> std::uint32_t {
        return at + 4 <= image.size() ? image[at] | image[at + 1] << 8 | image[at + 2] << 16 | static_cast<std::uint32_t>(image[at + 3]) << 24 : 0;
    };
    if (image.size() < 0x40) return image;
    // (behind an MZ stub, or at the start: `option nostub`)
    const bool stub = image[0] == 'M' && image[1] == 'Z';
    if (!stub && !(image[0] == 'P' && image[1] == 'E')) return image;
    const std::size_t pe = stub ? u32(0x3C) : 0;
    // (PE, or PL: Phar Lap TNT's PE, `format windows nt tnt`)
    if (pe + 24 + 68 > image.size() || image[pe] != 'P' || (image[pe + 1] != 'E' && image[pe + 1] != 'L') || image[pe + 2] != 0 ||
        image[pe + 3] != 0)
        return image;
    auto clear4 = [&](std::size_t at) {
        for (std::size_t i = 0; i < 4 && at + i < image.size(); ++i) image[at + i] = 0;
    };
    clear4(pe + 8);         // TimeDateStamp
    clear4(pe + 24 + 64);   // CheckSum
    // ... and each debug directory entry's TimeDateStamp (debug codeview: the same link time, again)
    auto u16 = [&](std::size_t at) -> std::uint32_t { return at + 2 <= image.size() ? image[at] | image[at + 1] << 8 : 0; };
    const std::size_t opt = pe + 24;
    const std::uint32_t magic = u16(opt);
    const std::size_t dirs = opt + (magic == 0x20b ? 112 : 96);
    const std::uint32_t debug_rva = u32(dirs + 6 * 8), debug_size = u32(dirs + 6 * 8 + 4);
    const std::size_t sections = opt + u16(pe + 20);
    for (std::uint32_t s = 0, n = u16(pe + 6); debug_rva != 0 && s < n; ++s) {
        const std::size_t h = sections + s * 40;
        const std::uint32_t va = u32(h + 12), vsize = std::max(u32(h + 8), u32(h + 16)), raw = u32(h + 20);
        if (debug_rva < va || debug_rva >= va + vsize) continue;
        for (std::uint32_t e = 0; e + 28 <= debug_size; e += 28) clear4(raw + (debug_rva - va) + e + 4);
        break;
    }
    return image;
}

bool is_text_input(const std::string& as) {
    const std::string l = text::lower(as);
    return l.ends_with(".lnk") || l.ends_with(".def") || l.ends_with(".txt") || l.ends_with(".cmd");
}

}  // namespace

Outcome one(const stdfs::path& case_dir, const stdfs::path& blobs, const stdfs::path& scratch, const stdfs::path& watcom) {
    Outcome o;
    o.id = case_dir.filename().string();
    // (the link scripts, with their folders mapped, are written where the run had them)
    const ::cb::build::replay::Case c = ::cb::build::replay::set_up(case_dir, blobs, scratch, watcom, is_text_input);
    const auto& map = c.map;
    const auto& root = c.root;
    std::error_code ec;

    // a resource the scripts link in that the capture did not keep (captures before build/capture read `option
    // resource`): the case cannot be linked again, which is said, not counted as a difference
    for (const auto& in : c.json.at("inputs")) {
        if (!is_text_input(in.at("as").get<std::string>())) continue;
        const Bytes b = fs::read_file(blobs / in.at("sha1").get<std::string>());
        const std::string script = text::lower(std::string(b.begin(), b.end()));
        for (std::size_t at = 0; (at = script.find("resource=", at)) != std::string::npos;) {
            at += 9;
            const std::size_t end = script.find_first_of(" \t\r\n,", at);
            const std::string name = script.substr(at, end == std::string::npos ? std::string::npos : end - at);
            bool kept = false;
            for (const auto& held : c.json.at("inputs"))
                if (text::lower(fs::from_text(held.at("as").get<std::string>()).filename().string()) == text::lower(fs::from_text(name).filename().string())) kept = true;
            if (!kept) {
                o.skipped = true;
                o.why = "the capture lacks " + name + " (option resource): not replayable";
                return o;
            }
        }
    }

    auto environment = c.env;
    environment["CB_WLINK"] = "x86link";       // (not our own linker: x86link has to be as wlink.exe)
    const period_link::Run run = period_link::link(c.args, root / "cwd", environment);

    std::vector<std::string> why;
    if (run.exit_code != c.json.at("exit").get<int>()) why.push_back(std::format("exit {} (wlink.exe: {})", run.exit_code, c.json["exit"].get<int>()));
    for (const auto& out : c.json.at("outputs")) {
        const std::string as = out.at("as").get<std::string>();
        const stdfs::path mine = (fs::from_text(map.forward(as)).is_absolute() ? fs::from_text(map.forward(as)) : root / "cwd" / fs::from_text(as));
        const stdfs::path theirs = case_dir / "out" / out.at("file").get<std::string>();
        if (!stdfs::is_regular_file(mine, ec)) {
            why.push_back(as + " not written");
        } else if (text::lower(as).ends_with(".ilk")) {
            // an incremental link's state file: wlink.exe's own runs differ in it (it keeps heap addresses and times), so it
            // is enough that it is written
        } else if (text::lower(as).ends_with(".map")) {   // a map names the folders: compared with them mapped back
            if (messages(map.backward(fs::read_text(mine))) != messages(fs::read_text(theirs))) why.push_back(as + " differs");
        } else if (without_link_time(fs::read_file(mine)) != without_link_time(fs::read_file(theirs))) {
            why.push_back(as + " differs");
        }
    }
    const std::string out_mine = messages(map.backward(run.out)), err_mine = messages(map.backward(run.err));
    // the messages, stdout then stderr: the 32-bit wlink.exe (binnt) writes its warnings on stdout, the 64-bit one on stderr
    if (out_mine + err_mine != messages(c.json.value("stdout", std::string())) + messages(c.json.value("stderr", std::string())))
        why.push_back("the messages differ");
    ::cb::build::replay::finish(o, c, "x86link", why, run.out, run.err);
    return o;
}

std::vector<Outcome> all(const stdfs::path& corpus, const stdfs::path& scratch, const stdfs::path& watcom, unsigned jobs) {
    return ::cb::build::replay::run_all(
        corpus, [&](const stdfs::path& case_dir, const stdfs::path& blobs) { return one(case_dir, blobs, scratch, watcom); }, jobs);
}

}  // namespace cb::build::x86link::replay

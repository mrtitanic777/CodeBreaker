// build/replay/x86cc_replay.cpp -- see x86cc_replay.hpp.
#include "build/replay/x86cc_replay.hpp"

#include <algorithm>
#include <format>
#include <map>

#include <nlohmann/json.hpp>

#include "build/x86cc/x86cc.hpp"
#include "build/replay/paths.hpp"
#include "build/replay/replay_case.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::build::x86cc::replay {

namespace stdfs = std::filesystem;
using ::cb::build::replay::paths::PathMap;

namespace {

std::string messages(const std::string& text) { return text::replace_all(text, "\r\n", "\n"); }

// An OMF object as compared: the names of the files it was made from mapped back to the recorded run's folders (the
// module's name, THEADR, and each dependency record, COMENT class 0xE9, written for the source and every header it read:
// the linker's make-style check), and the times those records hold cleared (a replay's copies of the files do not keep
// them). Each record so changed is made again with its length and a zero checksum; every other byte is compared as it is.
Bytes as_compared(const Bytes& obj, const PathMap& map) {
    Bytes out;
    std::size_t at = 0;
    auto put = [&](std::uint8_t type, const Bytes& data) {
        out.push_back(type);
        const std::size_t len = data.size() + 1;
        out.push_back(static_cast<std::uint8_t>(len));
        out.push_back(static_cast<std::uint8_t>(len >> 8));
        out.insert(out.end(), data.begin(), data.end());
        out.push_back(0);
    };
    // data[from] is a name's length, its text after: the name mapped back
    auto renamed = [&](Bytes data, std::size_t from) {
        if (from >= data.size() || from + 1 + data[from] > data.size()) return data;
        const std::string name(data.begin() + from + 1, data.begin() + from + 1 + data[from]);
        const std::string back = map.backward(name);
        Bytes made(data.begin(), data.begin() + from);
        made.push_back(static_cast<std::uint8_t>(std::min<std::size_t>(back.size(), 255)));
        made.insert(made.end(), back.begin(), back.begin() + std::min<std::size_t>(back.size(), 255));
        made.insert(made.end(), data.begin() + from + 1 + data[from], data.end());
        return made;
    };
    while (at + 3 <= obj.size()) {
        const std::uint8_t type = obj[at];
        const std::size_t len = obj[at + 1] | obj[at + 2] << 8;
        if (len == 0 || at + 3 + len > obj.size()) break;   // (not OMF, or its end: the rest compared as it is)
        Bytes data(obj.begin() + at + 3, obj.begin() + at + 3 + len - 1);   // (less the checksum)
        if (type == 0x80 || type == 0x82) {
            put(type, renamed(data, 0));
        } else if (type == 0x88 && data.size() >= 2 + 4 && data[1] == 0xE9) {
            for (std::size_t i = 2; i < 6; ++i) data[i] = 0;
            put(type, data.size() > 6 ? renamed(data, 6) : data);
        } else {
            out.insert(out.end(), obj.begin() + at, obj.begin() + at + 3 + len);
        }
        at += 3 + len;
    }
    out.insert(out.end(), obj.begin() + at, obj.end());
    return out;
}

}  // namespace

Outcome one(const stdfs::path& case_dir, const stdfs::path& blobs, const stdfs::path& scratch, const stdfs::path& watcom) {
    Outcome o;
    o.id = case_dir.filename().string();
    const ::cb::build::replay::Case c = ::cb::build::replay::set_up(case_dir, blobs, scratch, watcom);
    const std::string program = c.json.value("program", std::string());
    if (program != "wcc" && program != "wcc386") {
        stdfs::remove_all(c.root);
        throw Error("x86cc replay: " + o.id + " is not a compile (" + program + ")");
    }
    const PathMap& map = c.map;
    const stdfs::path& root = c.root;
    std::error_code ec;

    const Run run = compile(program == "wcc" ? Target::i86 : Target::i386, c.args, root / "cwd", c.env);

    std::vector<std::string> why;
    if (run.exit_code != c.json.at("exit").get<int>())
        why.push_back(std::format("exit {} ({}.exe: {})", run.exit_code, program, c.json["exit"].get<int>()));
    for (const auto& out : c.json.at("outputs")) {
        const std::string as = map.forward(out.at("as").get<std::string>());
        const stdfs::path mine = fs::from_text(as).is_absolute() ? fs::from_text(as) : root / "cwd" / fs::from_text(as);
        const stdfs::path theirs = case_dir / "out" / out.at("file").get<std::string>();
        if (!stdfs::is_regular_file(mine, ec)) {
            why.push_back(out.at("as").get<std::string>() + " not written");
        } else if (text::lower(as).ends_with(".err")) {   // an error file names the folders: compared with them mapped back
            if (messages(map.backward(fs::read_text(mine))) != messages(fs::read_text(theirs))) why.push_back(as + " differs");
        } else if (as_compared(fs::read_file(mine), map) != as_compared(fs::read_file(theirs), PathMap{})) {
            why.push_back(out.at("as").get<std::string>() + " differs");
        }
    }
    if (messages(map.backward(run.out)) != messages(c.json.value("stdout", std::string()))) why.push_back("stdout differs");
    if (messages(map.backward(run.err)) != messages(c.json.value("stderr", std::string()))) why.push_back("stderr differs");
    ::cb::build::replay::finish(o, c, "x86cc", why, run.out, run.err);
    return o;
}

std::vector<Outcome> all(const stdfs::path& corpus, const stdfs::path& scratch, const stdfs::path& watcom, unsigned jobs) {
    return ::cb::build::replay::run_all(
        corpus, [&](const stdfs::path& case_dir, const stdfs::path& blobs) { return one(case_dir, blobs, scratch, watcom); }, jobs);
}

}  // namespace cb::build::x86cc::replay

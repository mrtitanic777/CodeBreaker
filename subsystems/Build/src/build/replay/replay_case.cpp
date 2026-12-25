// build/replay/replay_case.cpp -- see replay_case.hpp.
#include "build/replay/replay_case.hpp"

#include <algorithm>
#include <atomic>
#include <thread>

#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::build::replay {

namespace stdfs = std::filesystem;
using paths::slashes;

Case set_up(const stdfs::path& case_dir, const stdfs::path& blobs, const stdfs::path& scratch, const stdfs::path& watcom,
            const std::function<bool(const std::string&)>& text_input) {
    Case c;
    c.json = nlohmann::json::parse(fs::read_text(case_dir / "case.json"));
    c.root = stdfs::absolute(scratch).lexically_normal() / case_dir.filename().string();   // (absolute: the run is inside the case's folder)
    std::error_code ec;
    stdfs::remove_all(c.root, ec);
    fs::make_dirs(c.root / "cwd");

    c.map.add(c.json.at("cwd").get<std::string>(), c.root / "cwd");
    if (c.json.contains("env"))
        for (const auto& [k, v] : c.json["env"].items()) c.env[k] = v.get<std::string>();
    // the run's OpenWatcom is this one (the same build, wherever it is now): its headers, libraries and wlink.lnk are read from
    // it, not from copies (the captures hold only what the run named)
    if (c.env.contains("WATCOM")) c.map.add(c.env["WATCOM"], watcom);
    int other = 0;
    for (const auto& in : c.json.at("inputs")) {   // any other folder an input was in
        const std::string path = in.at("path").get<std::string>();
        if (c.map.place(path)) continue;
        c.map.add(slashes(fs::to_text(fs::from_text(path).parent_path())), c.root / "other" / std::to_string(other++));
    }
    for (const auto& in : c.json.at("inputs")) {   // the inputs where the run had them
        const stdfs::path to = *c.map.place(in.at("path").get<std::string>());
        if (fs::to_text(to).starts_with(fs::to_text(watcom))) continue;   // (OpenWatcom's own: there already)
        fs::make_dirs(to.parent_path());
        const Bytes bytes = fs::read_file(blobs / in.at("sha1").get<std::string>());
        if (text_input && text_input(in.at("as").get<std::string>())) {
            fs::write_text(to, c.map.forward(std::string(bytes.begin(), bytes.end())));
        } else {
            fs::write_file(to, bytes);
        }
    }
    for (const auto& a : c.json.at("args")) c.args.push_back(c.map.forward(a.get<std::string>()));
    for (auto& [k, v] : c.env) v = c.map.forward(v);
    return c;
}

void finish(Outcome& o, const Case& c, const std::string& tool, const std::vector<std::string>& why, const std::string& out,
            const std::string& err) {
    o.same = why.empty();
    o.why = text::join(why, "; ");
    std::error_code ec;
    if (!o.same) {   // (beside the case: what this run said, to compare with case.json's)
        fs::write_text(c.root / (tool + ".stdout.txt"), out);
        fs::write_text(c.root / (tool + ".stderr.txt"), err);
    } else {
        stdfs::remove_all(c.root, ec);   // (a case that differs is left to look at)
    }
}

std::vector<Outcome> run_all(const stdfs::path& corpus,
                             const std::function<Outcome(const stdfs::path& case_dir, const stdfs::path& blobs)>& one,
                             unsigned jobs) {
    std::vector<stdfs::path> cases;
    for (const auto& e : stdfs::directory_iterator(corpus))
        if (e.is_directory() && stdfs::is_regular_file(e.path() / "case.json")) cases.push_back(e.path());
    std::sort(cases.begin(), cases.end());
    std::vector<Outcome> out(cases.size());
    std::atomic<std::size_t> next = 0;
    auto work = [&] {
        for (std::size_t i = next++; i < cases.size(); i = next++) {
            try {
                out[i] = one(cases[i], corpus / "blobs");
            } catch (const std::exception& e) {
                out[i] = {.id = cases[i].filename().string(), .same = false, .why = std::string("could not replay: ") + e.what()};
            }
        }
    };
    {
        std::vector<std::jthread> others;
        for (unsigned i = 1; i < jobs; ++i) others.emplace_back(work);
        work();
    }
    return out;
}

}  // namespace cb::build::replay

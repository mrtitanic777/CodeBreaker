#include "core/process.hpp"


#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <format>
#include <thread>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::process {

// ---- quoting ------------------------------------------------------------------------------------------

std::string quote_arg(std::string_view arg) {
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string_view::npos) return std::string(arg);
    std::string out = "\"";
    std::size_t backslashes = 0;
    for (char c : arg) {
        if (c == '\\') {
            ++backslashes;
            continue;
        }
        if (c == '"') {
            out.append(backslashes * 2 + 1, '\\');   // double the run before a quote, then escape the quote
            out.push_back('"');
        } else {
            out.append(backslashes, '\\');
            out.push_back(c);
        }
        backslashes = 0;
    }
    out.append(backslashes * 2, '\\');   // a trailing run must not escape the closing quote
    out.push_back('"');
    return out;
}

namespace {
std::vector<InProcess>& in_process_hooks() {
    static std::vector<InProcess> hooks;
    return hooks;
}
}  // namespace

void add_in_process(InProcess hook) { in_process_hooks().push_back(std::move(hook)); }

namespace {
std::vector<Watch>& watches() {
    static std::vector<Watch> list;
    return list;
}
}  // namespace

void add_watch(Watch watch) { watches().push_back(std::move(watch)); }

std::vector<std::shared_ptr<void>> watch_before(const ProcessSpec& spec) {
    std::vector<std::shared_ptr<void>> notes;
    for (const Watch& w : watches()) notes.push_back(w.before ? w.before(spec) : nullptr);
    return notes;
}

void watch_after(const std::vector<std::shared_ptr<void>>& notes, const ProcessSpec& spec, const ProcessResult& result) {
    for (std::size_t i = 0; i < notes.size() && i < watches().size(); ++i) {
        if (notes[i] && watches()[i].after) watches()[i].after(notes[i], spec, result);
    }
}

std::optional<ProcessResult> run_in_process(const ProcessSpec& spec) {
    if (spec.argv.empty()) return std::nullopt;
    std::optional<ProcessResult> r;
    for (const InProcess& hook : in_process_hooks()) {
        if ((r = hook(spec))) break;
    }
    if (!r) return r;
    // the streams where a started program's would have gone
    if (spec.err.mode == Capture::Merge) {   // stderr into stdout
        r->out.insert(r->out.end(), r->err.begin(), r->err.end());
        r->err.clear();
    }
    auto deliver = [](const Capture& where, Bytes& text, std::FILE* console) {
        switch (where.mode) {
            case Capture::Collect:
            case Capture::Merge: break;
            case Capture::Inherit:
                if (!text.empty()) std::fwrite(text.data(), 1, text.size(), console);
                std::fflush(console);
                text.clear();
                break;
            case Capture::Discard: text.clear(); break;
            case Capture::File: {
                Bytes all = where.append && std::filesystem::exists(where.file) ? fs::read_file(where.file) : Bytes{};
                all.insert(all.end(), text.begin(), text.end());
                fs::write_file(where.file, all);
                text.clear();
                break;
            }
        }
    };
    deliver(spec.out, r->out, stdout);
    deliver(spec.err, r->err, stderr);
    return r;
}

std::vector<std::string> as_started(std::vector<std::string> argv) {
    if (argv.empty()) return argv;
    std::string name = text::lower(argv[0].substr(argv[0].find_last_of("/\\") + 1));
    if (name.ends_with(".exe")) name.resize(name.size() - 4);
    if (name != "java" && name != "javac") return argv;
    for (const std::string& a : argv)
        if (a.starts_with("-Xm") || a.starts_with("-J-Xm") || a.starts_with("-XX:InitialHeap")) return argv;
    argv.insert(argv.begin() + 1, name == "java" ? "-Xms16m" : "-J-Xms16m");
    return argv;
}

std::string command_line(const std::vector<std::string>& argv) {
    std::string out;
    for (const auto& a : argv) {
        if (!out.empty()) out.push_back(' ');
        out += quote_arg(a);
    }
    return out;
}
ProcessResult run_checked(const ProcessSpec& spec) {
    ProcessResult r = run(spec);
    std::string tool = spec.argv.empty() ? std::string() : spec.argv[0];
    std::string output(as_text(r.out));
    output += as_text(r.err);
    if (r.timed_out) throw TimeoutError(tool, output);
    if (r.exit_code != 0) throw ToolError(tool, r.exit_code, output);
    return r;
}
}  // namespace cb::process

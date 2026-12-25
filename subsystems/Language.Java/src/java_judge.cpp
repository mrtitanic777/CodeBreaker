#include "translate/java_judge.hpp"

#include <algorithm>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"

namespace cb::translate::java_judge {

namespace stdfs = std::filesystem;

namespace {

constexpr std::chrono::minutes kJavacTimeout{10};
constexpr std::size_t kJavacLogTail = 1500;

std::string decode(const Bytes& b) { return text::sanitize_utf8(as_text(b)); }

}  // namespace

Run java(const std::optional<Jdk>& jdk, const stdfs::path& src_dir, std::string_view main, const stdfs::path& work,
         const JavaOptions& options) {
    if (!jdk) return {.log = "no JDK"};
    program_judge::fresh_folder(work);
    const stdfs::path classes = work / "classes";
    fs::make_dirs(classes);

    std::vector<std::string> sources;
    std::error_code ec;
    for (stdfs::recursive_directory_iterator it(src_dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file() && it->path().extension() == ".java") sources.push_back(text::replace_all(fs::to_text(it->path()), "\\", "/"));
    }
    std::ranges::sort(sources);
    std::vector<std::string> listed;
    for (const std::string& s : sources) listed.push_back("\"" + s + "\"");
    const stdfs::path listing = work / "files.txt";
    fs::write_text(listing, text::join(listed, "\n"));

    std::string cp = fs::to_text(classes);
    for (const stdfs::path& entry : options.classpath) cp += fs::kPathListSeparator + fs::to_text(entry);
    const process::ProcessResult built = process::run({
        .argv = {fs::to_text(jdk->javac), "-nowarn", "-encoding", "UTF-8", "-d", fs::to_text(classes), "-cp", cp,
                 "@" + fs::to_text(listing)},
        .err = process::Capture::Merge,
        .timeout = std::chrono::duration_cast<std::chrono::milliseconds>(kJavacTimeout)});
    if (built.timed_out) throw TimeoutError("javac", decode(built.out));
    if (built.exit_code != 0) return {.log = std::string(program_judge::tail(decode(built.out), kJavacLogTail))};

    process::ProcessSpec spec;
    spec.argv = {fs::to_text(jdk->jvm), "-cp", cp, std::string(main)};
    spec.argv.insert(spec.argv.end(), options.args.begin(), options.args.end());
    spec.timeout = std::chrono::duration_cast<std::chrono::milliseconds>(options.timeout);
    const process::ProcessResult ran = process::run(spec);
    if (ran.timed_out) return {.ok = true, .exit = std::nullopt, .out = "", .err = "timeout", .log = ""};
    return {.ok = true, .exit = ran.exit_code, .out = decode(ran.out), .err = decode(ran.err)};
}

}  // namespace cb::translate::java_judge

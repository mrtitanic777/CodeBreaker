// app/update.cpp -- a newer CodeBreaker: asking GitHub, downloading, and putting the files in place (update.hpp says how).
#include "app/update.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <set>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

#include "app/convert.hpp"
#include "base/config.hpp"
#include "core/cli.hpp"
#include "core/crypto.hpp"
#include "core/data_file.hpp"
#include "core/env.hpp"
#include "core/file_lock.hpp"
#include "core/fs.hpp"
#include "core/http.hpp"
#include "core/io.hpp"
#include "core/json.hpp"
#include "core/log.hpp"
#include "core/parts.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"
#include "core/version.hpp"
#include "formats/zip.hpp"

namespace cb::app::update {

namespace stdfs = std::filesystem;

namespace {

constexpr std::string_view kUpNewest = "https://api.github.com/repos/mrtitanic777/CodeBreaker/releases/latest";
constexpr std::string_view kUpDownloads = "https://github.com/mrtitanic777/CodeBreaker/releases/download/";
constexpr std::string_view kUpListName = "installed-files.txt";   // in Installation::root
constexpr std::uint64_t kUpPart = 4u << 20;                       // a download is asked for in parts of this size
constexpr std::int64_t kUpBetweenLooks = 20 * 60 * 60;            // seconds

// The folder an update works in, inside the installation (so that a file is moved in, not copied):
//   lock       held by the process at work
//   package.zip, new\   what was downloaded, and the files to move in
//   plan.txt   the moves, written whole before the first one:  add|replace|remove TAB name
//   old\       the files moved out
//   done       the last move was made
struct UpWork {
    explicit UpWork(const Installation& here) : folder(here.root / ".update") {}
    stdfs::path folder;
    stdfs::path zip() const { return folder / "package.zip"; }
    stdfs::path fresh() const { return folder / "new"; }
    stdfs::path old() const { return folder / "old"; }
    stdfs::path plan() const { return folder / "plan.txt"; }
    stdfs::path done() const { return folder / "done"; }
    stdfs::path lock() const { return folder / "lock"; }
};

bool up_is_file(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::is_regular_file(fs::long_path(p), ec);
}

// ---- the list of a package's files: a line each, SHA-256, two spaces, the name with '/' (as sha256sum writes it)

std::map<std::string, std::string> up_read_list(std::string_view text) {
    std::map<std::string, std::string> files;
    while (!text.empty()) {
        const std::size_t eol = text.find('\n');
        std::string_view line = text.substr(0, eol);
        text = eol == std::string_view::npos ? std::string_view() : text.substr(eol + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.size() > 66 && line.substr(64, 2) == "  ") files.emplace(line.substr(66), line.substr(0, 64));
    }
    return files;
}

std::string up_slashes(std::string name) {
    std::replace(name.begin(), name.end(), '\\', '/');
    return name;
}

std::string up_sha256(ByteView data) { return crypto::to_hex(crypto::sha256(data)); }

// ---- moving files

// A move that waits a little for a file somebody else is reading (a virus scanner looks at each new one).
void up_move(const stdfs::path& from, const stdfs::path& to) {
    fs::make_dirs(to.parent_path());
    std::error_code ec;
    for (int attempt = 0; attempt < 20; ++attempt) {
        stdfs::rename(fs::long_path(from), fs::long_path(to), ec);
        if (!ec) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    throw UpdateError(fs::to_text(from) + " cannot be moved. Another program may be using it: close it and try again. (" + ec.message() + ")");
}

struct UpStep {
    enum class Kind { Add, Replace, Remove } kind;
    std::string name;
};

std::string up_plan_text(const std::vector<UpStep>& steps) {
    std::string text;
    for (const UpStep& s : steps) text += std::string(s.kind == UpStep::Kind::Add ? "add" : s.kind == UpStep::Kind::Replace ? "replace" : "remove") + "\t" + s.name + "\n";
    return text;
}

std::vector<UpStep> up_read_plan(const std::string& text) {
    std::vector<UpStep> steps;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t eol = std::min(text.find('\n', at), text.size());
        const std::string line = text.substr(at, eol - at);
        at = eol + 1;
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        const std::string kind = line.substr(0, tab);
        steps.push_back({kind == "add" ? UpStep::Kind::Add : kind == "replace" ? UpStep::Kind::Replace : UpStep::Kind::Remove, line.substr(tab + 1)});
    }
    return steps;
}

stdfs::path up_under(const stdfs::path& folder, const std::string& name) {
    const std::optional<stdfs::path> p = fs::safe_join(folder, name);
    if (!p) throw UpdateError("the package names a file outside its folder: " + name);
    return *p;
}

void up_do(const Installation& here, const UpWork& work, const UpStep& s) {
    const stdfs::path place = up_under(here.top, s.name);
    if (s.kind != UpStep::Kind::Add) up_move(place, up_under(work.old(), s.name));
    if (s.kind != UpStep::Kind::Remove) up_move(up_under(work.fresh(), s.name), place);
}

// Every step that was made, taken back; which ones were is read from where the files are now.
void up_undo(const Installation& here, const UpWork& work, const std::vector<UpStep>& steps) {
    for (auto s = steps.rbegin(); s != steps.rend(); ++s) {
        const stdfs::path place = up_under(here.top, s->name), fresh = up_under(work.fresh(), s->name), old = up_under(work.old(), s->name);
        if (s->kind != UpStep::Kind::Remove && !up_is_file(fresh) && up_is_file(place)) up_move(place, fresh);
        if (s->kind != UpStep::Kind::Add && up_is_file(old)) up_move(old, place);
    }
}

// The plan goes first: without it, whatever is left of the folder is only something to delete.
void up_clean(const UpWork& work) {
    std::error_code ec;
    stdfs::remove(work.plan(), ec);
    if (up_is_file(work.plan())) return;
    for (const stdfs::path& folder : {work.fresh(), work.old()}) {   // (a program still running keeps its old file: the next start deletes it)
        std::vector<stdfs::path> files;
        for (stdfs::recursive_directory_iterator it(fs::long_path(folder), ec), end; !ec && it != end; it.increment(ec)) files.push_back(it->path());
        for (auto f = files.rbegin(); f != files.rend(); ++f) {
            std::error_code ignored;
            stdfs::permissions(*f, stdfs::perms::owner_write, stdfs::perm_options::add, ignored);
            stdfs::remove(*f, ignored);
        }
        stdfs::remove(fs::long_path(folder), ec);
        ec.clear();
    }
    for (const stdfs::path& file : {work.zip(), work.done(), work.lock()}) stdfs::remove(file, ec);
    stdfs::remove(work.folder, ec);
}

// ---- the release

std::vector<int> up_numbers(std::string_view version) {
    if (!version.empty() && (version.front() == 'v' || version.front() == 'V')) version.remove_prefix(1);
    std::vector<int> numbers;
    while (!version.empty()) {
        std::size_t n = 0;
        int value = 0;
        while (n < version.size() && version[n] >= '0' && version[n] <= '9' && n < 6) value = value * 10 + (version[n++] - '0');
        if (n == 0 || (n < version.size() && version[n] != '.') || n + 1 == version.size()) return {};
        numbers.push_back(value);
        version.remove_prefix(std::min(n + 1, version.size()));
    }
    while (!numbers.empty() && numbers.size() < 4) numbers.push_back(0);
    return numbers;
}

void up_replace(std::string& s, std::string_view from, std::string_view to) {
    for (std::size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) s.replace(at, from.size(), to);
}

// A line of Markdown as plain text: no emphasis, code marks, pictures or HTML; a link is its words.
std::string up_plain(std::string_view line) {
    std::string out;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '`' || (c == '*' && i + 1 < line.size() && line[i + 1] == '*') || (c == '*' && i > 0 && line[i - 1] == '*')) continue;
        if (c == '<' && i + 1 < line.size() && (line[i + 1] == '/' || line[i + 1] == '!' || std::isalpha(static_cast<unsigned char>(line[i + 1])) != 0)) {
            const std::size_t end = line.find('>', i);
            if (end != std::string_view::npos) {
                i = end;
                continue;
            }
        }
        if (c == '[' || (c == '!' && i + 1 < line.size() && line[i + 1] == '[')) {
            const std::size_t middle = line.find("](", i), end = middle == std::string_view::npos ? middle : line.find(')', middle);
            if (end != std::string_view::npos) {
                if (c == '[') out += up_plain(line.substr(i + 1, middle - i - 1));
                i = end;
                continue;
            }
        }
        out += c;
    }
    for (const auto& [from, to] : {std::pair<std::string_view, std::string_view>{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"\\|", "|"}}) up_replace(out, from, to);
    // (no control characters: the text is printed and drawn)
    std::erase_if(out, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
    return std::string(text::trim(out));
}

Json up_preferences() {
    try {
        const stdfs::path file = convert::settings_file();
        if (!file.empty() && up_is_file(file)) {
            Json doc = json::load(file);
            if (doc.is_object()) return doc;
        }
    } catch (const std::exception&) {   // (an unreadable setting is no setting)
    }
    return Json::object();
}

void up_remember(const char* key, const Json& value) {
    try {
        const stdfs::path file = convert::settings_file();
        if (file.empty()) return;
        Json doc = up_preferences();
        doc[key] = value;
        fs::make_dirs(file.parent_path());
        json::save(file, doc);
    } catch (const std::exception&) {
    }
}

std::int64_t up_now() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

void up_download(const Release& release, const stdfs::path& file, const Progress& progress) {
    crypto::Hasher hasher(crypto::Hasher::Algorithm::Sha256);
    fs::write_file(file, {});
    for (std::uint64_t done = 0; done < release.size;) {
        if (progress && !progress({Stage::Downloading, done, release.size})) throw UpdateStopped("the update was stopped; nothing was changed");
        const std::uint64_t end = std::min(release.size, done + kUpPart);
        http::Options options;
        options.range = std::to_string(done) + "-" + std::to_string(end - 1);
        Bytes part;
        for (int attempt = 1;; ++attempt) {
            try {
                part = http::get(release.url, options);
                break;
            } catch (const http::HttpError& e) {   // a connection that breaks is tried again; an answer that says no is not
                if (attempt == 3 || e.status() >= 400) throw UpdateError(std::string("the download failed: ") + e.what());
            }
        }
        if (part.size() != end - done && !(done == 0 && part.size() == release.size)) throw UpdateError("the download is not the size GitHub states");
        hasher.update(part);
        fs::append_file(file, part);
        done += part.size();
    }
    if (crypto::to_hex(hasher.finish()) != release.sha256) throw UpdateError("the download is damaged: its SHA-256 is not the one GitHub states. Nothing was changed");
}

// Takes the work folder for this process, with what an earlier update left in it put right.
file_lock::FileLock up_take(const Installation& here, const UpWork& work) {
    if (here.layout == Layout::Checkout) throw UpdateError("this CodeBreaker was built from source: update it with git, or download a release");
    try {
        fs::make_dirs(work.folder);
        std::optional<file_lock::FileLock> lock = file_lock::try_acquire(work.lock());
        if (!lock) throw UpdateError("another CodeBreaker is updating this copy already");
        if (up_is_file(work.plan()) && !up_is_file(work.done())) up_undo(here, work, up_read_plan(fs::read_text(work.plan())));
        lock->release();
        up_clean(work);
        fs::make_dirs(work.folder);
        lock = file_lock::try_acquire(work.lock());
        if (!lock) throw UpdateError("another CodeBreaker is updating this copy already");
        return std::move(*lock);
    } catch (const IoError& e) {
        throw UpdateError(std::string("CodeBreaker's folder cannot be written to, so it cannot update itself: ") + e.what());
    }
}

// One: the new program while it comes, and the old one until the next start, both beside the program (a move within a folder).
stdfs::path up_beside(const Installation& here, const char* ending) { return stdfs::path(here.program) += ending; }
constexpr const char* kUpFresh = ".new";
constexpr const char* kUpOld = ".old";

file_lock::FileLock up_take_program(const Installation& here) {
    try {
        fs::make_dirs(here.root);
        std::optional<file_lock::FileLock> lock = file_lock::try_acquire(here.root / ".update-lock");
        if (!lock) throw UpdateError("another CodeBreaker is updating this copy already");
        fs::write_file(up_beside(here, kUpFresh), {});
        return std::move(*lock);
    } catch (const IoError& e) {
        throw UpdateError("CodeBreaker cannot change the folder it is in, so it cannot update itself: " + std::string(e.what()));
    }
}

// Whether the new program starts on this computer and is the version it should be: asked before the old one is moved.
void up_try_program(const stdfs::path& fresh, const std::string& version) {
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(fresh), "version"};
    spec.timeout = std::chrono::seconds(120);   // (a virus scanner reads all of it first)
    std::string said;
    try {
        const process::ProcessResult r = process::run(spec);
        said = std::string(as_text(r.out)) + std::string(as_text(r.err));
        if (r.ok() && said.find(version) != std::string::npos) return;
    } catch (const std::exception& e) {
        said = e.what();
    }
    throw UpdateError("the new CodeBreaker did not pass its test start on this computer, so the one you have stays. It said: " + std::string(text::trim(std::string_view(said).substr(0, 300))));
}

void up_need_space(const Installation& here, std::uint64_t bytes) {
    std::error_code ec;
    const stdfs::space_info space = stdfs::space(here.top, ec);
    if (!ec && space.available < bytes)
        throw UpdateError("the update needs " + std::to_string((bytes >> 20) + 1) + " MB of free space on the disk CodeBreaker is on; it has " + std::to_string(space.available >> 20) + " MB");
}

// The folder every file of the package is in ("CodeBreaker-4.1.0-win64/"), or "" when there is none.
std::string up_wrapper(const std::vector<std::pair<std::string, const formats::ZipArchive::Entry*>>& files) {
    if (files.empty()) return {};
    const std::size_t slash = files.front().first.find('/');
    if (slash == std::string::npos) return {};
    const std::string first = files.front().first.substr(0, slash + 1);
    return std::all_of(files.begin(), files.end(), [&](const auto& f) { return f.first.starts_with(first); }) ? first : std::string();
}

bool up_is_binary(const std::string& name) {
    const std::string lower = text::lower(name);
    return lower.ends_with(".exe") || lower.ends_with(".dll") || lower.starts_with("bin/");   // (Linux's programs have no ending)
}

// A program or a script: Linux starts a file only when it is marked as one, which a file written here is not.
void up_mark_program(const stdfs::path& file, ByteView data) {
    const std::string_view start = as_text(data.first(std::min<std::size_t>(data.size(), 4)));
    if (start != "\x7F" "ELF" && !start.starts_with("#!")) return;
    std::error_code ec;
    stdfs::permissions(file, stdfs::perms::owner_exec | stdfs::perms::group_exec | stdfs::perms::others_exec, stdfs::perm_options::add, ec);
    if (ec) throw UpdateError(fs::to_text(file) + " cannot be marked as a program: " + ec.message());
}

Installed up_place(const Installation& here, const UpWork& work, const stdfs::path& zip_file, std::string_view version, const Progress& progress) {
    const formats::ZipArchive zip = formats::ZipArchive::open(zip_file);
    std::vector<std::pair<std::string, const formats::ZipArchive::Entry*>> files;
    std::uint64_t unpacked = 0;
    for (const formats::ZipArchive::Entry& e : zip.entries()) {
        std::string name = e.name;
        while (name.starts_with("./")) name.erase(0, 2);
        if (name.empty() || e.is_directory()) continue;
        files.emplace_back(std::move(name), &e);
        unpacked += e.size;
    }
    if (const std::string wrapper = here.layout != Layout::Usb ? up_wrapper(files) : std::string(); !wrapper.empty())
        for (auto& f : files) f.first.erase(0, wrapper.size());
    const std::string prefix = here.layout == Layout::Usb ? "CodeBreaker/" : "";
    const std::string list_name = prefix + std::string(kUpListName);
    std::set<std::string> names;   // (as Windows compares them)
    for (const auto& f : files) names.insert(text::lower(f.first));
    const std::vector<std::string> needed = here.layout == Layout::Usb ? std::vector<std::string>{"codebreaker.exe", "codebreaker/win64/codebreaker.exe", "codebreaker/win32/codebreaker.exe"}
                                                                       : std::vector<std::string>{here.layout == Layout::Linux ? "bin/codebreaker" : "bin/codebreaker.exe"};
    for (const std::string& n : needed)
        if (!names.contains(n)) throw UpdateError("the package has no " + n + ", so it is not a CodeBreaker for this installation");
    up_need_space(here, unpacked);

    std::map<std::string, std::string> shipped;   // what came with this version, by lowercase name
    std::map<std::string, std::string> shipped_name;
    if (up_is_file(here.top / fs::from_text(list_name)))
        for (const auto& [name, hash] : up_read_list(fs::read_text(here.top / fs::from_text(list_name)))) {
            shipped[text::lower(name)] = hash;
            shipped_name[text::lower(name)] = name;
        }

    // Unpack what differs. A file the person changed is copied aside first: the new one takes its place.
    Installed result;
    std::vector<UpStep> steps;
    const stdfs::path kept = here.root / fs::from_text("Your changed files before " + std::string(version));
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (progress && i % 64 == 0 && !progress({Stage::Unpacking, i, files.size()})) throw UpdateStopped("the update was stopped; nothing was changed");
        const std::string& name = files[i].first;
        const stdfs::path place = up_under(here.top, name);
        const Bytes data = zip.read(*files[i].second);
        const bool there = up_is_file(place);
        if (there) {
            const Bytes have = fs::read_file(place);
            if (have == data) continue;
            const auto was = shipped.find(text::lower(name));
            if (name != list_name && !up_is_binary(name) && (was == shipped.end() || was->second != up_sha256(have))) {
                const stdfs::path copy = up_under(kept, name);
                fs::make_dirs(copy.parent_path());
                fs::write_file(copy, have);
                result.kept = kept;
            }
        }
        const stdfs::path fresh = up_under(work.fresh(), name);
        fs::make_dirs(fresh.parent_path());
        fs::write_file(fresh, data);
        if (here.layout == Layout::Linux) up_mark_program(fresh, data);
        steps.push_back({there ? UpStep::Kind::Replace : UpStep::Kind::Add, name});
    }
    // What this version no longer has goes, unless the person changed it (a driver left behind would still be loaded).
    for (const auto& [lower, hash] : shipped) {
        const std::string& name = shipped_name[lower];
        if (names.contains(lower)) continue;
        const stdfs::path place = up_under(here.top, name);
        if (up_is_file(place) && up_sha256(fs::read_file(place)) == hash) steps.push_back({UpStep::Kind::Remove, name});
    }
    // The programs and their DLLs go last, together: the shortest time in which they do not match.
    std::stable_partition(steps.begin(), steps.end(), [](const UpStep& s) { return !up_is_binary(s.name); });

    if (progress && !progress({Stage::Installing, 0, steps.size()})) throw UpdateStopped("the update was stopped; nothing was changed");
    fs::write_file_atomic(work.plan(), as_bytes(up_plan_text(steps)));
    try {
        for (std::size_t i = 0; i < steps.size(); ++i) {
            up_do(here, work, steps[i]);
            if (progress && i % 64 == 0) (void)progress({Stage::Installing, i + 1, steps.size()});
        }
        fs::write_file_atomic(work.done(), as_bytes(std::string_view("done\n")));
    } catch (const std::exception& e) {
        up_undo(here, work, steps);
        throw UpdateError(std::string(e.what()) + " Everything is as it was.");
    }
    for (const UpStep& s : steps) {   // the folders that are empty now
        if (s.kind != UpStep::Kind::Remove) continue;
        std::error_code ec;
        for (stdfs::path folder = up_under(here.top, s.name).parent_path(); folder != here.top && stdfs::is_empty(folder, ec) && !ec; folder = folder.parent_path())
            if (!stdfs::remove(folder, ec)) break;
    }
    result.files = steps.size();
    return result;
}

}  // namespace

Installation installation_at(const stdfs::path& root, const stdfs::path& program) {
    Installation here{root, root, Layout::Checkout, {}};
    std::error_code ec;
    if (stdfs::exists(root / ".git", ec)) return here;
    const stdfs::path folder = program.parent_path();
    if (text::lower(fs::to_text(program.extension())) != ".exe") {
        if (program.filename() == "codebreaker" && fs::same_path(folder, root / "bin")) here.layout = Layout::Linux;
        return here;
    }
    if (fs::same_path(folder, root / "bin")) {
        here.layout = Layout::Package;
    } else if ((fs::same_path(folder, root / "win64") || fs::same_path(folder, root / "win32")) && up_is_file(root.parent_path() / "CodeBreaker.exe") &&
               text::lower(fs::to_text(root.filename())) == "codebreaker") {
        here.layout = Layout::Usb;
        here.top = root.parent_path();
    }
    return here;
}

Installation this_installation() {
    // (built from source it has no files in it, and is no download)
    if (parts::has(sys::kWindows ? "Core.dll" : "Core.so")) {
        const stdfs::path program = fs::executable_path(), home = parts::home().folder;
        return {program.parent_path(), home, data_file::is_root(home) ? Layout::One : Layout::Checkout, program};
    }
    return installation_at(config::current().checkout_root(), fs::executable_path());
}

std::string program_name() { return !sys::kWindows ? "CodeBreaker-linux-x64" : sizeof(void*) == 8 ? "CodeBreaker.exe" : "CodeBreaker-32-bit.exe"; }

bool newer(std::string_view a, std::string_view b) {
    const std::vector<int> left = up_numbers(a), right = up_numbers(b);
    return !left.empty() && !right.empty() && left > right;
}

std::vector<std::string> plain_notes(std::string_view markdown) {
    std::vector<std::string> notes;
    bool inside = false;
    while (!markdown.empty()) {
        const std::size_t eol = markdown.find('\n');
        const std::string_view line = text::trim(markdown.substr(0, eol));
        markdown = eol == std::string_view::npos ? std::string_view() : markdown.substr(eol + 1);
        if (line.starts_with("#")) {
            if (inside) break;
            const std::string heading = text::lower(line);
            inside = heading.find("what's new") != std::string::npos || heading.find("what\xE2\x80\x99s new") != std::string::npos;
            continue;
        }
        if (!inside || line.empty()) continue;
        if (line.starts_with("<details")) break;
        if (line.starts_with("|")) {
            std::string row(line.substr(1));
            if (row.ends_with("|")) row.pop_back();
            if (row.find_first_not_of("|-: ") == std::string::npos) {   // the rule under a table's heading: the heading is no news
                if (!notes.empty()) notes.pop_back();
                continue;
            }
            const std::size_t bar = row.find('|');
            const std::string name = up_plain(std::string_view(row).substr(0, bar)), what = bar == std::string::npos ? std::string() : up_plain(std::string_view(row).substr(bar + 1));
            notes.push_back(what.empty() ? name : name + ": " + what);
            continue;
        }
        std::string plain = up_plain(line.starts_with("- ") || line.starts_with("* ") ? line.substr(2) : line);
        if (!plain.empty()) notes.push_back(std::move(plain));
    }
    return notes;
}

Release read_release(std::string_view answer, Layout layout) {
    try {
        const Json doc = json::parse(answer);
        Release r;
        r.version = doc.at("tag_name").get<std::string>();
        if (r.version.starts_with("v")) r.version.erase(0, 1);
        if (up_numbers(r.version).empty()) throw UpdateError("GitHub's newest release has no version number");
        r.page = doc.at("html_url").get<std::string>();
        if (doc.contains("body") && doc["body"].is_string()) r.notes = plain_notes(doc["body"].get<std::string>());
        if (layout == Layout::Checkout) return r;
        const std::string wanted = layout == Layout::One ? program_name() : "CodeBreaker-" + r.version + (layout == Layout::Usb ? ".zip" : layout == Layout::Linux ? "-linux-x64.zip" : "-win64.zip");
        for (const Json& asset : doc.at("assets")) {
            if (asset.at("name").get<std::string>() != wanted) continue;
            const std::string url = asset.at("browser_download_url").get<std::string>();
            const std::string digest = asset.contains("digest") && asset["digest"].is_string() ? asset["digest"].get<std::string>() : std::string();
            if (!url.starts_with(kUpDownloads) && !env::get("CB_UPDATE_FROM")) continue;
            if (!digest.starts_with("sha256:") || digest.size() != 71) continue;   // (nothing to check it by)
            r.url = url;
            r.size = asset.at("size").get<std::uint64_t>();
            r.sha256 = text::lower(digest.substr(7));
        }
        return r;
    } catch (const UpdateError&) {
        throw;
    } catch (const std::exception& e) {
        throw UpdateError(std::string("GitHub's answer cannot be read: ") + e.what());
    }
}

std::optional<Release> look(const Installation& here, std::string_view current) {
    http::Options options;
    options.connect_timeout_ms = 15000;
    options.receive_timeout_ms = 15000;
    Bytes answer;
    try {
        answer = http::get(env::get("CB_UPDATE_FROM").value_or(std::string(kUpNewest)), options);
    } catch (const http::HttpError& e) {
        throw UpdateError(std::string("GitHub cannot be asked for the newest version: ") + e.what());
    }
    Release release = read_release(as_text(answer), here.layout);
    if (!newer(release.version, current)) return std::nullopt;
    return release;
}

Installed install(const Installation& here, const Release& release, const Progress& progress) {
    if (here.layout != Layout::Checkout && release.url.empty()) throw UpdateError("release " + release.version + " has no package for this installation. See " + release.page);
    if (here.layout == Layout::One) {
        file_lock::FileLock lock = up_take_program(here);
        const stdfs::path fresh = up_beside(here, kUpFresh);
        try {
            up_need_space(here, release.size);
            up_download(release, fresh, progress);
            if (progress && !progress({Stage::Installing, 0, 1})) throw UpdateStopped("the update was stopped; nothing was changed");
            up_mark_program(fresh, fs::read_file(fresh));
            up_try_program(fresh, release.version);
            return install_program(here, fresh);
        } catch (...) {
            std::error_code ec;
            stdfs::remove(fresh, ec);
            throw;
        }
    }
    const UpWork work(here);
    file_lock::FileLock lock = up_take(here, work);
    try {
        up_need_space(here, release.size);
        up_download(release, work.zip(), progress);
        Installed done = up_place(here, work, work.zip(), release.version, progress);
        lock.release();
        up_clean(work);
        return done;
    } catch (...) {
        lock.release();
        tidy(here);
        throw;
    }
}

Installed install_package(const Installation& here, const stdfs::path& zip, std::string_view version, const Progress& progress) {
    const UpWork work(here);
    file_lock::FileLock lock = up_take(here, work);
    try {
        Installed done = up_place(here, work, zip, version, progress);
        lock.release();
        up_clean(work);
        return done;
    } catch (...) {
        lock.release();
        tidy(here);
        throw;
    }
}

Installed install_program(const Installation& here, const stdfs::path& fresh) {
    const stdfs::path old = up_beside(here, kUpOld);
    std::error_code ec;
    stdfs::remove(old, ec);
    up_move(here.program, old);
    try {
        up_move(fresh, here.program);
    } catch (const UpdateError& e) {
        up_move(old, here.program);
        throw UpdateError(std::string(e.what()) + " Everything is as it was.");
    }
    return {1, std::nullopt};
}

void tidy(const Installation& here) {
    if (here.layout == Layout::Checkout) return;
    if (here.layout == Layout::One) {
        std::error_code ec;
        // (what CodeBreaker 4.0 left behind when it put the one program in its own place: its files were in use until now)
        if (const UpWork work(here); stdfs::is_directory(work.folder, ec) && (up_is_file(work.done()) || !up_is_file(work.plan()))) up_clean(work);
        if (!up_is_file(up_beside(here, kUpOld)) && !up_is_file(up_beside(here, kUpFresh))) return;
        try {
            const std::optional<file_lock::FileLock> lock = file_lock::try_acquire(here.root / ".update-lock");
            if (!lock) return;   // (an update is at work)
            for (const char* ending : {kUpOld, kUpFresh}) stdfs::remove(up_beside(here, ending), ec);   // (one that still runs stays until the next start)
        } catch (const std::exception&) {
        }
        return;
    }
    const UpWork work(here);
    std::error_code ec;
    if (!stdfs::is_directory(work.folder, ec)) return;
    try {
        std::optional<file_lock::FileLock> lock = file_lock::try_acquire(work.lock());
        if (!lock) return;   // (an update is at work)
        if (up_is_file(work.plan()) && !up_is_file(work.done())) up_undo(here, work, up_read_plan(fs::read_text(work.plan())));
        lock->release();
        up_clean(work);
    } catch (const std::exception& e) {
        log::warn(std::string("an unfinished update could not be put right: ") + e.what());
    }
}

std::size_t write_list(const stdfs::path& top) {
    const bool usb = up_is_file(top / "CodeBreaker" / "win64" / "CodeBreaker.exe");
    const stdfs::path list = (usb ? top / "CodeBreaker" : top) / fs::from_text(kUpListName);
    std::map<std::string, std::string> files;
    for (const stdfs::directory_entry& e : stdfs::recursive_directory_iterator(top))
        if (e.is_regular_file() && !fs::same_path(e.path(), list)) files[up_slashes(fs::to_text(e.path().lexically_relative(top)))] = up_sha256(fs::read_file(e.path()));
    std::string text;
    for (const auto& [name, hash] : files) text += hash + "  " + name + "\n";
    fs::write_file(list, as_bytes(text));
    return files.size();
}

std::size_t write_licenses(const stdfs::path& folder, const stdfs::path& out) {
    const std::vector<stdfs::path> files = fs::files_in(folder, true);
    std::string text = "CodeBreaker's license, and those of the parts of it that others wrote (NOTICE says which part is whose). Each file stands here under its\n"
                       "name in CodeBreaker's source.\n";
    for (const stdfs::path& file : files) {
        const std::string name = fs::to_text(file.lexically_relative(folder)), line(name.size() + 4, '=');
        std::string content = text::replace_all(fs::read_text(file), "\r\n", "\n");
        while (!content.empty() && content.back() == '\n') content.pop_back();
        text += "\n\n" + line + "\n  " + name + "\n" + line + "\n\n" + content + "\n";
    }
    fs::write_text(out, fs::kPathListSeparator == ';' ? text::replace_all(text, "\n", "\r\n") : text);
    return files.size();
}

// ---- what the window remembers

bool looks_by_itself() {
    const Json doc = up_preferences();
    return !(doc.contains("update_check") && doc["update_check"].is_boolean() && !doc["update_check"].get<bool>());
}
void remember_looks_by_itself(bool on) { up_remember("update_check", on); }

std::string skipped_version() {
    const Json doc = up_preferences();
    return doc.contains("update_skipped") && doc["update_skipped"].is_string() ? doc["update_skipped"].get<std::string>() : std::string();
}
void remember_skipped(const std::string& version) { up_remember("update_skipped", version); }

bool time_to_look(const Installation& here) {
    if (here.layout == Layout::Checkout || !looks_by_itself()) return false;
    const Json doc = up_preferences();
    const std::int64_t last = doc.contains("update_looked") && doc["update_looked"].is_number_integer() ? doc["update_looked"].get<std::int64_t>() : 0;
    const std::int64_t now = up_now();
    return last > now || now - last >= kUpBetweenLooks;   // (a clock that was set back asks again)
}
void remember_looked() { up_remember("update_looked", up_now()); }

// ---- the command

int command(std::span<const std::string> args) {
    constexpr const char* usage =
        "usage: codebreaker update [--check | --yes]\n"
        "\n"
        "Looks for a newer CodeBreaker on GitHub, says what is new in it, and asks before it installs it.\n"
        "Your settings, work folder and converted projects stay as they are.\n"
        "\n"
        "  --check   only say whether there is one\n"
        "  --yes     install it without asking\n";
    bool check = false, yes = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--check") {
            check = true;
        } else if (args[i] == "--yes" || args[i] == "-y") {
            yes = true;
        } else if (args[i] == "--help" || args[i] == "-h") {
            out_text(usage);
            return kExitOk;
        } else if (args[i] == "--write-list" && i + 1 < args.size()) {   // (package_release.cmd and package_linux.sh)
            out("{} files listed\n", write_list(fs::from_text(args[++i])));
            return kExitOk;
        } else if (args[i] == "--write-data" && i + 2 < args.size()) {   // (the same two: a folder's files, built into a Core)
            const stdfs::path folder = fs::from_text(args[i + 1]), file = fs::from_text(args[i + 2]);
            out("{} files built into {}\n", data_file::write(folder, file), args[i + 2]);
            return kExitOk;
        } else if (args[i] == "--write-licenses" && i + 2 < args.size()) {
            out("{} licenses in {}\n", write_licenses(fs::from_text(args[i + 1]), fs::from_text(args[i + 2])), args[i + 2]);
            return kExitOk;
        } else {
            err_text(usage);
            return kExitUsage;
        }
    }
    const Installation here = this_installation();
    tidy(here);
    const std::optional<Release> release = look(here, kVersion);
    if (!release) {
        out("CodeBreaker {} is the newest version.\n", kVersion);
        return kExitOk;
    }
    out("CodeBreaker {} is out. You have {}.\n\n", release->version, kVersion);
    if (!release->notes.empty()) {
        out_text("What's new:\n");
        for (const std::string& note : release->notes) out("  - {}\n", note);
        out_text("\n");
    }
    out("More about it: {}\n", release->page);
    if (check) return kExitOk;
    if (here.layout == Layout::Checkout) {
        out_text("This copy was built from source: update it with git, or download the release from that page.\n");
        return kExitOk;
    }
    if (release->url.empty()) throw UpdateError("the release has no package for this installation yet; try again later");
    if (!yes) {
        out("Install it now ({} MB)? [y/N] ", (release->size >> 20) + 1);
        flush_out();
        std::string line;
        std::getline(std::cin, line);
        const std::string answer = text::lower(text::trim(line));
        if (answer != "y" && answer != "yes") {
            out_text("Nothing was changed.\n");
            return kExitOk;
        }
    }
    int shown = -1;
    const Installed done = install(here, *release, [&](const Report& r) {
        const int step = static_cast<int>(r.stage) * 1000 + static_cast<int>(r.total == 0 ? 0 : r.done * 10 / r.total);
        if (step == shown) return true;
        shown = step;
        const char* what = r.stage == Stage::Downloading ? "Downloading" : r.stage == Stage::Unpacking ? "Unpacking" : "Installing";
        out("{} {}%\n", what, r.total == 0 ? 100 : r.done * 100 / r.total);
        flush_out();
        return true;
    });
    const std::string changed = here.layout == Layout::One ? std::string() : " (" + std::to_string(done.files) + " files changed)";
    out("CodeBreaker {} is installed{}. It is used from the next start.\n", release->version, changed);
    if (done.kept) out("Files of CodeBreaker's that you had changed are in {}\n", fs::to_text(*done.kept));
    return kExitOk;
}

}  // namespace cb::app::update

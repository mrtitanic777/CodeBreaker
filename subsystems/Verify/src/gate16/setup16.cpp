#include "verify/gate16/setup16.hpp"

#include <algorithm>
#include <deque>
#include <format>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "base/runs.hpp"
#include "core/crypto.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/parallel.hpp"
#include "core/process.hpp"
#include "core/socket.hpp"
#include "core/text.hpp"
#include "formats/cab.hpp"
#include "formats/iso9660.hpp"

namespace cb::verify::gate16::setup16 {
namespace {

namespace stdfs = std::filesystem;

// The 16261 the Setup tooling gave a rebuilt MINI.CAB (a cabinet set's identity: any number does, the file's
// own cabinet is the whole set).
constexpr std::uint16_t kMiniSetId = 16261;
constexpr std::string_view kCdFolder = "/WIN95";

// The License page's grey, and the three points of the page that show it.
constexpr Rgb kLicenseGrey{192, 199, 200};
constexpr std::pair<std::uint32_t, std::uint32_t> kLicensePoints[] = {{60, 350}, {580, 350}, {300, 395}};
// An error box is white where its window stands.
constexpr std::pair<std::uint32_t, std::uint32_t> kErrorBoxPoints[] = {{97, 310}, {320, 175}, {540, 310}};
constexpr std::uint32_t kScreenWidth = 640;      // Windows' graphics screen
constexpr std::uint32_t kTextScreenWidth = 720;  // DOS's text screen


// Copy a file over another; the errors are ours.
void copy_over(const stdfs::path& from, const stdfs::path& to) {
    std::error_code ec;
    stdfs::copy_file(from, to, stdfs::copy_options::overwrite_existing, ec);
    if (!ec)
        return;
    if (ec == std::errc::no_such_file_or_directory)
        throw NotFoundError(from, ec.value());
    throw IoError(from, ec.value(), "cannot be copied to " + path_text(to) + ": " + ec.message());
}

// A path as QEMU's option parser takes it: a comma is doubled (a comma ends an option's value).
std::string option_path(const stdfs::path& p) { return text::replace_all(fs::to_text(p), ",", ",,"); }

}  // namespace

std::string_view word(Verdict v) {
    switch (v) {
    case Verdict::Pass: return "PASS";
    case Verdict::FailDos: return "FAIL(dos)";
    case Verdict::FailHang: return "FAIL(hang)";
    case Verdict::FailErrorBox: return "FAIL(error box)";
    case Verdict::FailTimeout: return "FAIL(timeout)";
    case Verdict::FailErrorBoxBeforeWelcome: return "FAIL(error box before Welcome)";
    case Verdict::Slow: return "SLOW";
    }
    return "SLOW";
}

// ---- what is on the screen -------------------------------------------------------------------------------------------

bool is_license(const Picture& screen) {
    if (screen.width() != kScreenWidth)
        return false;
    // (a point the picture does not have -- a short screen -- is not the page's grey)
    return std::all_of(std::begin(kLicensePoints), std::end(kLicensePoints),
                       [&](const auto& xy) { return screen.at(xy.first, xy.second) == std::optional<Rgb>(kLicenseGrey); });
}

bool is_error_box(const Picture& screen) {
    if (screen.width() != kScreenWidth)
        return false;
    return std::all_of(std::begin(kErrorBoxPoints), std::end(kErrorBoxPoints), [&](const auto& xy) {
        const std::optional<Rgb> p = screen.at(xy.first, xy.second);
        return p && p->sum() > 700;
    });
}

unsigned white_pixels(const Picture& screen) {
    const Picture small = screen.resized(160, 120);
    unsigned n = 0;
    const Bytes& px = small.rgb();
    for (std::size_t i = 0; i + 2 < px.size(); i += 3)
        n += px[i] > 200 && px[i + 1] > 200 && px[i + 2] > 200;
    return n;
}

bool is_welcome(const Picture& screen) { return screen.width() == kScreenWidth && white_pixels(screen) > 2000; }

bool is_black(const Picture& screen) {
    const Picture small = screen.resized(90, 50);
    const Bytes& px = small.rgb();
    unsigned dark = 0;
    for (std::size_t i = 0; i + 2 < px.size(); i += 3)
        dark += unsigned{px[i]} + px[i + 1] + px[i + 2] < 60;
    return static_cast<double>(dark) / (90.0 * 50.0) > 0.9;
}

// ---- QEMU's monitor ----------------------------------------------------------------------------------------------------

std::uint16_t free_port() {
    const auto listener = net::Listener::listen("127.0.0.1", 0, false);
    if (!listener)
        throw Error("no local port is free");
    return listener->port();
}

bool Monitor::send(std::span<const std::string> commands) const {
    auto s = net::connect("127.0.0.1", port_, pacing_.connect_timeout);
    if (!s)
        return false;
    s->set_receive_timeout(pacing_.banner_timeout);
    std::uint8_t banner[4096];
    (void)s->receive(banner);   // (what the monitor says first; hearing nothing is no error)
    for (const std::string& c : commands) {
        if (!s->send(c + "\n"))
            return false;
        std::this_thread::sleep_for(pacing_.after_command);
    }
    return true;
}

std::string Monitor::ask(std::string_view command) const {
    auto s = net::connect("127.0.0.1", port_, pacing_.connect_timeout);
    if (!s)
        return {};
    s->set_receive_timeout(pacing_.banner_timeout);
    std::uint8_t buffer[8192];
    (void)s->receive(buffer);   // (the banner)
    if (!s->send(std::string(command) + "\n"))
        return {};
    std::this_thread::sleep_for(pacing_.after_command);
    s->set_receive_timeout(std::chrono::milliseconds(1500));
    std::string answer;
    for (int i = 0; i < 20; ++i) {
        const auto n = s->receive(buffer);
        if (n <= 0)
            break;
        answer.append(reinterpret_cast<const char*>(buffer), static_cast<std::size_t>(n));
        if (answer.ends_with("(qemu) "))
            break;
    }
    return answer;
}

std::optional<Picture> Monitor::shot(const stdfs::path& png) const {
    stdfs::path ppm = png;
    ppm.replace_extension(".ppm");
    const std::string command = "screendump " + text::replace_all(fs::to_text(ppm), "\\", "/");
    std::error_code ignored;
    stdfs::remove(ppm, ignored);   // (one that came too late for the last look)
    if (!send(std::span<const std::string>(&command, 1)))
        return std::nullopt;
    std::optional<Picture> screen;
    const auto until = std::chrono::steady_clock::now() + pacing_.after_screendump;
    while (true) {   // (until the whole picture is there)
        try {
            if (stdfs::is_regular_file(ppm, ignored))
                screen = Picture::try_from_ppm(fs::read_file(ppm));
        } catch (const IoError&) {
            screen.reset();   // (QEMU still holds the file)
        }
        if (screen || std::chrono::steady_clock::now() >= until)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!screen)
        return std::nullopt;
    fs::write_file(png, screen->to_png());
    stdfs::remove(ppm, ignored);
    return screen;
}

// ---- the CD ---------------------------------------------------------------------------------------------------------

Config Config::in_state(const stdfs::path& state, stdfs::path qemu, stdfs::path setup_iso) {
    Config c;
    c.state = state;
    c.qemu = std::move(qemu);
    c.setup_iso = std::move(setup_iso);
    c.mini_dir = state / "mini";
    c.boot_floppy = state / "bootfloppy" / "boot95_is.img";
    return c;
}

namespace {

namespace cab = formats::cab;
namespace iso = formats::iso9660;

// The names in `replace` upper-cased (a name is compared without regard to case).
Replace upper_names(const Replace& replace) {
    Replace out;
    for (const auto& [name, path] : replace)
        out[text::upper(name)] = path;
    return out;
}

// A file for a cabinet that is written again, with the date of the one on the CD: Setup gives it to the installed file.
struct Packed {
    std::string name;
    Bytes data;
    cab::DosTimestamp timestamp;
};

// A cabinet of the files, in one folder, MSZIP, carrying the fields that tie it into its set.
Bytes write_cabinet(const std::vector<Packed>& files, const cab::WriteOptions& options) {
    std::vector<cab::SourceFile> sources;
    sources.reserve(files.size());
    for (const Packed& f : files)
        sources.push_back({f.name, f.data, f.timestamp});
    return cab::build(sources, options);
}

constexpr std::string_view kByContent = "SHA256:";

// The files to put in place: by name (upper case), and by the content of the one they replace.
struct Wanted {
    Replace names, contents;
    std::set<std::string> used;   // (of the contents: those found on the CD)

    explicit Wanted(const Replace& replace) {
        for (const auto& [name, path] : replace) (name.starts_with(kByContent) ? contents : names).emplace(name, path);
    }
    bool has_name(std::string_view name) const { return names.contains(text::upper(name)); }
    // What goes in place of the CD's file, if anything does.
    std::optional<stdfs::path> of(std::string_view name, ByteView data) {
        if (const auto it = names.find(text::upper(name)); it != names.end()) return it->second;
        if (contents.empty()) return std::nullopt;
        const auto it = contents.find(by_content(data));
        if (it == contents.end()) return std::nullopt;
        used.insert(it->first);
        return it->second;
    }
};

// Put the wanted files in place on the open CD under /WIN95: a loose file replaced, a file in a cabinet by the cabinet written again. `taken`:
// the names that are in place already (MINI.CAB's), which here are other files of the same name.
void replace_on_cd(iso::Volume& cd, Wanted& rest, const std::set<std::string>& taken, const stdfs::path& out) {
    for (const std::string& name : taken) rest.names.erase(name);
    if (rest.names.empty() && rest.contents.empty()) return;
    fs::ScopedTempDir work("cd", out.parent_path().empty() ? stdfs::path(".") : out.parent_path());   // (no copies left behind)
    std::set<std::string> loose;                         // every name in /WIN95
    for (const iso::Entry& e : cd.list(kCdFolder))
        if (!e.directory)
            loose.insert(text::upper(e.name));
    // every cabinet, beside the others: a file one cabinet continues into the next is read from both
    std::map<std::string, cab::Cabinet> cabs;
    for (const std::string& name : loose)
        if (name.ends_with(".CAB")) {
            fs::write_file(work.path() / name, cd.read(std::format("{}/{}", kCdFolder, name)));
            cabs.emplace(name, cab::read(work.path() / name));
        }
    std::map<std::string, Bytes> replacements;           // /WIN95 name -> what to put there (sorted: replaced in order)
    for (const std::string& name : loose) {              // (a loose file: SETUP.EXE)
        if (name.ends_with(".CAB") || (rest.contents.empty() && !rest.has_name(name))) continue;
        if (const auto ours = rest.of(name, cd.read(std::format("{}/{}", kCdFolder, name)))) replacements[name] = fs::read_file(*ours);
    }
    // (by content: every cabinet's files are read, each once -- a continued one where it starts)
    std::map<std::string, std::map<std::string, stdfs::path>> extracted;   // cabinet -> its files, by name
    const auto files_of = [&](const std::string& name) -> const std::map<std::string, stdfs::path>& { return extracted.at(name); };
    const auto extract = [&](const std::vector<std::string>& names) {
        for (const std::string& name : names) extracted[name];
        parallel::parallel_for(names.size(), [&](std::size_t k) {
            for (const cab::Extracted& e : cab::extract(work.path() / names[k], work.path() / (names[k] + ".d"))) extracted.at(names[k])[e.name] = e.path;
        });
    };
    const auto starts_here = [](const cab::FileEntry& e) { return e.folder != cab::kFromPrev && e.folder != cab::kPrevAndNext; };
    std::map<std::pair<std::string, std::string>, stdfs::path> ours;       // (cabinet, file) -> what goes in its place
    if (!rest.contents.empty()) {
        std::vector<std::string> all;
        for (const auto& [name, c] : cabs) if (name != "MINI.CAB") all.push_back(name);
        extract(all);
    }
    for (const auto& [name, c] : cabs) {
        if (name == "MINI.CAB") continue;                // (make_cd's)
        for (const cab::FileEntry& e : c.files) {
            if (!starts_here(e) || (rest.contents.empty() && !rest.has_name(e.name))) continue;
            if (const auto path = rest.of(e.name, rest.contents.empty() ? Bytes{} : fs::read_file(files_of(name).at(e.name)))) ours[{name, e.name}] = *path;
        }
    }
    // A cabinet holding one of ours is written again -- with the whole set it belongs to: PRECOPY1's last three files run
    // on into PRECOPY2, and PRECOPY2 rewritten alone left PRECOPY1 pointing into a cabinet that no longer continued them
    // ("Could not decompress this Setup (.CAB) file"). Each file is now whole in the cabinet it starts in.
    std::set<std::string> todo;
    for (const auto& [name, c] : cabs) {
        const bool holds_one = std::any_of(c.files.begin(), c.files.end(), [&](const cab::FileEntry& e) { return ours.contains({name, e.name}); });
        if (!holds_one)
            continue;
        // (WIN95_02 names PRECOPY2 as the one before it, which names no next: another set, and the walk on from there never came to WIN95_02)
        const auto before = [&](const std::string& at) -> std::optional<std::string> {
            if (!cabs.at(at).prev) return std::nullopt;
            const auto it = cabs.find(text::upper(cabs.at(at).prev->cabinet));
            if (it == cabs.end() || !it->second.next || text::upper(it->second.next->cabinet) != at) return std::nullopt;
            return it->first;
        };
        std::string k = name;
        std::set<std::string> walked;                    // (a set that names itself: stop)
        while (walked.insert(k).second)
            if (const std::optional<std::string> one = before(k)) k = *one;
        walked.clear();
        while (cabs.contains(k) && walked.insert(k).second) {
            todo.insert(k);
            k = cabs.at(k).next ? text::upper(cabs.at(k).next->cabinet) : std::string();
        }
    }
    const std::vector<std::string> writes(todo.begin(), todo.end());
    if (std::vector<std::string> left; true) {
        for (const std::string& name : writes) if (!extracted.contains(name)) left.push_back(name);
        extract(left);
    }
    for (const std::string& name : writes) replacements[name];
    parallel::parallel_for(writes.size(), [&](std::size_t k) {
        const std::string& name = writes[k];
        const cab::Cabinet& c = cabs.at(name);
        const std::map<std::string, stdfs::path>& got = files_of(name);   // (continued ones from its neighbours)
        std::vector<Packed> files;
        for (const cab::FileEntry& e : c.files) {
            if (!starts_here(e)) continue;               // (continued: in the one before)
            const auto one = ours.find({name, e.name});
            files.push_back({e.name, fs::read_file(one != ours.end() ? one->second : got.at(e.name)), {e.date, e.time}});
        }
        cab::WriteOptions options;
        options.set_id = c.set_id;
        options.index = c.index;
        options.prev = c.prev;
        options.next = c.next;
        replacements.at(name) = write_cabinet(files, options);
    });
    for (const auto& [name, data] : replacements)
        cd.replace(std::format("{}/{}", kCdFolder, name), data);
}

}  // namespace

std::string by_content(ByteView original) {
    // Setup marks some 16-bit files as written for the Windows it installs (DLCNDI.DLL and USER.EXE say 3.10 on the CD and 4.00 on the disk): that word does not count.
    constexpr std::size_t kHeaderAt = 0x3C, kExpectedWindows = 0x3E, kNeHeader = 0x40;
    Bytes data(original.begin(), original.end());
    if (data.size() >= kNeHeader && data[0] == 'M' && data[1] == 'Z') {
        const std::size_t ne = data[kHeaderAt] | std::size_t{data[kHeaderAt + 1]} << 8 | std::size_t{data[kHeaderAt + 2]} << 16 | std::size_t{data[kHeaderAt + 3]} << 24;
        if (ne <= data.size() - kNeHeader && data[ne] == 'N' && data[ne + 1] == 'E') data[ne + kExpectedWindows] = data[ne + kExpectedWindows + 1] = 0;
    }
    return std::string(kByContent) + text::upper(crypto::to_hex(crypto::sha256(data)));
}

void make_cd(const Config& config, const stdfs::path& out, const Replace& replace) {
    Wanted wanted(upper_names(replace));
    const cab::Cabinet mini = cab::read(config.cabinet());
    std::vector<Packed> files;
    std::set<std::string> in_mini;
    for (const cab::FileEntry& e : mini.files) {
        const bool named = wanted.has_name(e.name);
        Bytes data = named && wanted.contents.empty() ? Bytes{} : fs::read_file(config.original() / e.name);
        if (const auto ours = wanted.of(e.name, data)) data = fs::read_file(*ours);
        files.push_back({e.name, std::move(data), {e.date, e.time}});
        in_mini.insert(text::upper(e.name));
    }
    cab::WriteOptions options;
    options.set_id = kMiniSetId;
    const Bytes cabinet = write_cabinet(files, options);

    copy_over(config.setup_iso, out);
    iso::Volume cd(out, iso::Access::ReadWrite);
    cd.replace(std::format("{}/MINI.CAB", kCdFolder), cabinet);
    // The rest of Setup's own programs -- SUWIN, SETUPX and the others, in PRECOPY2.CAB, and SETUP.EXE loose beside the
    // cabinets -- rebuilt from ours where `replace` names them.
    replace_on_cd(cd, wanted, in_mini, out);
    std::string missing;
    for (const auto& [content, path] : wanted.contents)
        if (!wanted.used.contains(content)) missing += (missing.empty() ? "" : ", ") + fs::to_text(path.filename());
    if (!wanted.contents.empty())
        log::warn(std::format("Setup's CD: {} of {} files put in place by their content{}{}", wanted.used.size(), wanted.contents.size(),
                              missing.empty() ? "" : "; the CD has no such file outside its installers for: ", missing));
}

std::map<std::string, std::string> cabinet_originals(const stdfs::path& setup_iso, const std::set<std::string>& names, const stdfs::path& base) {
    std::map<std::string, std::string> found;
    iso::Volume cd(setup_iso);
    fs::ScopedTempDir work("cabs", base);
    std::map<std::string, cab::Cabinet> cabs;
    for (const iso::Entry& e : cd.list(kCdFolder)) {
        const std::string name = text::upper(e.name);
        if (e.directory || !name.ends_with(".CAB")) continue;
        fs::write_file(work.path() / name, cd.read(std::format("{}/{}", kCdFolder, e.name)));   // (the neighbours of a continued file are read from beside it)
        cabs.emplace(name, cab::read(work.path() / name));
    }
    for (const auto& [name, c] : cabs) {
        std::vector<std::string> wanted;
        for (const cab::FileEntry& e : c.files)
            if (e.folder != cab::kFromPrev && e.folder != cab::kPrevAndNext && names.contains(text::upper(e.name)) && !found.contains(text::upper(e.name))) wanted.push_back(e.name);
        if (wanted.empty()) continue;
        for (const cab::Extracted& x : cab::extract(work.path() / name, work.path() / (name + ".d"), wanted))
            found[text::upper(x.name)] = crypto::to_hex(crypto::sha256(fs::read_file(x.path)));
    }
    return found;
}

stdfs::path qemu_for(const stdfs::path& qemu, std::string_view accel) {
    if (!accel.starts_with("whpx")) return qemu;
    stdfs::path sibling = qemu;   // (the i386 build of QEMU has no WHPX: its x86_64 sibling does, and runs the same 32-bit machine)
    sibling.replace_filename(text::replace_all(fs::to_text(qemu.filename()), "i386", "x86_64"));
    std::error_code ec;
    return stdfs::is_regular_file(sibling, ec) ? sibling : qemu;
}

std::string available_accel(const stdfs::path& qemu) {
    // (it answers at once; a computer with much to do can take long to start it, and a run without WHPX for that takes many times as long)
    constexpr std::chrono::milliseconds kAnswer = std::chrono::minutes(2);
    static std::mutex lock;
    static std::map<stdfs::path, std::string> asked;
    const std::lock_guard<std::mutex> hold(lock);
    if (const auto it = asked.find(qemu); it != asked.end()) return it->second;
    std::string accel;
    std::error_code ec;
    if (const stdfs::path runs = qemu_for(qemu, "whpx"); stdfs::is_regular_file(runs, ec)) {
        try {
            const process::ProcessResult r =
                process::run({.argv = {fs::to_text(runs), "-accel", "help"}, .err = process::Capture::Merge, .timeout = kAnswer});
            const std::string said = text::lower(std::string(r.out.begin(), r.out.end()));
            if (!r.timed_out && r.exit_code == 0 && said.find("\nwhpx") != std::string::npos) accel = "whpx";
        } catch (const std::exception&) {
            // (a QEMU that cannot be asked runs on TCG)
        }
    }
    asked.emplace(qemu, accel);
    return accel;
}

// ---- the test --------------------------------------------------------------------------------------------------------

struct Machine::Impl {
    base::runs::Folder work;   // (declared before the machine: the machine lets go of the files first)
    Monitor monitor;
    stdfs::path png;
    std::optional<process::Process> machine;
    Impl(const Config& config, std::string_view tag, const Options& options)
        : work(config.state, "phase3", tag), monitor(free_port(), options.timing.monitor) {}
};

Machine::Machine(const Config& config, const Replace& replace, std::string_view tag, const Options& options)
    : impl_(std::make_unique<Impl>(config, tag, options)) {
    const stdfs::path shots = options.keep_shot ? *options.keep_shot : base::runs::results(config.state, "phase3");
    fs::make_dirs(shots);
    impl_->png = shots / (std::string(tag) + ".png");
    // The disk and the CD are copies, in this run's folder alone.
    const stdfs::path cd = impl_->work.path() / "cd.iso";
    if (options.make_cd)
        options.make_cd(cd, replace);
    else
        make_cd(config, cd, replace);
    const stdfs::path disk = impl_->work.path() / "hd.img";
    copy_over(config.prepared_disk(), disk);

    process::ProcessSpec spec;
    // The speed settings: the accelerator, and no host-disk flushes on the throwaway copy of the hard disk.
    spec.argv = {fs::to_text(qemu_for(config.qemu, config.accel)), "-M", "pc", "-m", "64"};
    if (!config.accel.empty()) {
        spec.argv.push_back("-accel");
        spec.argv.push_back(config.accel);
        if (config.accel.starts_with("whpx")) {   // (QEMU tries its accelerators in order: TCG when the host's hypervisor platform is off)
            spec.argv.push_back("-accel");
            spec.argv.push_back("tcg");
        }
    }
    const std::vector<std::string> rest = {
        "-drive", std::format("file={},format=raw,if=floppy,index=0,snapshot=on", option_path(config.boot_floppy)),
        "-drive", std::format("file={},format=raw,if=ide,index=0{}", option_path(disk), config.unsafe_disk ? ",cache=unsafe" : ""),
        "-cdrom", fs::to_text(cd), "-boot", "a", "-display", env::flag("CB_MACHINE_WINDOW") ? "sdl,window-close=off" : "none",
        "-monitor", std::format("tcp:127.0.0.1:{},server,nowait", impl_->monitor.port())};
    spec.argv.insert(spec.argv.end(), rest.begin(), rest.end());
    spec.out = process::Capture::Discard;
    spec.err = process::Capture::Discard;
    impl_->machine.emplace(process::start(spec));
}

void Machine::stop() {
    if (impl_ && impl_->machine) {
        impl_->machine->kill();
        (void)impl_->machine->wait(std::chrono::seconds(20));
    }
}

Machine::~Machine() { stop(); }

const Monitor& Machine::monitor() const { return impl_->monitor; }
bool Machine::running() const { return impl_->machine && impl_->machine->running(); }
const stdfs::path& Machine::folder() const { return impl_->work.path(); }
stdfs::path Machine::disk() const { return impl_->work.path() / "hd.img"; }
const stdfs::path& Machine::screenshot() const { return impl_->png; }

Outcome continue_test(const Config& config, const Replace& replace, std::string_view tag, const Options& options) {
    const Timing& timing = options.timing;
    // The machine and its folder are gone however the run ends (the machine is stopped first).
    Machine machine(config, replace, tag, options);
    Outcome outcome;
    outcome.screenshot = machine.screenshot();
    const stdfs::path& png = outcome.screenshot;
    const Monitor& monitor = machine.monitor();

    Verdict verdict = Verdict::Slow;
    std::optional<Picture> screen;
    bool concluded = false;
    const std::string enter = "sendkey ret";
    const auto started_by = std::chrono::steady_clock::now() + timing.start;
    for (int look = 0; look < timing.welcome_polls && !concluded; ++look) {   // (to the Welcome dialog)
        std::this_thread::sleep_for(timing.welcome_poll);
        if (!machine.running()) {
            concluded = true;   // (QEMU ended by itself: nothing to say)
            break;
        }
        std::optional<Picture> now = monitor.shot(png);
        if (!now) {
            if (!screen && std::chrono::steady_clock::now() < started_by) --look;
            continue;
        }
        screen = std::move(now);
        if (is_error_box(*screen)) {   // (white like the Welcome dialog: not it)
            verdict = Verdict::FailErrorBoxBeforeWelcome;
            concluded = true;
        } else if (is_welcome(*screen)) {
            std::this_thread::sleep_for(timing.welcome_settle);
            // (a key that does not get there leaves the page unchanged: the wait below ends as a timeout)
            (void)monitor.send(std::span<const std::string>(&enter, 1));
            verdict = Verdict::FailTimeout;
            int bad = 0;
            const auto until = std::chrono::steady_clock::now() + timing.wait;
            while (std::chrono::steady_clock::now() < until) {
                std::this_thread::sleep_for(timing.continue_poll);
                std::optional<Picture> after = monitor.shot(png);
                if (!after)
                    continue;
                screen = std::move(after);
                if (screen->width() == kTextScreenWidth) {
                    verdict = Verdict::FailDos;
                    break;
                }
                if (is_license(*screen)) {
                    verdict = Verdict::Pass;
                    break;
                }
                bad = is_error_box(*screen) ? bad + 1 : 0;
                if (bad >= 2) {
                    verdict = Verdict::FailErrorBox;
                    break;
                }
            }
            concluded = true;
        }
        // (no keys while Setup's DOS part runs: it asks for none from a prepared disk, and an Enter it did not need reached
        // Windows and hid a fault -- USER's 1:007F)
    }
    if (!concluded && screen)
        verdict = is_black(*screen) ? Verdict::FailDos : screen->width() == kScreenWidth ? Verdict::FailHang : Verdict::Slow;

    outcome.verdict = verdict;
    return outcome;
}

}  // namespace cb::verify::gate16::setup16

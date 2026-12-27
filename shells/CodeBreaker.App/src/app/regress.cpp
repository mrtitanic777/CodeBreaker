#include "app/regress.hpp"

#include <algorithm>
#include <format>
#include <future>
#include <memory>
#include <mutex>
#include <set>
#include <stdlib.h>

#include <nlohmann/json.hpp>

#include "base/runs.hpp"
#include "build/module.hpp"
#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/file_lock.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/log.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "engine/lane_kit.hpp"

namespace cb::app::regress {

namespace stdfs = std::filesystem;
using Clock = std::chrono::steady_clock;

std::string_view word(Tier tier) {
    switch (tier) {
    case Tier::All15: return "all15";
    case Tier::Setup: return "setup";
    case Tier::Install: return "install";
    case Tier::Slow: return "slow";
    }
    return "?";
}

std::optional<Tier> tier_named(std::string_view name) {
    for (const Tier t : {Tier::All15, Tier::Setup, Tier::Install, Tier::Slow})
        if (text::iequals(name, word(t))) return t;
    return std::nullopt;
}

const std::vector<std::string>& all15_names() {
    static const std::vector<std::string> names = {"KRNL386.EXE", "GDI.EXE",      "USER.EXE",     "KEYBOARD.DRV", "VGA.DRV",
                                                   "SYSTEM.DRV",  "MINIKBD.DLL",  "MSMOUS31.DRV", "NOMOUSE.DRV",  "LMOUSE31.DRV",
                                                   "SOUND.DRV",   "COMM.DRV",     "VER.DLL",      "LZEXPAND.DLL", "WIN87EM.DLL"};
    return names;
}

const std::vector<std::string>& setup_names() {
    static const std::vector<std::string> names = {"SUWIN.EXE",    "SETUPX.DLL",  "SYSDETMG.DLL", "NETDI.DLL",
                                                   "SUEXPAND.DLL", "W95INF16.DLL", "SETUP.EXE"};
    return names;
}

const std::vector<std::string>& setup_c_names() {
    // (2026-12-16: regress install passed twice with these three from C, the other four as assembly)
    static const std::vector<std::string> names = {"SUEXPAND.DLL", "W95INF16.DLL", "SETUP.EXE"};
    return names;
}

namespace {

std::string seconds_text(std::chrono::seconds s) {
    const auto n = s.count();
    if (n >= 3600) return std::format("{}h{:02}m{:02}s", n / 3600, (n / 60) % 60, n % 60);
    if (n >= 60) return std::format("{}m{:02}s", n / 60, n % 60);
    return std::format("{}s", n);
}

std::chrono::seconds since(Clock::time_point t) { return std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - t); }

bool in_list(const std::vector<std::string>& list, const std::string& name) {
    return std::any_of(list.begin(), list.end(), [&](const std::string& s) { return text::iequals(s, name); });
}

// The numbers STATUS.md gives the all-15 boot (USER C 509 / 61 gated, GDI C 118 / 24): looked at, not a verdict.
struct Expected {
    const char* name;
    std::size_t c, gated;
};
constexpr Expected kStatusNumbers[] = {{"USER.EXE", 509, 61}, {"GDI.EXE", 118, 24}};

// The lock a part of the run needs, when the services name a folder for locks: waits for another regress run that has it, saying so.
file_lock::FileLock hold(const Services& s, const std::string& name, const std::string& what) {
    if (s.lock_dir.empty()) return {};
    std::optional<file_lock::FileLock> got = file_lock::acquire(s.lock_dir / (name + ".lock"), [&](const std::string& holder) {
        cb::out("regress: waiting for regress run {} ({})\n", holder, what);
    });
    return std::move(*got);
}

}  // namespace

std::string Report::text() const {
    std::string out = std::format("regress {}\n", word(tier));
    if (!refused.empty()) {
        out += std::format("NOT RUN: {}\n", refused);
        return out;
    }
    if (!built.empty()) {
        std::string took_text;
        for (const auto& [set, set_took] : build_took) took_text += std::format("{}{} in {}", took_text.empty() ? " (" : ", ", set, seconds_text(set_took));
        out += std::format("modules built{}\n", took_text.empty() ? "" : took_text + ")");
        for (const Built& b : built) {
            out += std::format("  {:<13} {}  functions {} C {} asm {} stand-ins {} gated {}{}\n", b.name, b.linked ? "linked    " : "NOT LINKED",
                               b.functions, b.with_text >= b.assembled + b.rejected ? b.with_text - b.assembled - b.rejected : 0, b.assembled,
                               b.rejected, b.gated, b.error.empty() ? "" : "  (" + b.error + ")");
        }
    }
    if (!boots.empty()) {
        out += tier == Tier::Install ? "installs (Setup to the desktop)\n" : "boots (Setup to the License page)\n";
        for (const Boot& b : boots) {
            out += std::format("  {:<28} {:<16} {}  screen {}\n", b.tag, b.verdict, seconds_text(b.took), fs::to_text(b.screenshot));
            for (const std::string& line : b.log) out += std::format("      {}\n", line);
        }
    }
    if (!cases.empty()) {
        out += "cases\n";
        for (const Case& c : cases) out += std::format("  {:<28} {:<8} {}{}\n", c.name, c.status, seconds_text(c.took), c.why.empty() ? "" : "  " + c.why);
    }
    for (const std::string& n : notes) out += std::format("note: {}\n", n);
    out += std::format("{} in {}\n", pass ? "PASS" : "FAIL", seconds_text(took));
    return out;
}

namespace {

Report run_slow(const Services& s, const Options& o) {
    Report r;
    r.tier = Tier::Slow;
    const Clock::time_point start = Clock::now();
    std::error_code ec;
    if (o.cases.empty() || !stdfs::is_regular_file(o.cases, ec)) {
        r.refused = "no cases file: " + fs::to_text(o.cases) + " (--cases)";
        return r;
    }
    if (!o.exe || !stdfs::is_regular_file(*o.exe, ec) || !s.run_exe) {
        r.refused = "no codebreaker program to run the cases with (--exe)";
        return r;
    }
    const Json doc = json::load(o.cases);
    if (!doc.contains("cases") || !doc.at("cases").is_array()) throw FormatError(fs::to_text(o.cases), 0, "no \"cases\" list");
    bool all = true;
    for (const Json& item : doc.at("cases")) {
        Case c;
        c.name = item.at("name").get<std::string>();
        const Clock::time_point t0 = Clock::now();
        std::vector<std::string> argv = {fs::to_text(*o.exe)};
        bool skipped = false;
        const std::string setting = item.value("package_setting", std::string());
        std::string package;
        if (!setting.empty()) {
            const std::optional<stdfs::path> p = s.setting_path ? s.setting_path(setting) : std::nullopt;
            if (!p || !stdfs::exists(*p, ec)) {
                c.status = "SKIPPED";
                c.why = "setting " + setting + " names no package on this machine";
                skipped = true;
            } else {
                package = fs::to_text(*p);
            }
        }
        if (!skipped) {
            for (const Json& a : item.at("argv")) argv.push_back(text::replace_all(a.get<std::string>(), "{package}", package));
            const auto [code, output] = s.run_exe(argv, o.case_timeout);
            const int want = item.value("expect_exit", 0);
            std::vector<std::string> lacks;
            if (item.contains("expect_contains"))
                for (const Json& part : item.at("expect_contains"))
                    if (output.find(part.get<std::string>()) == std::string::npos) lacks.push_back(part.get<std::string>());
            if (code != want) c.why = std::format("exit {} (wanted {})", code, want);
            else if (!lacks.empty()) c.why = "output lacks \"" + lacks.front() + "\"";
            c.status = c.why.empty() ? "PASS" : "FAIL";
        }
        c.took = since(t0);
        all = all && c.status != "FAIL";
        r.cases.push_back(std::move(c));
    }
    // every case skipped is not a pass: nothing was checked
    r.pass = all && std::ranges::any_of(r.cases, [](const Case& c) { return c.status == "PASS"; });
    r.took = since(start);
    return r;
}

}  // namespace

Report run(Tier tier, const Services& s, const Options& o) {
    const std::size_t runs = o.runs.value_or(tier == Tier::Install ? 1 : 2);
    if (o.vms < 1 || o.vms > kMaxVms) throw UsageError(std::format("--vms is 1 to {}: no more than {} machines at once", kMaxVms, kMaxVms));
    if (runs < 1) throw UsageError("--runs is at least 1");
    if (tier == Tier::Slow) return run_slow(s, o);

    std::vector<std::string> own = all15_names();
    if (tier == Tier::Setup || tier == Tier::Install) own.insert(own.end(), setup_names().begin(), setup_names().end());
    for (const std::string& n : o.only)
        if (!in_list(own, n)) throw UsageError(std::format("--only {}: not a module of {}", n, word(tier)));
    if (o.to_page < 0 || o.to_page > 10 || (o.to_page && tier != Tier::Install))
        throw UsageError("--to-page is 1 to 10 (License 1 ... Start Copying 10), with install only");
    for (const std::string& n : o.from_c)
        if (!in_list(setup_names(), n) || tier == Tier::All15)
            throw UsageError(std::format("--c {}: not one of Setup's programs (SUWIN.EXE, SETUPX.DLL, ... ; setup and install only)", n));

    Report r;
    r.tier = tier;
    if (o.to_page) r.notes.push_back(std::format("--to-page {}: each install ends at that page of Setup's wizard; a look, not the regression", o.to_page));
    const Clock::time_point start = Clock::now();
    if (const double free = s.free_gb ? s.free_gb() : 1e9; free < o.min_free_gb) {
        r.refused = std::format("{:.1f} GB free on the state drive, under the {:.0f} GB a run needs (the boots copy 650 MB each)", free, o.min_free_gb);
        return r;
    }
    if (s.missing) {
        const std::vector<std::string> lacks = s.missing(tier);
        if (!lacks.empty()) {
            r.refused = "missing: " + text::join(lacks, "; ");
            return r;
        }
    }
    if (!o.only.empty()) r.notes.push_back("--only: the other modules stay the originals; this is a look, not the regression");
    if (tier != Tier::Slow && !s.machine.empty()) r.notes.push_back(s.machine);
    if (runs < 2 && o.only.empty())
        r.notes.push_back(tier == Tier::Install ? "one install: an install is ten minutes or more of machine time, an hour on TCG (--runs 2 for the regression's two)"
                                                : "fewer than two runs: the regression's rule is two");

    // the run's own folder (built images); removed however the run ends
    stdfs::create_directories(s.work);
    const stdfs::path folder = s.work / std::format("{}-{}-{}-{}", o.tag, word(tier), std::chrono::duration_cast<std::chrono::seconds>(Clock::now().time_since_epoch()).count(), fs::process_id());
    stdfs::create_directories(folder);
    struct Cleanup {
        stdfs::path folder;
        ~Cleanup() { base::runs::remove(folder); }
    } cleanup{folder};

    // build: the working folders of a module (<state>/build/<name>) are one for the checkout, so one regress run builds at a time; the
    // lock is let go before the boots (they use this run's own copies of the images)
    file_lock::FileLock build_lock = o.built ? file_lock::FileLock{} : hold(s, "build", "its build folders are in use");   // (kept images need no build folder)
    setup16::Replace replace;
    bool all_linked = true;
    const auto build_set = [&](const std::vector<std::string>& names, const stdfs::path& originals, bool all_assembly, std::string_view set) {
        std::vector<std::string> wanted;
        for (const std::string& n : names)
            if (o.only.empty() || in_list(o.only, n)) wanted.push_back(n);
        if (wanted.empty()) return;
        if (o.built) {
            for (const std::string& n : wanted) {
                if (stdfs::is_regular_file(*o.built / n)) replace[n] = *o.built / n;
                else if (!o.only.empty()) throw UsageError(std::format("--built: no {} in {}", n, fs::to_text(*o.built)));
            }
            return;
        }
        const Clock::time_point built_from = Clock::now();
        std::vector<Built> made = s.build(wanted, originals, folder, all_assembly);
        r.build_took.emplace_back(std::format("{}'s {}", set, wanted.size()), since(built_from));
        for (Built& b : made) {
            if (b.linked) replace[b.name] = b.image;
            else all_linked = false;
            r.built.push_back(std::move(b));
        }
    };
    build_set(all15_names(), s.mini_original, false, "MINI.CAB");
    if (o.built) {
        build_set(setup_names(), s.setup_original, false, "Setup");
        if (replace.empty()) throw UsageError(std::format("--built: no module of {} in {}", word(tier), fs::to_text(*o.built)));
        std::vector<std::string> ours;
        for (const auto& [n, image] : replace) ours.push_back(n);
        r.notes.push_back(std::format("--built {}: nothing was built; ours: {}", fs::to_text(*o.built), text::join(ours, ", ")));
    } else if (tier == Tier::Setup || tier == Tier::Install) {
        std::vector<std::string> as_asm, as_c;
        for (const std::string& n : setup_names()) (in_list(o.from_c, n) || in_list(setup_c_names(), n) ? as_c : as_asm).push_back(n);
        build_set(as_asm, s.setup_original, true, "Setup");
        if (!as_c.empty()) {
            build_set(as_c, s.setup_original, false, "Setup from C");
            r.notes.push_back("Setup's programs built from C (with the gate): " + text::join(as_c, ", "));
        }
    }
    setup16::Replace more;
    if (o.replace) {
        const std::string list = fs::read_text(*o.replace);
        for (const std::string_view raw : text::split(list, '\n')) {
            const std::string_view line = text::trim(raw);
            if (line.empty() || line.front() == '#') continue;
            const std::size_t at = line.rfind('=');
            const stdfs::path original = fs::from_text(line.substr(0, at)), ours = at == std::string_view::npos ? stdfs::path() : fs::from_text(line.substr(at + 1));
            if (!stdfs::is_regular_file(original) || !stdfs::is_regular_file(ours)) throw UsageError(std::format("--replace: not two files: {}", line));
            more[setup16::by_content(fs::read_file(original))] = ours;
        }
        r.notes.push_back(std::format("--replace {}: {} more files, put where the CD has their originals", fs::to_text(*o.replace), more.size()));
    }
    if (o.only.empty()) {
        for (const Expected& e : kStatusNumbers) {
            for (const Built& b : r.built) {
                if (!text::iequals(b.name, e.name)) continue;
                const std::size_t c = b.with_text >= b.assembled + b.rejected ? b.with_text - b.assembled - b.rejected : 0;
                r.notes.push_back(std::format("{}: C {} / gated {} (STATUS.md of the milestone: {} / {}){}", b.name, c, b.gated, e.c, e.gated,
                                              c == e.c && b.gated == e.gated ? "" : " -- differs; the boot verdict decides"));
            }
        }
    }
    if (o.keep_built) {
        std::error_code ec;
        stdfs::create_directories(*o.keep_built, ec);
        for (const auto& [name, image] : replace) stdfs::copy_file(image, *o.keep_built / (name), stdfs::copy_options::overwrite_existing, ec);
    }
    replace.insert(more.begin(), more.end());
    build_lock.release();
    if (!all_linked) {
        r.notes.push_back("a module did not link: nothing was booted");
        r.took = since(start);
        return r;
    }

    // boot: `runs` boots, `vms` at once, each its own CD and disk copy
    std::vector<std::string> tags;
    for (std::size_t i = 1; i <= runs; ++i) tags.push_back(std::format("{}-{}-{}", o.tag, word(tier), i));

    // reuse: the same inputs as a run that passed with at least this many boots is a pass, and no machine starts
    stdfs::path record;
    std::size_t recorded_runs = 0;
    if (o.reuse && !o.to_page && s.inputs_key && !s.passed_dir.empty()) {
        const std::string key = s.inputs_key(tier, replace);
        if (!key.empty()) {
            record = s.passed_dir / std::format("{}-{}.txt", word(tier), key);
            std::error_code ec;
            if (stdfs::is_regular_file(record, ec)) {
                try {
                    const std::string written = fs::read_text(record);
                    recorded_runs = static_cast<std::size_t>(std::stoul(std::string(text::trim(written))));
                } catch (const std::exception&) {
                    recorded_runs = 0;
                }
            }
            if (recorded_runs >= runs) {
                for (const std::string& tag : tags) {
                    Boot b;
                    b.tag = tag;
                    b.verdict = "PASS (reused)";
                    b.pass = true;
                    r.boots.push_back(std::move(b));
                }
                r.notes.push_back(std::format("reused: the inputs are byte-identical to those of a run that passed with {} boots ({}); no machine was "
                                              "started (without --reuse the boots run again)", recorded_runs, fs::to_text(record.filename())));
                r.pass = true;
                r.took = since(start);
                return r;
            }
        }
    }
    for (std::size_t first = 0; first < tags.size(); first += o.vms) {
        std::vector<std::future<Boot>> batch;
        for (std::size_t i = first; i < std::min(tags.size(), first + o.vms); ++i) {
            batch.push_back(std::async(std::launch::async, [&s, &replace, tag = tags[i], tier, to_page = o.to_page]() {
                Boot b;
                b.tag = tag;
                const Clock::time_point t0 = Clock::now();
                try {
                    // (a boot's disk, CD and screenshots are named by its tag: two runs with one tag take turns)
                    const file_lock::FileLock machine = hold(s, "boot-" + tag, "its machine " + tag + " is in use");
                    if (tier == Tier::Install) {
                        const install16::Outcome out = s.install(replace, tag, to_page);
                        b.verdict = std::string(install16::word(out.verdict));
                        b.pass = out.verdict == install16::Verdict::Pass;
                        b.screenshot = out.screenshot;
                        b.log = out.log;
                    } else {
                        const setup16::Outcome out = s.boot(replace, tag);
                        b.verdict = std::string(setup16::word(out.verdict));
                        b.pass = out.verdict == setup16::Verdict::Pass;
                        b.screenshot = out.screenshot;
                    }
                } catch (const std::exception& e) {
                    log::warn(std::format("regress: boot {} failed to run: {}", tag, e.what()));
                    b.verdict = "SLOW";
                    b.pass = false;
                }
                b.took = since(t0);
                return b;
            }));
        }
        for (auto& f : batch) r.boots.push_back(f.get());
    }
    r.pass = std::all_of(r.boots.begin(), r.boots.end(), [](const Boot& b) { return b.pass; }) && r.boots.size() == runs;
    if (r.pass && !record.empty()) {
        try {
            fs::write_text(record, std::format("{}\n", std::max(runs, recorded_runs)));
        } catch (const std::exception& e) {
            log::warn(std::format("regress: the pass could not be written down for reuse: {}", e.what()));
        }
    }
    r.took = since(start);
    return r;
}

// ---- the services over the settings --------------------------------------------------------------------------------------

namespace {

// Environment variables set for a scope and put back.
class ScopedEnv {
public:
    ScopedEnv(std::string name, const char* value) : name_(std::move(name)) {
        if (const std::optional<std::string> old = env::get(name_)) old_ = *old;
        fs::set_env(name_, std::string_view(value));
    }
    ~ScopedEnv() { fs::set_env(name_, old_ ? std::optional<std::string_view>(*old_) : std::nullopt); }
    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    std::string name_;
    std::optional<std::string> old_;
};

}  // namespace

Services production_services(const config::Config& config) {
    Services s;
    const stdfs::path state = config.state();
    // The Win95 boot files (the prepared disk, MINI.CAB and its originals, the boot floppy, Setup's originals, the runs):
    // the work folder's (setting win95_boot), else the state folder.
    const stdfs::path boot = config.path("win95_boot").value_or(state);
    const stdfs::path qemu = config.path("qemu").value_or(stdfs::path("C:/Program Files/qemu/qemu-system-i386.exe"));
    const std::optional<stdfs::path> iso = config.path("win95_setup_iso");
    s.work = state / "work" / "regress";
    s.lock_dir = s.work / "locks";
    s.mini_original = boot / "mini" / "original";
    s.setup_original = boot / "setup" / "original";
    auto kit = std::make_shared<engine::LaneKit>(config);

    s.build = [kit](const std::vector<std::string>& names, const stdfs::path& originals, const stdfs::path& outdir, bool all_assembly) {
        // Setup's own programs were proved all assembly with no gate (CB_ASM_KEEP_C names no function, CB_NO_GATE): put back after
        std::unique_ptr<ScopedEnv> keep, nogate;
        if (all_assembly) {
            keep = std::make_unique<ScopedEnv>("CB_ASM_KEEP_C", "codebreaker_none");
            nogate = std::make_unique<ScopedEnv>("CB_NO_GATE", "1");
        }
        std::vector<std::string> paths;
        for (const std::string& n : names) paths.push_back(fs::to_text(originals / n));
        const build::module::ModuleBuilder builder(kit->module_services());
        std::vector<Built> out;
        const Clock::time_point t0 = Clock::now();
        try {
            const auto made = builder.build_many(
                paths, [&](const std::string& path) -> std::optional<stdfs::path> { return outdir / stdfs::path(path).filename(); }, false);
            for (std::size_t i = 0; i < names.size(); ++i) {
                Built b;
                b.name = names[i];
                for (const auto& [path, m] : made) {
                    if (path != paths[i]) continue;
                    b.linked = m.linked();
                    if (b.linked) b.image = *m.image;
                    b.error = m.error;
                    b.functions = m.functions;
                    b.with_text = m.with_text;
                    b.assembled = m.assembled.size();
                    b.rejected = m.rejected.size();
                    b.gated = m.gated.size();
                }
                if (b.image.empty() && b.error.empty()) b.error = "no result";
                out.push_back(std::move(b));
            }
        } catch (const std::exception& e) {
            out.clear();
            for (const std::string& n : names) {
                Built b;
                b.name = n;
                b.error = e.what();
                out.push_back(std::move(b));
            }
        }
        const std::chrono::seconds total = since(t0);
        for (Built& b : out) b.took = total;   // (built side by side: the whole batch's time)
        return out;
    };

    // The machine's speed settings, both on unless the settings say otherwise:
    //   qemu_accel        unset or "auto": WHPX when QEMU has it (setup16::available_accel), else TCG; "off", "none", "0", "false", "no": TCG;
    //                     anything else is QEMU's `-accel` as it stands ("tcg", "whpx").
    //   qemu_unsafe_disk  unset: on (cache=unsafe on the run's throwaway copy of the hard disk); "0", "false", "off", "no": off.
    const std::string accel = [&]() -> std::string {
        const std::string asked = text::lower(text::trim(config.text("qemu_accel")));
        if (asked.empty() || asked == "auto") return setup16::available_accel(qemu);
        if (asked == "off" || asked == "none" || asked == "0" || asked == "false" || asked == "no") return "";
        return asked;
    }();
    const bool unsafe_disk = text::trim(config.text("qemu_unsafe_disk")).empty() || config.truthy("qemu_unsafe_disk");
    s.machine = std::format("machine: {}, {} (settings qemu_accel, qemu_unsafe_disk)", accel.empty() ? "TCG" : accel,
                            unsafe_disk ? "the throwaway disk unsynced" : "the disk synced");
    const auto machine_config = [=]() {
        setup16::Config machine = setup16::Config::in_state(boot, qemu, iso.value_or(stdfs::path()));
        machine.accel = accel;
        machine.unsafe_disk = unsafe_disk;
        return machine;
    };

    // (setting regress_welcome_seconds: how long a boot may take to Setup's Welcome dialog. It shows within a minute; a hunt for the module or function
    // that hangs it need not wait the regression's four)
    const std::optional<std::int64_t> welcome_seconds = config.integer("regress_welcome_seconds");
    s.boot = [machine_config, welcome_seconds](const setup16::Replace& replace, const std::string& tag) {
        setup16::Options options;
        if (welcome_seconds && *welcome_seconds > 0)
            options.timing.welcome_polls = static_cast<int>(std::max<std::int64_t>(1, *welcome_seconds * 1000 / options.timing.welcome_poll.count()));
        return setup16::continue_test(machine_config(), replace, tag, options);
    };

    // FIX95CPU's disk: the Windows 95 design folder's (beside the corpus)
    const std::optional<stdfs::path> corpus = config.path("corpus");
    const stdfs::path design = corpus ? corpus->parent_path().parent_path() : stdfs::path();
    const stdfs::path fix95cpu = stdfs::exists(design / "media" / "vm" / "FIX95CPU.IMA") ? design / "media" / "vm" / "FIX95CPU.IMA" : design / "vm" / "FIX95CPU.IMA";
    // The install knows Setup's pages by what is on the screen (install16::Timing::recognise) unless install_recognise_screens is 0, false, off or no
    // (then it waits the fixed times the first full install measured).
    const bool recognise = text::trim(config.text("install_recognise_screens")).empty() || config.truthy("install_recognise_screens");
    // FIX95CPU's patched files cached under <state>/cache/fix95cpu and installed by Setup itself (no floppy stage) when the setting
    // install_preapply_fix95cpu is true. Off by default (2026-11-19): with the cache, the first restart still failed at "While
    // initializing device IOS" -- the patched IOS.VXD Setup was given is not the one that boot loads; not yet known why.
    const bool preapply = config.truthy("install_preapply_fix95cpu");
    const stdfs::path fix_cache = preapply ? state / "cache" / "fix95cpu" : stdfs::path();
    s.passed_dir = state / "work" / "regress" / "passed";
    // The key of a tier's inputs: the bytes of every built image, of this program and of the fix disk; size and write time of the big fixed files
    // (the disk, the Setup CD, the floppies, MINI.CAB, the originals, the emulator); and the settings that change the machine or how it is driven.
    s.inputs_key = [state, boot, qemu, iso, fix95cpu, accel, unsafe_disk, recognise, preapply](Tier tier, const setup16::Replace& replace) {
        std::string text = std::format("v1 {} accel={} unsafe_disk={} recognise={}\n", word(tier), accel, unsafe_disk, tier == Tier::Install && recognise);
        std::error_code ec;
        const auto content = [&](const stdfs::path& p) {
            try {
                return crypto::to_hex(crypto::sha256(fs::read_file(p)));
            } catch (const std::exception&) {
                return std::string("unreadable");
            }
        };
        const auto stat = [&](const stdfs::path& p) {
            std::error_code e;
            if (!stdfs::is_regular_file(p, e)) return std::string("missing");
            return std::format("{}:{}", fs::file_size(p), fs::last_write_time(p).time_since_epoch().count());
        };
        for (const auto& [name, image] : replace) text += std::format("module {} {}\n", text::upper(name), content(image));
        text += std::format("harness {}\n", content(fs::executable_path()));
        text += std::format("qemu {}\n", stat(qemu));
        stdfs::path x86_64 = qemu;
        x86_64.replace_filename(text::replace_all(fs::to_text(qemu.filename()), "i386", "x86_64"));
        if (accel.starts_with("whpx")) text += std::format("qemu64 {}\n", stat(x86_64));
        text += std::format("iso {}\ndisk {}\ncab {}\nfloppy {}\n", stat(iso.value_or(stdfs::path())), stat(boot / "mini" / "prepared_hd.img"),
                            stat(boot / "mini" / "MINI.CAB"), stat(boot / "bootfloppy" / "boot95_is.img"));
        if (tier == Tier::Install) text += std::format("fix95cpu {} preapply={}\n", content(fix95cpu), preapply);
        for (const stdfs::path& dir : {boot / "mini" / "original", boot / "setup" / "original"}) {
            std::vector<stdfs::path> files;
            for (stdfs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
                if (it->is_regular_file(ec)) files.push_back(it->path());
            std::sort(files.begin(), files.end());
            for (const stdfs::path& f : files) text += std::format("original {} {}\n", text::upper(fs::to_text(f.filename())), stat(f));
        }
        return crypto::to_hex(crypto::sha256(ByteView(reinterpret_cast<const std::uint8_t*>(text.data()), text.size())));
    };
    s.install = [machine_config, fix95cpu, recognise, fix_cache](const setup16::Replace& replace, const std::string& tag, int to_page) {
        install16::Options options;
        options.timing.recognise = recognise || to_page > 0;   // (the pages are counted by what is on the screen)
        options.timing.wizard_pages = to_page;
        options.fix_cache = fix_cache;
        return install16::install(machine_config(), replace, tag, fix95cpu, options);
    };

    s.free_gb = [state]() {
        std::error_code ec;
        const stdfs::space_info info = stdfs::space(state, ec);
        return ec ? 0.0 : static_cast<double>(info.available) / (1024.0 * 1024.0 * 1024.0);
    };

    s.missing = [qemu, iso, state, boot, fix95cpu](Tier tier) {
        std::vector<std::string> lacks;
        std::error_code ec;
        const auto need = [&](const stdfs::path& p, const char* what) {
            if (p.empty() || !stdfs::exists(p, ec)) lacks.push_back(std::format("{} ({})", what, fs::to_text(p)));
        };
        if (tier == Tier::Slow) return lacks;
        need(qemu, "qemu (setting qemu)");
        need(iso.value_or(stdfs::path()), "the Windows 95 Setup CD (setting win95_setup_iso)");
        need(boot / "mini" / "prepared_hd.img", "the prepared disk");
        need(boot / "mini" / "MINI.CAB", "MINI.CAB");
        need(boot / "bootfloppy" / "boot95_is.img", "the boot floppy");
        for (const std::string& n : all15_names()) need(boot / "mini" / "original" / n, "an original of MINI.CAB");
        if (tier == Tier::Install) need(fix95cpu, "FIX95CPU's disk, FIX95CPU.IMA of the Windows 95 design folder");
        if (tier == Tier::Setup || tier == Tier::Install)
            for (const std::string& n : setup_names()) need(boot / "setup" / "original" / n, "an original of Setup's programs");
        return lacks;
    };

    s.run_exe = [](const std::vector<std::string>& argv, std::chrono::minutes timeout) {
        const process::ProcessResult r =
            process::run({.argv = argv, .err = process::Capture::Merge, .timeout = std::chrono::duration_cast<std::chrono::milliseconds>(timeout)});
        return std::pair<int, std::string>{r.timed_out ? -1 : static_cast<int>(r.exit_code), text::sanitize_utf8(std::string(r.out.begin(), r.out.end()))};
    };
    s.setting_path = [config](const std::string& key) { return config.path(key); };
    return s;
}

cli::Command command(const config::Config& config) {
    cli::Command c{"regress",
                   "the milestone regression: the all-15 Setup boot, the Setup chain, the full install, the slow cases",
                   {cli::Positional{"tier", "all15 | setup | install | slow"},
                    cli::Option{"--runs", "", "boots, each from a fresh CD and disk (default 2; install: 1)", cli::Arg::Value, "N"},
                    cli::Option{"--vms", "", "boots at once, 1 to 3 (default 1)", cli::Arg::Value, "N"},
                    cli::Option{"--only", "", "rebuild only these modules, the rest stay the originals (a look, not the regression)", cli::Arg::Value, "NAME,..."},
                    cli::Option{"--keep-built", "", "keep the built images in this folder", cli::Arg::Value, "DIR"},
                    cli::Option{"--replace", "", "more files for Setup's CD: a list of original=ours lines; every file with the original's bytes becomes ours", cli::Arg::Value, "LIST"},
                    cli::Option{"--built", "", "build nothing: boot the images kept in this folder by --keep-built (those --only names, or all)", cli::Arg::Value, "DIR"},
                    cli::Option{"--to-page", "", "install: end each run at this page of Setup's wizard (License 1 ... Start Copying 10), PASS when it shows", cli::Arg::Value, "N"},
                    cli::Option{"--c", "", "setup, install: build these of Setup's programs from C, gated, as well as SETUP.EXE, W95INF16.DLL and SUEXPAND.DLL", cli::Arg::Value, "NAME,..."},
                    cli::Option{"--tag", "", "the name the boots' screenshots are filed under (default regress)", cli::Arg::Value, "TAG"},
                    cli::Option{"--reuse", "", "a pass without booting when every input is byte-identical to a run that passed (also the setting regress_reuse)"},
                    cli::Option{"--cases", "", "slow: the cases file (default tools/tests/regress/slow.json)", cli::Arg::Value, "FILE"},
                    cli::Option{"--exe", "", "slow: the codebreaker program the cases run (default: this one)", cli::Arg::Value, "FILE"}},
                   {},
                   {},
                   "Verify",
                   "all15 rebuilds the 15 modules of Setup's MINI.CAB from source, puts them on Setup's CD and boots Windows 95 Setup in QEMU to the License "
                   "page (PASS in every run). setup adds Setup's own seven 16-bit programs: SETUP.EXE, W95INF16.DLL and SUEXPAND.DLL from C (gated), the other four as all assembly (--c builds more of them from C). install builds both sets and installs Windows 95 on them in "
                   "QEMU to the desktop (the copy, the restart, FIX95CPU's disk, Windows finishing its setup; ten minutes or more a run on WHPX, an hour on TCG; the last screen of each stage is "
                   "kept under <state>/phase3/shots). slow runs the commands of the cases file. "
                   "At most 3 machines at once; only the machines this run started are stopped; the run's copies are deleted; nothing starts with under 30 GB "
                   "free. Exit 0 on PASS, 1 on FAIL or a run that could not start."};
    c.handler = [config](const cli::Args& args) {
        const std::string name = args.required("tier");
        const std::optional<Tier> tier = tier_named(name);
        if (!tier) throw UsageError("regress: '" + name + "' is not all15, setup, install or slow");
        Options o;
        if (const auto v = args.integer<std::size_t>("runs")) o.runs = *v;
        if (const auto v = args.integer<std::size_t>("vms")) o.vms = *v;
        for (const std::string& list : args.values("only"))
            for (const std::string_view part : text::split_trim(list, ',')) o.only.push_back(text::upper(part));
        if (const auto v = args.value("keep-built")) o.keep_built = fs::from_text(*v);
        if (const auto v = args.value("built")) o.built = fs::from_text(*v);
        if (const auto v = args.value("replace")) o.replace = fs::from_text(*v);
        if (const auto v = args.integer<int>("to-page")) o.to_page = *v;
        for (const std::string& list : args.values("c"))
            for (const std::string_view part : text::split_trim(list, ',')) o.from_c.push_back(text::upper(part));
        if (const auto v = args.value("tag")) o.tag = *v;
        o.reuse = args.flag("reuse") || config.truthy("regress_reuse");
        o.cases = args.value("cases") ? fs::from_text(*args.value("cases")) : config.checkout_root() / "tools" / "tests" / "regress" / "slow.json";
        if (const auto v = args.value("exe")) o.exe = fs::from_text(*v);
        else {                                                                       // this program
            if (const stdfs::path self = fs::executable_path(); !self.empty()) o.exe = self;
        }
        const Report r = run(*tier, production_services(config), o);
        cb::out("{}", r.text());
        return r.pass ? kExitOk : kExitFailed;
    };
    return c;
}

}  // namespace cb::app::regress

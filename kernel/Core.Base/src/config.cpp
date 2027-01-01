// base/config.cpp -- see config.hpp.
#include "base/config.hpp"

#include "base/host_tools.hpp"
#include "base/tool_catalog.hpp"


#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <format>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>

#include "core/data_file.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/parts.hpp"

#include <nlohmann/json.hpp>
#include "core/text.hpp"

namespace cb::config {

namespace {

namespace stdfs = std::filesystem;

// The defaults settings.json overrides (the same keys the terminal UI client reads).
struct Default {
    std::string_view key;
    std::string_view value;
};
constexpr std::array kDefaults{
    Default{"tracer_bin", "build"},
    Default{"ppc_binutils", "toolchains/powerpc-binutils"},
    Default{"threads", ""},
    Default{"struct_recovery", "all"},
};

// The settings whose value is a path (relative ones are taken against the checkout): the path keys, plus
// "reference" (a relative one is taken against the checkout, not the working folder).
constexpr std::array<std::string_view, 35> kPathSettings{
    "corpus",        "openwatcom",   "build_cache",  "decompiler_bin", "tracer_bin",
    "state",         "powerpc_tools", "powerpc_lib", "period_compiler", "msc6",
    "xenix_c",       "masm",         "msvc152",        "java",
    "xbox360_sdk",   "host_cxx",     "msbuild",      "java_overlays",  "java_libs",        "visual_studio",
    "ppc_binutils",  "converted",    "xbox360_keys", "xbox360_crypto_bin", "xbox360_runtime", "ilspycmd", "xna_overlays",
    "win95_installed_hd", "work_folder", "win95_setup_iso", "win95_boot", "design", "reference", "cmake", "xbox360_games"};

std::string as_text(const Value& v) {
    if (const auto* s = std::get_if<std::string>(&v)) return *s;
    if (const auto* i = std::get_if<std::int64_t>(&v)) return std::to_string(*i);
    if (const auto* d = std::get_if<double>(&v)) return std::format("{}", *d);
    if (const auto* b = std::get_if<bool>(&v)) return *b ? "true" : "false";
    return {};
}

bool has_checkout_marks(const stdfs::path& dir) {
    std::error_code ec;
    // CodeBreaker's root: config/ beside kernel/ (up to 3.1.0: beside src/)
    // ... and a download's has its files in one (up to 4.0.2: in the same folders)
    return data_file::is_root(dir) || (stdfs::is_directory(dir / "config", ec) &&
                                       (stdfs::is_directory(dir / "kernel", ec) || stdfs::is_directory(dir / "src", ec)));
}

std::optional<stdfs::path> checkout_at_or_above(stdfs::path dir) {
    std::error_code ec;
    dir = stdfs::weakly_canonical(dir, ec);
    for (;;) {
        if (has_checkout_marks(dir)) return dir;
        stdfs::path up = dir.parent_path();
        if (up.empty() || up == dir) return std::nullopt;
        dir = up;
    }
}

stdfs::path running_executable() { return fs::executable_path(); }

// Whether a file's value for a setting is one this system can use: a Windows path with a drive ("C:/WATCOM", "C:\\WATCOM") names nothing
// anywhere else, so off Windows such a path setting is passed over and the tool is found as if it said nothing (settings.json is shared by both).
bool usable_here(std::string_view key, const Value& v) {
    const auto* s = std::get_if<std::string>(&v);
    return s == nullptr || !Config::is_path_setting(key) || !fs::is_foreign_path(*s);
}

}  // namespace

bool Config::is_path_setting(std::string_view key) {
    return std::find(kPathSettings.begin(), kPathSettings.end(), key) != kPathSettings.end();
}

namespace {

// A JSON object's scalar settings into `out` and its "corpora" into `corpora`, the other objects into `objects`
// (when given). Path settings are made absolute against `base` when `absolute` (the work folder's file).
void read_settings(const Json& doc, const stdfs::path& base, bool absolute, std::map<std::string, Value, std::less<>>& out,
                   std::map<std::string, std::string, std::less<>>& corpora, std::map<std::string, std::string, std::less<>>* objects) {
    auto folder = [&](const std::string& text) {
        const stdfs::path f = fs::from_text(text);
        return absolute && f.is_relative() ? fs::to_text((base / f).lexically_normal()) : text;
    };
    for (auto it = doc.begin(); it != doc.end(); ++it) {
        const Json& v = it.value();
        if (it.key() == "corpora") {
            if (v.is_object())
                for (auto ct = v.begin(); ct != v.end(); ++ct)
                    if (ct.value().is_string()) corpora[ct.key()] = folder(ct.value().get<std::string>());
            continue;
        }
        if (v.is_string()) out[it.key()] = Config::is_path_setting(it.key()) ? folder(v.get<std::string>()) : v.get<std::string>();
        else if (v.is_boolean()) out[it.key()] = v.get<bool>();
        else if (v.is_number_integer()) out[it.key()] = v.get<std::int64_t>();
        else if (v.is_number_float()) out[it.key()] = v.get<double>();
        else if (v.is_object() && objects) {   // shown by `settings`; read by whoever owns it (kits: exact/toolchain)
            std::string text;
            for (auto ot = v.begin(); ot != v.end(); ++ot)
                text += (text.empty() ? "" : ", ") + ot.key() + "=" + (ot.value().is_string() ? ot.value().get<std::string>() : ot.value().dump());
            (*objects)[it.key()] = text;
        }
        // (null and lists are not settings this reads: left unset)
    }
}

Json load_object(const stdfs::path& file) {
    Json doc;
    try {
        doc = json::load(file);
    } catch (const Error& e) {
        throw FormatError(fs::to_text(file), 0, e.what());
    }
    if (!doc.is_object()) throw FormatError(fs::to_text(file), 0, "not a JSON object");
    return doc;
}

}  // namespace

std::optional<stdfs::path> Config::work_file() const {
    const auto folder = work_folder();
    if (!folder) return std::nullopt;
    return *folder / "codebreaker.json";
}

void Config::load_work_folder() {
    const auto file = work_file();
    std::error_code ec;
    if (!file || !stdfs::is_regular_file(*file, ec)) return;   // no work folder, or one without a file: nothing it says
    read_settings(load_object(*file), file->parent_path(), true, work_, work_corpora_, nullptr);
}

Config Config::load(const stdfs::path& checkout_root) { return load(checkout_root, checkout_root); }

Config Config::load(const stdfs::path& checkout_root, const stdfs::path& settings_root) {
    Config c;
    c.root_ = checkout_root;
    c.settings_root_ = settings_root;
    const stdfs::path file = settings_root / "settings.json";
    std::error_code ec;
    if (stdfs::exists(file, ec)) read_settings(load_object(file), settings_root, settings_root != checkout_root, c.file_, c.file_corpora_, &c.file_objects_);
    c.load_work_folder();
    c.load_attached();
    return c;
}

// The tools attached on this computer (config/attached_tools.json of the main checkout), by the setting each one fills.
void Config::load_attached() {
    const std::map<std::string, tools::Attached> attached = tools::read_attached(tools::attached_file(main_checkout()));
    if (attached.empty()) return;   // (most loads: the catalog is read only when something is attached)
    const std::vector<tools::Tool> catalog = tools::catalog_of(root_);
    for (const auto& [id, a] : attached) {
        if (a.value.empty()) continue;
        for (const tools::Tool& t : catalog)
            if (t.id == id && !t.setting.empty()) attached_.emplace(t.setting, a.value);
    }
}

// What this computer has for a setting is looked for when that setting is asked for, and only that: a command that asks where its state goes
// must not wait for the Visual Studio Installer to be asked where Visual Studio is (that was two thirds of the time CodeBreaker took to start).
struct Config::Host {
    std::mutex lock;
    std::filesystem::path root;
    std::optional<tools::Finder> finder;                             // made when first needed
    std::optional<std::map<std::string, std::string>> given;         // what another process found (take_found): nothing is looked for

    std::optional<std::string> find(std::string_view key) {
        const std::lock_guard hold(lock);
        if (given) {
            const auto it = given->find(std::string(key));
            return it == given->end() ? std::nullopt : std::optional<std::string>(it->second);
        }
        // (a tool that fills a setting is described in the file of that name, so any other setting, such as "state", reads no file of the catalog)
        if (key.empty() || !finder && !fs::is_there(root / "config" / "tools" / fs::from_text(std::string(key) + ".json"))) return std::nullopt;
        return tools_here().value_of(key);
    }
    std::map<std::string, std::string> all() {
        const std::lock_guard hold(lock);
        if (given) return *given;
        std::map<std::string, std::string> out;
        for (const tools::Tool& t : tools_here().catalog())
            if (!t.setting.empty() && !out.contains(t.setting))
                if (auto v = finder->value_of(t.setting)) out.emplace(t.setting, std::move(*v));
        return out;
    }

private:
    tools::Finder& tools_here() {
        if (!finder) finder.emplace(tools::catalog_of(root));
        return *finder;
    }
};

void Config::look_on_host() {
    host_ = std::make_shared<Host>();
    host_->root = root_;
}

void Config::take_found(const std::map<std::string, std::string>& found) {
    host_ = std::make_shared<Host>();
    host_->root = root_;
    host_->given = found;
}

std::map<std::string, std::string> Config::found_on_host() const {
    std::map<std::string, std::string> out;
    if (!host_) return out;
    for (const auto& [key, value] : host_->all())
        if (source(key) == Source::Host) out.emplace(key, value);
    return out;
}

Config::Source Config::source(std::string_view key) const {
    if (auto env = env::family("CB_", text::upper(key)); env && !env->empty()) return Source::Environment;
    if (auto it = file_.find(key); it != file_.end() && usable_here(key, it->second)) return Source::SettingsFile;
    if (auto it = work_.find(key); it != work_.end() && usable_here(key, it->second)) return Source::WorkFolder;
    if (auto it = attached_.find(key); it != attached_.end() && usable_here(key, it->second)) return Source::Attached;
    if (host_ && host_->find(key)) return Source::Host;
    for (const Default& d : kDefaults)
        if (d.key == key) return Source::Default;
    return Source::None;
}

Value Config::value(std::string_view key) const {
    if (auto env = env::family("CB_", text::upper(key)); env && !env->empty()) return *env;
    if (auto it = file_.find(key); it != file_.end() && usable_here(key, it->second)) return it->second;
    if (auto it = work_.find(key); it != work_.end() && usable_here(key, it->second)) return it->second;
    if (auto it = attached_.find(key); it != attached_.end() && usable_here(key, it->second)) return it->second;
    if (host_)
        if (auto found = host_->find(key)) return std::move(*found);
    for (const Default& d : kDefaults)
        if (d.key == key) return std::string(d.value);
    return std::monostate{};
}

std::string Config::text(std::string_view key) const { return as_text(value(key)); }

std::optional<stdfs::path> Config::path(std::string_view key) const {
    const std::string t = text(key);
    if (t.empty()) return std::nullopt;
    stdfs::path p = fs::from_text(t);
    if (p.is_relative() && is_path_setting(key)) p = (source(key) == Source::Default ? settings_root_ : root_) / p;   // (only path settings are joined)
    return p.lexically_normal();
}

std::optional<std::int64_t> Config::integer(std::string_view key) const {
    const Value v = value(key);
    if (const auto* i = std::get_if<std::int64_t>(&v)) return *i;
    if (const auto* d = std::get_if<double>(&v)) return static_cast<std::int64_t>(*d);
    if (const auto* b = std::get_if<bool>(&v)) return *b ? 1 : 0;
    if (const auto* s = std::get_if<std::string>(&v)) return text::parse_int<std::int64_t>(text::trim(*s));
    return std::nullopt;
}

std::optional<double> Config::number(std::string_view key) const {
    const Value v = value(key);
    if (const auto* i = std::get_if<std::int64_t>(&v)) return static_cast<double>(*i);
    if (const auto* d = std::get_if<double>(&v)) return *d;
    if (const auto* b = std::get_if<bool>(&v)) return *b ? 1.0 : 0.0;
    if (const auto* s = std::get_if<std::string>(&v)) {
        const std::string t(text::trim(*s));
        if (t.empty()) return std::nullopt;
        char* end = nullptr;
        const double d = std::strtod(t.c_str(), &end);
        if (end == t.c_str() + t.size()) return d;
    }
    return std::nullopt;
}

bool Config::truthy(std::string_view key) const {
    const Value v = value(key);
    if (const auto* b = std::get_if<bool>(&v)) return *b;
    if (const auto* i = std::get_if<std::int64_t>(&v)) return *i != 0;
    if (const auto* d = std::get_if<double>(&v)) return *d != 0;
    if (const auto* s = std::get_if<std::string>(&v)) {
        const std::string t = text::lower(text::trim(*s));
        return !(t.empty() || t == "0" || t == "false" || t == "no" || t == "off" || t == "none");
    }
    return false;
}

std::vector<std::string> Config::keys() const {
    std::set<std::string> all;
    for (const auto& [key, v] : file_) all.insert(key);
    for (const auto& [key, v] : work_) all.insert(key);
    if (!file_corpora_.empty() || !work_corpora_.empty()) all.insert("corpora");
    for (const auto& [key, v] : file_objects_) all.insert(key);
    for (const Default& d : kDefaults) all.insert(std::string(d.key));
    for (std::string_view key : kPathSettings)
        if (key != "reference") all.insert(std::string(key));
    return {all.begin(), all.end()};
}

std::optional<std::string> Config::object_text(std::string_view key) const {
    const auto it = file_objects_.find(key);
    return it == file_objects_.end() ? std::nullopt : std::optional<std::string>(it->second);
}

std::string Config::corpora_text() const {
    std::string out;
    for (const auto& [name, folder] : file_corpora_) out += (out.empty() ? "" : ", ") + name + "=" + folder;
    return out;
}

// The folder a run keeps what it makes in: setting "state" (the work folder names its own in codebreaker.json), else the work
// folder's codebreaker/, else <checkout>/work/state (a command run on no target; the program sets CB_STATE beside a file it is
// given when there is no work folder: app/program.cpp).
stdfs::path Config::converted_root() const {
    if (auto c = path("converted")) return *c;
    if (auto w = work_folder()) return *w / "converted";
    return root_ / "work" / "converted";
}

stdfs::path Config::state() const {
    if (auto s = path("state")) return *s;
    if (auto w = work_folder()) return *w / "codebreaker";
    return root_ / "work" / "state";
}

stdfs::path Config::state(const stdfs::path& inside) const {
    const stdfs::path p = state() / inside;
    fs::make_dirs(p.parent_path());
    return p;
}

std::map<std::string, stdfs::path> Config::corpora() const {
    std::map<std::string, stdfs::path> out;
    for (const auto& [name, folder] : work_corpora_) out[name] = fs::from_text(folder).lexically_normal();
    for (const auto& [name, folder] : file_corpora_) {
        stdfs::path f = fs::from_text(folder);
        out[name] = (f.is_relative() ? root_ / f : f).lexically_normal();
    }
    const std::string target = text("target");
    if (!out.contains(target))
        if (auto c = path("corpus")) out[target] = *c;
    return out;
}

cb::base::Products Config::products() const {
    cb::base::Products p;
    p.checkout_root = root_;
    for (const auto& [name, folder] : work_corpora_) p.listed[name] = fs::from_text(folder).lexically_normal();
    for (const auto& [name, folder] : file_corpora_) {
        stdfs::path f = fs::from_text(folder);
        p.listed[name] = (f.is_relative() ? root_ / f : f).lexically_normal();
    }
    p.target = text("target");
    p.target_folder = path("corpus").value_or(stdfs::path{});
    p.state = state();
    p.reference = path("reference");
    p.design = path("design");
    return p;
}

cb::parallel::WorkerPolicy Config::worker_policy() const {
    cb::parallel::WorkerPolicy w;
    w.workers = static_cast<int>(std::clamp<std::int64_t>(integer("workers").value_or(0), 0, 4096));
    w.low_load = truthy("low_load");
    return w;
}

cb::base::budget::Limits Config::budget_limits() const {
    cb::base::budget::Limits l;
    l.workers = worker_policy();
    l.min_free_gb = number("min_free_gb").value_or(6.0);
    l.slot_dir = state() / "slots";
    return l;
}

stdfs::path Config::main_checkout() const {
    const stdfs::path dot = root_ / ".git";
    std::error_code ec;
    if (!stdfs::is_regular_file(dot, ec)) return root_;
    std::ifstream f(dot, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string line(text::trim(ss.str()));
    constexpr std::string_view kGitdir = "gitdir:";
    if (!line.starts_with(kGitdir)) return root_;
    const stdfs::path where = fs::from_text(std::string(text::trim(std::string_view(line).substr(kGitdir.size())))).lexically_normal();
    const stdfs::path up = where.parent_path();   // <main>/.git/worktrees
    if (up.filename() == "worktrees" && up.parent_path().filename() == ".git") return up.parent_path().parent_path();
    return root_;
}

stdfs::path find_checkout() {
    if (const auto env = env::path("CB_CHECKOUT_ROOT")) return *env;
    if (const stdfs::path& home = parts::home().folder; !home.empty()) return home;
    if (const stdfs::path exe = running_executable(); !exe.empty())
        if (auto c = checkout_at_or_above(exe.parent_path())) return *c;
    std::error_code ec;
    const stdfs::path cwd = stdfs::current_path(ec);
    if (auto c = checkout_at_or_above(cwd)) return *c;
    return cwd;
}

const Config& current() {
    static std::once_flag once;
    static Config config;
    std::call_once(once, [] {
        config = Config::load(find_checkout());
        if (!env::flag("CB_NO_HOST_SCAN")) config.look_on_host();
    });
    return config;
}

std::optional<stdfs::path> xbox360_games(const Config& config) {
    if (const auto env = env::path("CB_GAMES")) return *env;
    return config.path("xbox360_games");
}

}  // namespace cb::config

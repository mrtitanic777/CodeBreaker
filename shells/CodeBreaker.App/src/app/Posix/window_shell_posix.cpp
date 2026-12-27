// cb-unity: alone
// app/Posix/window_shell_posix.cpp -- see window_shell_posix.hpp.
#include "app/Posix/window_shell_posix.hpp"

#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <fstream>
#include <map>
#include <utility>

#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/text.hpp"

namespace cb::app::window {

namespace desktop {

namespace {

std::vector<char*> pointers(const std::vector<std::string>& argv) {
    std::vector<char*> out;
    for (const std::string& a : argv) out.push_back(const_cast<char*>(a.c_str()));   // (execv's own type; it changes nothing)
    out.push_back(nullptr);
    return out;
}

// In a new process, before the program: only what may be called there.
void take_null(int descriptor, int flags) {
    const int null = ::open("/dev/null", flags);
    if (null >= 0) ::dup2(null, descriptor);
    if (null > 2) ::close(null);
}

std::string all_of(const Child& child) {
    std::string out;
    std::array<char, 4096> part{};
    for (ssize_t n = 0; (n = ::read(child.output, part.data(), part.size())) > 0;) out.append(part.data(), static_cast<std::size_t>(n));
    return out;
}

bool on_kde() { return text::lower(env::get("XDG_CURRENT_DESKTOP").value_or("")).find("kde") != std::string::npos; }

std::uint32_t rgb(int r, int g, int b) { return static_cast<std::uint32_t>(r) << 16 | static_cast<std::uint32_t>(g) << 8 | static_cast<std::uint32_t>(b); }

// "61,174,233" as KDE writes a colour.
std::optional<std::array<int, 3>> kde_color(const std::string& value) {
    std::array<int, 3> c{};
    if (std::sscanf(value.c_str(), "%d,%d,%d", &c[0], &c[1], &c[2]) != 3) return std::nullopt;
    for (int& v : c) v = std::clamp(v, 0, 255);
    return c;
}

std::filesystem::path kde_settings() {
    const std::string config = env::get("XDG_CONFIG_HOME").value_or(env::get("HOME").value_or("") + "/.config");
    return std::filesystem::path(config) / "kdeglobals";
}

Look kde_look() {
    std::map<std::string, std::string> values;   // "Colors:Window/BackgroundNormal"
    std::ifstream file(kde_settings());
    std::string group;
    for (std::string line; std::getline(file, line);) {
        if (line.starts_with('[') && line.ends_with(']')) group = line.substr(1, line.size() - 2);
        else if (const std::size_t at = line.find('='); at != std::string::npos) values[group + "/" + line.substr(0, at)] = line.substr(at + 1);
    }
    Look out;
    if (const auto back = kde_color(values["Colors:Window/BackgroundNormal"])) out.dark = (*back)[0] * 3 + (*back)[1] * 6 + (*back)[2] < 1280;
    if (const auto accent = kde_color(values["General/AccentColor"])) out.accent = rgb((*accent)[0], (*accent)[1], (*accent)[2]);
    out.animations = values["KDE/AnimationDurationFactor"] != "0";
    return out;
}

// GNOME's settings, which most other desktops keep too.
Look gnome_look() {
    Look out;
    const std::string program = find_program("gsettings");
    if (program.empty()) return out;
    const Child child = start_child({program, "list-recursively", "org.gnome.desktop.interface"});
    if (!child) return out;
    const std::string lines = all_of(child);
    wait_for(child);
    const auto value = [&](const std::string& key) {
        const std::string wanted = "org.gnome.desktop.interface " + key + " ";
        const std::size_t at = lines.find(wanted);
        if (at == std::string::npos) return std::string();
        const std::size_t from = at + wanted.size();
        std::string v = lines.substr(from, lines.find('\n', from) - from);
        std::erase(v, '\'');
        return v;
    };
    const std::string scheme = value("color-scheme");
    out.dark = scheme == "prefer-dark" || (scheme.empty() && text::lower(value("gtk-theme")).find("dark") != std::string::npos);
    out.animations = value("enable-animations") != "false";
    static const std::map<std::string, std::uint32_t> accents = {{"teal", 0x2190A4}, {"green", 0x3A944A}, {"yellow", 0xC88800}, {"orange", 0xED5B00},
                                                                 {"red", 0xE62D42}, {"pink", 0xD56199}, {"purple", 0x9141AC}, {"slate", 0x6F8396}};
    if (const auto accent = accents.find(value("accent-color")); accent != accents.end()) out.accent = accent->second;   // (blue is the design's)
    return out;
}

Look& kept_look() {
    static Look kept = on_kde() ? kde_look() : gnome_look();
    return kept;
}

// `text` between quotes for a GVariant, which gdbus reads its arguments as.
std::string gvariant(const std::string& text) {
    std::string out = "'";
    for (const char c : text) {
        if (c == '\'' || c == '\\') out += '\\';
        out += c;
    }
    return out + "'";
}

}  // namespace

std::string find_program(const std::string& name) {
    const std::string folders = env::get("PATH").value_or("/usr/local/bin:/usr/bin:/bin");
    for (const std::string_view folder : text::split(folders, ':')) {
        if (folder.empty()) continue;
        const std::string path = std::string(folder) + "/" + name;
        if (::access(path.c_str(), X_OK) == 0 && !std::filesystem::is_directory(path)) return path;
    }
    return {};
}

Child start_child(const std::vector<std::string>& argv) {
    int ends[2] = {-1, -1};
    if (::pipe2(ends, O_CLOEXEC) != 0) return {};
    std::vector<char*> words = pointers(argv);
    const pid_t parent = ::getpid();
    const pid_t pid = ::fork();
    if (pid == 0) {
        ::prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (::getppid() != parent) ::_exit(1);
        take_null(0, O_RDONLY);
        ::dup2(ends[1], 1);
        take_null(2, O_WRONLY);
        ::execv(words[0], words.data());
        ::_exit(127);
    }
    ::close(ends[1]);
    if (pid < 0) {
        ::close(ends[0]);
        return {};
    }
    return {pid, ends[0]};
}

int wait_for(const Child& child) {
    ::close(child.output);
    int status = 0;
    while (::waitpid(child.pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

void stop(const Child& child) {
    ::kill(child.pid, SIGTERM);
    wait_for(child);
}

bool start_detached(const std::vector<std::string>& argv) {
    if (argv.empty() || argv[0].empty()) return false;
    std::vector<char*> words = pointers(argv);
    const pid_t pid = ::fork();
    if (pid == 0) {   // a second process, in a session of its own, whose parent is gone at once
        ::setsid();
        if (::fork() != 0) ::_exit(0);
        take_null(0, O_RDONLY);
        take_null(1, O_WRONLY);
        take_null(2, O_WRONLY);
        ::execv(words[0], words.data());
        ::_exit(127);
    }
    if (pid < 0) return false;
    while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
    return true;
}

const Look& look() { return kept_look(); }
void read_look() { kept_look() = on_kde() ? kde_look() : gnome_look(); }

std::vector<std::string> look_watcher() {
    if (on_kde()) {   // (KDE says it on the bus; the file has changed by then)
        const std::string bus = find_program("gdbus");
        if (bus.empty()) return {};
        return {bus, "monitor", "--session", "--dest", "org.kde.KWin", "--object-path", "/KGlobalSettings"};
    }
    const std::string program = find_program("gsettings");
    if (program.empty()) return {};
    return {program, "monitor", "org.gnome.desktop.interface"};
}

void open(const std::string& what) {
    if (const std::string program = find_program("xdg-open"); !program.empty()) start_detached({program, what});
    else if (const std::string gio = find_program("gio"); !gio.empty()) start_detached({gio, "open", what});
    else if (const std::string wsl = find_program("wslview"); !wsl.empty()) start_detached({wsl, what});
}

std::vector<std::string> show_command(const std::filesystem::path& file) {
    const std::string bus = find_program("gdbus");
    if (bus.empty()) return {};
    return {bus, "call", "--session", "--timeout", "3", "--dest", "org.freedesktop.FileManager1", "--object-path", "/org/freedesktop/FileManager1", "--method",
            "org.freedesktop.FileManager1.ShowItems", "[" + gvariant(to_uri(file)) + "]", "''"};
}

std::vector<std::string> pick_command(const std::string& title, const std::vector<FileKind>& kinds, bool several, bool folder) {
    // Every kind's name, then its endings
    std::vector<std::string> asked;
    for (const FileKind& k : kinds) asked.push_back(k.name + "|" + text::join(k.endings, " "));
    void* gtk = ::dlopen("libgtk-3.so.0", RTLD_LAZY | RTLD_LOCAL);   // (only asked whether it is there: the picker opens it in a process of its own)
    if (gtk != nullptr) ::dlclose(gtk);
    const std::string kdialog = find_program("kdialog");
    if (gtk != nullptr && (kdialog.empty() || !on_kde())) {
        std::vector<std::string> out = {"/proc/self/exe", "app", "--pick", folder ? "folder" : several ? "files" : "file", title};
        out.insert(out.end(), asked.begin(), asked.end());
        return out;
    }
    const auto patterns = [](const FileKind& k) {
        std::string out;
        for (const std::string& e : k.endings) out += (out.empty() ? "*" : " *") + e;
        return out.empty() ? std::string("*") : out;
    };
    if (!kdialog.empty()) {
        if (folder) return {kdialog, "--title", title, "--getexistingdirectory", "."};
        std::string filter;
        for (const FileKind& k : kinds) filter += (filter.empty() ? "" : "\n") + patterns(k) + "|" + k.name;
        std::vector<std::string> out = {kdialog, "--title", title, "--getopenfilename", ".", filter};
        if (several) out.insert(out.begin() + 1, {"--multiple", "--separate-output"});
        return out;
    }
    if (const std::string zenity = find_program("zenity"); !zenity.empty()) {
        std::vector<std::string> out = {zenity, "--file-selection", "--title=" + title};
        if (folder) out.push_back("--directory");
        if (several) out.insert(out.end(), {"--multiple", "--separator=\n"});
        for (const FileKind& k : kinds) out.push_back("--file-filter=" + k.name + " | " + patterns(k));
        return out;
    }
    return {};
}

std::vector<std::filesystem::path> picked(const std::string& output) {
    std::vector<std::filesystem::path> out;
    std::string one;
    const char end = output.find('\0') != std::string::npos ? '\0' : '\n';
    for (const char c : output + end) {
        if (c != end) one += c;
        else {
            if (!one.empty()) out.push_back(fs::from_text(one));
            one.clear();
        }
    }
    return out;
}

std::vector<std::string> notify_command(const notify::Message& message, bool actions) {
    if (const std::string program = find_program("notify-send"); !program.empty()) {
        std::vector<std::string> out = {program, "--app-name=CodeBreaker"};
        if (actions) {
            if (message.open_folder) out.insert(out.end(), {"-A", "open=Open folder"});
            out.insert(out.end(), {"-A", "show=Show", "-A", "default=Show"});
        }
        out.insert(out.end(), {"--", message.title, message.body});
        return out;
    }
    const std::string bus = find_program("gdbus");
    if (bus.empty()) return {};
    return {bus, "call", "--session", "--timeout", "3", "--dest", "org.freedesktop.Notifications", "--object-path", "/org/freedesktop/Notifications", "--method",
            "org.freedesktop.Notifications.Notify", "CodeBreaker", "0", "''", gvariant(message.title), gvariant(message.body), "[]", "{}", "-1"};
}

void show_progress(TaskbarState state, int percent) {
    static const std::string bus = find_program("gdbus");
    static std::string last;
    if (bus.empty()) return;
    const bool shown = state == TaskbarState::Indeterminate || state == TaskbarState::Normal;
    std::string what = std::format("{{'progress': <{:.2f}>, 'progress-visible': <{}>, 'urgent': <{}>}}", shown ? std::clamp(percent, 0, 100) / 100.0 : 0.0, shown, state == TaskbarState::Error);
    if (what == last || (last.empty() && !shown)) return;
    start_detached({bus, "emit", "--session", "--object-path", "/com/canonical/unity/launcherentry/1", "--signal", "com.canonical.Unity.LauncherEntry.Update",
                    "'application://codebreaker.desktop'", what});
    last = std::move(what);
}

std::string to_uri(const std::filesystem::path& path) {
    std::string out = "file://";
    for (const char c : std::filesystem::absolute(path).string()) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x80 && (std::isalnum(byte) != 0 || std::string_view("/-_.~").find(c) != std::string_view::npos)) out += c;
        else out += std::format("%{:02X}", byte);
    }
    return out;
}

std::vector<std::filesystem::path> from_uri_list(const std::string& list) {
    std::vector<std::filesystem::path> out;
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : -1; };
    for (const std::string_view piece : text::split(list, '\n')) {
        std::string line(piece);
        while (!line.empty() && (line.back() == '\r' || line.back() == '\0')) line.pop_back();
        if (!line.starts_with("file://")) continue;
        const std::size_t root = line.find('/', 7);   // (after the computer's name, which is usually none)
        if (root == std::string::npos) continue;
        std::string path;
        for (std::size_t i = root; i < line.size(); ++i) {
            if (line[i] == '%' && i + 2 < line.size() && digit(line[i + 1]) >= 0 && digit(line[i + 2]) >= 0) {
                path += static_cast<char>(digit(line[i + 1]) * 16 + digit(line[i + 2]));
                i += 2;
            } else path += line[i];
        }
        out.push_back(fs::from_text(path));
    }
    return out;
}

}  // namespace desktop

// ---- what the shared window asks

namespace {

// A colour nearer to white or to black.
std::uint32_t toward(std::uint32_t color, int target, float part) {
    std::uint32_t out = 0;
    for (const int shift : {16, 8, 0}) {
        const float v = static_cast<float>(color >> shift & 0xFF);
        out |= static_cast<std::uint32_t>(v + (static_cast<float>(target) - v) * part + 0.5f) << shift;
    }
    return out;
}

// ---- the picker, in a process of its own: GTK's

struct List {   // GSList
    char* data;
    List* next;
};

struct Gtk {
    void* library = ::dlopen("libgtk-3.so.0", RTLD_NOW | RTLD_GLOBAL);
    template <class Function>
    Function* find(const char* name) const {
        return library == nullptr ? nullptr : reinterpret_cast<Function*>(::dlsym(library, name));
    }
};

int pick_here(const std::string& what, const std::string& title, std::span<const std::string> kinds) {
    const Gtk gtk;
    const auto init = gtk.find<int(int*, char***)>("gtk_init_check");
    const auto make = gtk.find<void*(const char*, void*, int, const char*, const char*)>("gtk_file_chooser_native_new");
    const auto several = gtk.find<void(void*, int)>("gtk_file_chooser_set_select_multiple");
    const auto ask = gtk.find<int(void*)>("gtk_native_dialog_run");
    const auto names = gtk.find<List*(void*)>("gtk_file_chooser_get_filenames");
    const auto new_filter = gtk.find<void*()>("gtk_file_filter_new");
    const auto name_filter = gtk.find<void(void*, const char*)>("gtk_file_filter_set_name");
    const auto add_pattern = gtk.find<void(void*, const char*)>("gtk_file_filter_add_pattern");
    const auto add_filter = gtk.find<void(void*, void*)>("gtk_file_chooser_add_filter");
    if (!init || !make || !several || !ask || !names || !new_filter || !name_filter || !add_pattern || !add_filter || init(nullptr, nullptr) == 0) return kExitUsage;
    constexpr int kOpen = 0, kSelectFolder = 2, kAccepted = -3;   // GTK_FILE_CHOOSER_ACTION_..., GTK_RESPONSE_ACCEPT
    void* dialog = make(title.c_str(), nullptr, what == "folder" ? kSelectFolder : kOpen, nullptr, nullptr);
    several(dialog, what == "files" ? 1 : 0);
    for (const std::string& kind : kinds) {   // "Disc images|.iso .img"
        const std::size_t bar = kind.find('|');
        void* filter = new_filter();
        name_filter(filter, kind.substr(0, bar).c_str());
        bool any = false;
        const std::string endings = bar == std::string::npos ? std::string() : kind.substr(bar + 1);
        for (const std::string_view ending : text::split_ws(endings)) {
            std::string pattern = "*";   // (either case: *.[eE][xX][eE])
            for (const char c : ending) {
                if (std::isalpha(static_cast<unsigned char>(c)) == 0) pattern += c;
                else pattern += std::string("[") + static_cast<char>(std::tolower(c)) + static_cast<char>(std::toupper(c)) + "]";
            }
            add_pattern(filter, pattern.c_str());
            any = true;
        }
        if (!any) add_pattern(filter, "*");
        add_filter(dialog, filter);
    }
    if (ask(dialog) != kAccepted) return kExitFailed;
    std::string out;
    for (const List* l = names(dialog); l != nullptr; l = l->next) out += std::string(l->data) + '\0';
    out_text(out);
    return kExitOk;
}

}  // namespace

bool system_animations() { return desktop::look().animations; }
bool system_dark() { return desktop::look().dark; }
// (as Windows does it: a little darker than the colour chosen on light, clearly lighter on dark)
std::uint32_t system_accent(bool dark) {
    const std::uint32_t accent = desktop::look().accent;
    return accent == 0 ? 0 : dark ? toward(accent, 255, 0.45f) : toward(accent, 0, 0.15f);
}

std::optional<int> system_command(std::span<const std::string> args) {
    if (args.size() < 3 || args[0] != "--pick") return std::nullopt;
    return pick_here(args[1], args[2], args.subspan(3));
}

void end_process(int code) {
    std::fflush(nullptr);
    std::_Exit(code);
}

bool start_window_process(const WindowStart& start) {
    std::error_code ec;
    const std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec) return false;
    std::string program = exe.string();
    if (constexpr std::string_view gone = " (deleted)"; program.ends_with(gone)) program.resize(program.size() - gone.size());   // (an update put a new file in its place)
    std::vector<std::string> argv = {program, "app", "--in-process"};
    if (start.updated) argv.push_back("--updated");
    if (!start.board.empty()) argv.insert(argv.end(), {"--board", start.board});
    if (!start.file.empty()) argv.push_back(start.file);
    return desktop::start_detached(argv);
}

}  // namespace cb::app::window

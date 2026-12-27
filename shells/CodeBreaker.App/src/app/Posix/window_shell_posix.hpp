// app/Posix/window_shell_posix.hpp -- the parts of the CodeBreaker window that talk to the desktop on Linux: the programs that show a file, pick
// one and notify, and what the person has set (dark, the accent colour, animations).
//
// A desktop's own programs are used (xdg-open, notify-send, gsettings, gdbus); one that is not installed is done without.
#pragma once

#include <sys/types.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "app/notify.hpp"
#include "app/window/host.hpp"

namespace cb::app::window::desktop {

// The program's path, or "" when the computer has none of that name.
std::string find_program(const std::string& name);

// A program of ours whose output is read from `output` (closed at its end, when `wait_for` gives its exit code). It ends when this process does.
struct Child {
    pid_t pid = -1;
    int output = -1;
    explicit operator bool() const { return pid > 0; }
};
Child start_child(const std::vector<std::string>& argv);
int wait_for(const Child& child);
void stop(const Child& child);
// A program that goes on without us.
bool start_detached(const std::vector<std::string>& argv);

struct Look {
    bool dark = false, animations = true;
    std::uint32_t accent = 0;   // 0xRRGGBB; 0: the design's own blue
};
const Look& look();   // what is set, read once
void read_look();     // again
// What to run to be told that it changed (each change is some output); empty: this desktop has no such program.
std::vector<std::string> look_watcher();

void open(const std::string& what);
// Opens the file's folder with the file chosen; the command, whose failure means the folder alone is to be opened.
std::vector<std::string> show_command(const std::filesystem::path& file);
// The command that asks for files (or a folder): the paths come out, each ended by a zero byte or a line's end. Empty: nothing here can ask.
std::vector<std::string> pick_command(const std::string& title, const std::vector<FileKind>& kinds, bool several, bool folder);
std::vector<std::filesystem::path> picked(const std::string& output);
// The notification; with actions, "open" or "show" comes out when it is clicked. Empty: nothing here can show one.
std::vector<std::string> notify_command(const notify::Message& message, bool actions);
// The progress bar on the program's button in docks that have one.
void show_progress(TaskbarState state, int percent);

// "file:///home/a%20b" <-> "/home/a b"
std::string to_uri(const std::filesystem::path& path);
std::vector<std::filesystem::path> from_uri_list(const std::string& list);

}  // namespace cb::app::window::desktop

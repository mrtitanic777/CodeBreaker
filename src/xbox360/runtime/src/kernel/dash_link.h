#pragma once

// The link to Native Dashboard's XAM: a console runs one title at a time under the system (XAM, the kernel); the title
// is a program of its own (default.xex) and the system's services are XAM's. Native Dashboard is that system for a
// title it starts, in one of two ways:
//   - the title as its own program (<title>.exe, started with NATIVE_DASH_PIPE): the dashboard's functions over that
//     named pipe (Native versions/17559/games.cpp TitleLink), one connection a calling thread;
//   - the title as a module of the dashboard's process (<title>.title.dll, logging::InHostProcess): its exports.
// Proc(name) gives the function of that name either way (the pipe's stand-in with the export's own signature), or
// nullptr when the title runs on its own. kernel/dash_xnet.cpp, dash_live.cpp and xam_stats.cpp take theirs here.

namespace kernel::dashlink
{
    // Native Dashboard started this title and its XAM answers (one console).
    bool Available();
    // The dashboard's function `name` (NativeDash*), or nullptr.
    void* Proc(const char* name);
}

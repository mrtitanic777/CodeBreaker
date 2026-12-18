// formats/capture/capture.hpp -- capture the decrypted image of a running Windows program (image_to_pe.hpp reconstructs it).
//
//     CaptureOptions o; o.program = "game.exe"; o.wait_ms = 20000;
//     CaptureResult c = capture::capture(o);       // launches, waits for the code to decrypt and settle, reads it back
//     Reconstructed r = image_to_pe::reconstruct(c.image);
//
// Launch (or --pid attach) runs on Windows only; a non-Windows build throws UnsupportedError. The capture launches the
// program inside a KILL_ON_JOB_CLOSE job (as app/memcap does) so it cannot outlive the tool, lets it run until the main
// module's code stops changing, then reads the module's committed pages back out at their RVAs.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "formats/capture/image_to_pe.hpp"

namespace cb::formats::capture {

struct CaptureOptions {
    std::filesystem::path program;          // the program to launch; empty when attaching by pid
    std::vector<std::string> args;          // arguments passed to the launched program
    std::optional<std::uint32_t> pid;       // attach to a process already running, instead of launching
    unsigned wait_ms = 20000;               // longest to wait for the image to decrypt and settle
    unsigned settle_polls = 4;              // consecutive unchanged polls that count as settled
    unsigned poll_ms = 250;                 // gap between polls
};

struct CaptureResult {
    CapturedImage image;      // the module read back, in virtual layout
    bool settled = false;     // the watched code bytes stopped changing before the wait ran out
    bool exited = false;      // the program ended on its own before settling (a failed disc/driver check, or a crash)
    bool changed = false;     // they differed from the on-disk bytes (the image was decrypted/unpacked in memory)
    bool known_disk = false;  // whether the on-disk bytes were available to compare (false when attaching by pid)
    std::string note;         // a plain account of what happened (timed out, never changed, settled)
};

// Capture the running image per `o`. UnsupportedError on a non-Windows build. IoError when the program cannot be launched or
// the process cannot be opened; FormatError when the mapped image has no readable PE header.
CaptureResult capture(const CaptureOptions& o);

}  // namespace cb::formats::capture

// app/update.hpp -- a newer CodeBreaker: whether there is one, what is new in it, and putting it in place of this one.
//
//     const update::Installation here = update::this_installation();
//     if (const auto release = update::look(here, kVersion)) {            // asks GitHub for the newest release; throws when it cannot
//         ... show release->version and release->notes, and ask ...
//         update::install(here, *release, [](const update::Report& r) { return true; });   // false stops it
//     }
//
// What is downloaded must have the size and the SHA-256 GitHub states for it. It is unpacked beside the installation first; then each file that differs
// is moved out of the way and the new one moved in (Windows lets the files of a running program be moved), so no helper program is needed and nothing is
// overwritten in place. When any step fails, every file goes back; when the computer stops in the middle, tidy() does that at the next start.
//
// A CodeBreaker that is one file has it simpler: the new program is downloaded beside it, started once to see that it runs here, and the two change
// places. The old one is deleted at the next start.
//
// Only files that come with CodeBreaker are touched: settings.json, the work folder, converted projects and keys stay. `installed-files.txt` in a package
// lists its files with their SHA-256, so an update knows which ones went away, and which ones the person changed: those are kept in a folder of their own.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"

namespace cb::app::update {

// Why an update cannot be made, in words for the person.
class UpdateError : public Error {
public:
    using Error::Error;
    CB_ERROR_BOILERPLATE(UpdateError)
};
// The person stopped it.
class UpdateStopped : public UpdateError {
public:
    using UpdateError::UpdateError;
    CB_ERROR_BOILERPLATE(UpdateStopped)
};

enum class Layout {
    One,        // CodeBreaker.exe, which is all of it (core/parts.hpp)
    Package,    // CodeBreaker-X-win64.zip, up to 4.0.1: the program in bin\ of the folder that holds config\.
    Usb,        // CodeBreaker-X.zip: the starter, and all of it in CodeBreaker\ beside it (from a USB stick too)
    Linux,      // CodeBreaker-X-linux-x64.zip: laid out as Package
    Checkout    // built from source, or on a system there is no download for: told of a release, never updated
};

struct Installation {
    std::filesystem::path top;     // the folder a package's files are placed in
    std::filesystem::path root;    // the folder with config\ and docs\ (Usb: top\CodeBreaker; One: where its settings are)
    Layout layout = Layout::Checkout;
    std::filesystem::path program;  // One: the program
};
Installation installation_at(const std::filesystem::path& root, const std::filesystem::path& program);
Installation this_installation();

struct Release {
    std::string version;               // "4.1.0"
    std::string page;                  // its page on GitHub
    std::vector<std::string> notes;    // what is new, a line each, without Markdown
    std::string url;                   // the package for this installation; empty: it has none
    std::uint64_t size = 0;
    std::string sha256;                // lowercase hex
};

// Whether version `a` is newer than `b` ("4.10.0" is newer than "4.9.2"; a "v" in front is no part of it). False when either is no version.
bool newer(std::string_view a, std::string_view b);
// The "What's new" part of a release's page as plain lines: a table's row is "name: text", a list's item its text; the parts folded away are left out.
std::vector<std::string> plain_notes(std::string_view markdown);
// The name a release has the one file under, for this system: CodeBreaker.exe, CodeBreaker-32-bit.exe, CodeBreaker-linux-x64. Always the same, so that
// .../releases/latest/download/<name> is the newest.
std::string program_name();
// The release GitHub's answer (the JSON of releases/latest) describes. UpdateError when it is not one.
Release read_release(std::string_view answer, Layout layout);

// The newest release when it is newer than `current`; nullopt when this is the newest. UpdateError when GitHub cannot be asked.
std::optional<Release> look(const Installation& here, std::string_view current);

enum class Stage { Downloading, Unpacking, Installing };
struct Report {
    Stage stage = Stage::Downloading;
    std::uint64_t done = 0, total = 0;   // bytes, then files
};
using Progress = std::function<bool(const Report&)>;   // false: stop (until files are being moved, nothing has changed)

struct Installed {
    std::size_t files = 0;                             // how many were replaced or added
    std::optional<std::filesystem::path> kept;         // the folder with the person's changed copies of CodeBreaker's files
};
// Download the release's package and put it in place. UpdateError when it cannot be; the installation is then as it was.
Installed install(const Installation& here, const Release& release, const Progress& progress = {});
// The second half: the package `zip` put in place.
Installed install_package(const Installation& here, const std::filesystem::path& zip, std::string_view version, const Progress& progress = {});

// The same for a CodeBreaker that is one file, with the new program `fresh` (moved into its place). It is not started first: install() does that.
Installed install_program(const Installation& here, const std::filesystem::path& fresh);

// Finish what an earlier update left: the replaced files are deleted, or put back when it never got to its end. Quiet, and quick when there is nothing.
void tidy(const Installation& here);

// Write installed-files.txt for the package unpacked in `top`. -> how many files it lists.
std::size_t write_list(const std::filesystem::path& top);

// Write the license files in `folder` (and the folders in it) as one text, each under its name. -> how many there are.
std::size_t write_licenses(const std::filesystem::path& folder, const std::filesystem::path& out);

// ---- what the window remembers (per user, beside the theme)

bool looks_by_itself();                  // "Tell me about new versions": on until it is turned off
void remember_looks_by_itself(bool on);
std::string skipped_version();           // the version the person does not want to hear of again
void remember_skipped(const std::string& version);
// Whether the window should ask GitHub now: it may, this is an installation, and it has not asked for most of a day. remember_looked() notes that it has.
bool time_to_look(const Installation& here);
void remember_looked();

// `codebreaker update`.
int command(std::span<const std::string> args);

}  // namespace cb::app::update

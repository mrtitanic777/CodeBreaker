// files/volumes.cpp -- the volumes of a file through the kernel, and writing their files out.
#include <algorithm>
#include <format>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "files/files.hpp"
#include "files/kernel.hpp"
#include "formats/media.hpp"

namespace cb::files {

struct Volume::State {
    Handle handle;
    std::string file, kind, label, where, driver;
    std::vector<Entry> entries;
};

Volume::Volume(std::unique_ptr<State> state) : state_(std::move(state)) {}
Volume::Volume(Volume&&) noexcept = default;
Volume& Volume::operator=(Volume&&) noexcept = default;
Volume::~Volume() = default;

const std::string& Volume::kind() const { return state_->kind; }
const std::string& Volume::label() const { return state_->label; }
const std::string& Volume::where() const { return state_->where; }
const std::string& Volume::driver() const { return state_->driver; }
const std::vector<Entry>& Volume::files() const { return state_->entries; }

Bytes Volume::read(const Entry& entry) const {
    if (entry.is_dir) return {};
    Bytes out(static_cast<std::size_t>(entry.size));
    std::size_t have = 0;
    while (have < out.size()) {
        std::size_t got = 0;
        const CbStatus status =
            state_->handle.kernel().ReadEntry(state_->handle.get(), entry.index, have, out.data() + have, out.size() - have, &got);
        if (CB_FAILED(status))
            throw IoError(entry.path, 0, std::format("{} could not read it from {}: it is damaged, or stored in a way that driver does not read", state_->driver, state_->file));
        if (got == 0) break;   // (shorter than its entry says)
        have += got;
    }
    out.resize(have);
    return out;
}

std::vector<Volume> volumes(const std::filesystem::path& file) {
    const std::string text = fs::to_text(file);
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) throw NotFoundError(text, 2, "no such file");
    const Kernel* kernel = Kernel::get();
    if (kernel == nullptr) throw NotFoundError("CodeBreaker.dll", 2, "the kernel is not beside this program, so images and archives cannot be opened");
    std::vector<Volume> out;
    for (std::uint32_t index = 0;; ++index) {
        CbHandle opened = CB_INVALID_HANDLE;
        const CbStatus status = kernel->OpenVolume(text.c_str(), index, CB_OBJECT_UNIQUE_NAME, &opened);
        if (status == CB_STATUS_NO_MORE_ENTRIES) return out;
        if (CB_FAILED(status)) throw FormatError(text, 0, index == 0 ? "no format driver reads it as a disc, a disk image or an archive" : std::format("its volume {} is damaged", index + 1));
        auto state = std::make_unique<Volume::State>(Volume::State{Handle(*kernel, opened), text, {}, {}, {}, kernel->driver_of(opened), {}});
        CbVolumeInfo info{};
        info.size = sizeof info;
        if (CB_FAILED(kernel->QueryVolume(opened, &info))) throw FormatError(text, 0, std::format("{} does not say what is in it", state->driver));
        state->kind = info.kind;
        state->label = info.label;
        state->where = info.where;
        state->entries.reserve(info.entryCount);
        for (std::uint32_t i = 0;; ++i) {
            CbEntryInfo entry{};
            entry.size = sizeof entry;
            const CbStatus listed = kernel->EnumerateEntries(opened, i, &entry);
            if (listed == CB_STATUS_NO_MORE_ENTRIES) break;
            if (listed == CB_STATUS_BUFFER_TOO_SMALL) continue;   // (a path longer than the interface carries)
            if (CB_FAILED(listed)) throw FormatError(text, i, "its list of files is damaged");
            state->entries.push_back({entry.path, entry.fileSize, (entry.flags & CB_ENTRY_DIRECTORY) != 0, entry.when, i});
        }
        out.push_back(Volume(std::move(state)));
    }
}

std::size_t extract(const std::filesystem::path& file, const std::filesystem::path& folder, std::span<const std::string> names) {
    std::size_t written = 0, index = 0;
    for (const Volume& volume : volumes(file)) {
        const std::filesystem::path base = index == 0 ? folder : folder / std::format("volume{}", index + 1);
        ++index;
        for (const Entry& entry : volume.files()) {
            if (entry.is_dir) continue;
            const std::string_view last = std::string_view(entry.path).substr(entry.path.rfind('/') == std::string::npos ? 0 : entry.path.rfind('/') + 1);
            if (!names.empty() && std::ranges::none_of(names, [&](const std::string& w) { return formats::media::wildcard_match(w, entry.path) || formats::media::wildcard_match(w, last); }))
                continue;
            const std::filesystem::path target = base / formats::media::safe_relative_path(entry.path);
            fs::make_dirs(target.parent_path());
            fs::write_file(target, volume.read(entry));
            ++written;
        }
    }
    return written;
}

}  // namespace cb::files

// engine/lane_kit_shared.hpp -- what the machine lanes (machine_*.cpp, lane_kit_machines.cpp) each used to carry a copy of: how a run's RAM is seeded, how a
// starting state is read, the loaded-program cache, the log cap and the detectors' view of a file. One version each, here.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"
#include "formats/detect.hpp"
#include "formats/read.hpp"
#include "source/console_writer.hpp"
#include "verify/lanes/image_lane.hpp"

namespace cb::engine::lane_kit {

// How RAM is filled from a seed (0: left as it is): small numbers on odd seeds, as counters and indexes hold.
inline std::uint8_t fill_byte(std::uint64_t i, std::int64_t seed) {
    return static_cast<std::uint8_t>(((i * 7 + static_cast<std::uint64_t>(seed) * 13) ^ (i >> 3)) & (seed % 2 != 0 ? 0x0F : 0xFF));
}

// What a state says of `key` (a register, "fill"): 0 when it says nothing.
inline std::int64_t at(const verify::lanes::State& s, const std::string& key) {
    const auto it = s.find(key);
    return it == s.end() ? 0 : it->second;
}

// ---- the log cap ----------------------------------------------------------------------------------------------------------------------

// A run's log of what it did (its hardware accesses, its BIOS calls, the memory it changed) keeps at most verify::lanes::kLogCap lines. Past that the log
// does not stop silently: its next line is `marker` (kCallsCappedLine for accesses and calls, kWritesCappedLine for memory changes) and nothing after it,
// so a lane's verdict says it compared only the lines kept (ImageLane::judge_function: weak). A run that did exactly kLogCap things is not capped.
//
// Adds `line`; false when it did not fit (the log is full, ended with the marker).
inline bool add_line(std::vector<std::string>& log, std::string line, std::string_view marker = verify::lanes::kCallsCappedLine) {
    if (log.size() > verify::lanes::kLogCap) return false;
    if (log.size() == verify::lanes::kLogCap) {
        log.emplace_back(marker);
        return false;
    }
    log.push_back(std::move(line));
    return true;
}
// The same for a list of memory changes.
inline bool add_change(std::vector<std::string>& log, std::string line) { return add_line(log, std::move(line), verify::lanes::kWritesCappedLine); }
// True until the log has been ended with its marker: a loop that finds the lines can stop when this is false (and so does not format what would be dropped).
inline bool has_room(const std::vector<std::string>& log) { return log.size() <= verify::lanes::kLogCap; }

// The first place at or after `from` where the two memories (of one size) differ; their size when there is none. A run changes a few bytes of megabytes:
// equal stretches are compared a block at a time.
inline std::size_t next_change(ByteView before, ByteView after, std::size_t from) {
    constexpr std::size_t kBlock = 4096;
    const std::size_t size = before.size();
    while (from < size) {
        const std::size_t n = std::min(kBlock, size - from);
        if (std::memcmp(before.data() + from, after.data() + from, n) != 0)
            return static_cast<std::size_t>(std::mismatch(before.begin() + static_cast<std::ptrdiff_t>(from), before.end(), after.begin() + static_cast<std::ptrdiff_t>(from)).first - before.begin());
        from += n;
    }
    return size;
}
// Adds a line to `changed` for every byte a run changed, in order, while there is room; `line(i, value)` writes the one of byte `i`.
template <class Line>
void add_changes(std::vector<std::string>& changed, ByteView before, ByteView after, Line line) {
    if (after.size() < before.size()) before = before.first(after.size());
    for (std::size_t i = next_change(before, after, 0); i < before.size() && has_room(changed); i = next_change(before, after, i + 1)) add_change(changed, line(i, after[i]));
}

// ---- a line of a run's hardware-access log, and the platform's writer ---------------------------------------------------------------------

// "<kind> <where> <value>" with where and value in hex: the line a run's log keeps for one device access (kind is "r"/"w", or the emulator's own word).
inline std::string io_line(std::string_view kind, std::uint64_t where, std::uint64_t value) { return std::format("{} {:x} {:x}", kind, where, value); }
// The same for an access that is a read or a write.
inline std::string rw_line(bool read, std::uint64_t where, std::uint64_t value) { return io_line(read ? "r" : "w", where, value); }

// A lane's Written (what a platform's writer produced) from the image writer's.
inline verify::lanes::Written written_from(const source::image_writer::Written& w) {
    verify::lanes::Written r;
    r.source = w.source;
    r.functions = w.functions;
    r.linked = w.linked;
    r.notes = w.notes;
    r.same = w.same;
    if (w.built) r.built = *w.built;
    return r;
}
// The module written back as `console`'s source and built, by this program's writers (engine/lane_kit.hpp: install_lane_makers); a UsageError in a
// program that only judges.
source::image_writer::Written console_written(std::string_view console, const std::filesystem::path& module, const std::filesystem::path& out);

// The writer of a lane (ImageLaneSpec::writer) for the platform `console` of console_writer: the module written back as that console's source and built.
inline std::function<verify::lanes::Written(const std::filesystem::path&, const std::filesystem::path&)> console_writer_for(std::string console) {
    return [console = std::move(console)](const std::filesystem::path& module, const std::filesystem::path& out) {
        return written_from(console_written(console, module, out));
    };
}

// ---- the cache of loaded programs -----------------------------------------------------------------------------------------------------

// Programs read once and shared by every function and state a lane runs (a rebuilt program is a new file; the lane runs each function many times), keyed by
// the file's path (and its size and time, as the lane makes the key or the stamp). It holds at most `capacity` programs: when a new one is stored past that,
// the first key goes, so a long sweep over many modules does not keep every program it ever loaded. A program that was dropped is read again when asked for,
// and reads the same: the bound changes what is kept, not what a lane answers. Loading is the caller's, outside the lock (two threads may each load one).
template <class V>
class LoadCache {
public:
    explicit LoadCache(std::size_t capacity) : capacity_(capacity) {}

    // The program stored for `key` under `stamp` (a file's size and time when the key is only its path), or null.
    std::shared_ptr<const V> find(const std::string& key, const std::string& stamp = {}) const {
        const std::lock_guard guard(lock_);
        const auto it = entries_.find(key);
        return it != entries_.end() && it->second.stamp == stamp ? it->second.value : nullptr;
    }
    void put(const std::string& key, std::shared_ptr<const V> value, const std::string& stamp = {}) {
        const std::lock_guard guard(lock_);
        if (entries_.size() >= capacity_ && !entries_.contains(key)) entries_.erase(entries_.begin());
        entries_[key] = Entry{stamp, std::move(value)};
    }
    std::size_t size() const {
        const std::lock_guard guard(lock_);
        return entries_.size();
    }

private:
    struct Entry {
        std::string stamp;
        std::shared_ptr<const V> value;
    };
    std::size_t capacity_;
    mutable std::mutex lock_;
    std::map<std::string, Entry> entries_;
};

// ---- detection ------------------------------------------------------------------------------------------------------------------------

// What every detector of a lane (formats/detect.hpp) starts from in its DetectInput: the whole file, its head, the first four bytes of the head, its size, its
// name. A detector takes what it needs: `const auto [file, head, h4, size, name] = lane_kit::detect_parts(in);`.
struct DetectParts {
    ByteView file;
    ByteView head;
    ByteView h4;
    std::uint64_t size;
    std::string_view name;
};
inline DetectParts detect_parts(const formats::detect::DetectInput& in) { return {in.file, in.head, formats::clamped(in.head, 0, 4), in.size, in.name}; }

}  // namespace cb::engine::lane_kit

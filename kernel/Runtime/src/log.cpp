#include "core/log.hpp"

#include <atomic>
#include <chrono>
#include <format>
#include <mutex>

#include "core/env.hpp"
#include "core/file_lock.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"

namespace cb {

namespace {

// The buffered stdout. A function-local static: constructed on first use, flushed when the program exits.
class StdoutSink {
public:
    void write(std::string_view text) {
        std::lock_guard lock(mutex_);
        buffer_.append(text);
        // (the stream is asked each time: a test, or a parent, may have redirected stdout)
        if (buffer_.size() >= kLimit || sys::is_terminal(sys::Stream::Out)) flush_locked();
    }
    void flush() {
        std::lock_guard lock(mutex_);
        flush_locked();
    }
    ~StdoutSink() { flush(); }

private:
    static constexpr std::size_t kLimit = 1 << 16;
    void flush_locked() {
        if (buffer_.empty()) return;
        sys::write_stream(sys::Stream::Out, buffer_);
        buffer_.clear();
    }
    std::mutex mutex_;
    std::string buffer_;
};

StdoutSink& stdout_sink() {
    static StdoutSink sink;
    return sink;
}

}  // namespace

void out_text(std::string_view text) { stdout_sink().write(text); }
void flush_out() { stdout_sink().flush(); }

void err_text(std::string_view text) {
    // Order with stdout: whatever is buffered for stdout was written before this message.
    flush_out();
    sys::write_stream(sys::Stream::Err, text);
}

}  // namespace cb

namespace cb::log {

namespace {

struct State {
    std::atomic<Level> level{Level::Warn};
    std::atomic<bool> timestamps{false};
    std::mutex mutex;   // guards the file and the ordering of lines
    std::filesystem::path file;
    std::uint64_t max_bytes = 0;
};

State& state() {
    static State s;
    return s;
}

const char* label(Level l) {
    switch (l) {
        case Level::Error: return "error";
        case Level::Warn: return "warn";
        case Level::Info: return "info";
        case Level::Debug: return "debug";
    }
    return "?";
}

std::string timestamp() {
    const sys::LocalTime t = sys::local_time();
    return std::format("{:02}:{:02}:{:02}.{:03} ", t.hour, t.minute, t.second, t.millisecond);
}

bool is_full(const std::filesystem::path& file, std::size_t more, std::uint64_t max_bytes) {
    std::error_code ec;
    const std::uint64_t size = std::filesystem::file_size(file, ec);
    return !ec && size > 0 && size + more > max_bytes;
}

// The time of a line in the file, and the process that wrote it (several may share the file).
std::string file_stamp() {
    const sys::LocalTime t = sys::local_time();
    return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02} {} [{}] ", t.year, t.month, t.day, t.hour % 12 == 0 ? 12 : t.hour % 12, t.minute, t.second,
                       t.hour < 12 ? "AM" : "PM", fs::process_id());
}

// One line into the file; the caller holds the mutex. A log that cannot be written must not take the program down.
void to_file(const State& s, std::string_view message) {
    if (s.file.empty()) return;
    try {
        std::string line = file_stamp();
        for (const char c : text::trim(message)) {   // (a message of several lines: the ones after the first are set in)
            if (c == '\r') continue;
            line.push_back(c);
            if (c == '\n') line += "    ";
        }
        line.push_back('\n');
        if (s.max_bytes != 0 && is_full(s.file, line.size(), s.max_bytes)) {
            std::filesystem::path lock_file = s.file;
            lock_file += ".lock";
            // One process moves it, and looks again first: another may have just done so. One that cannot now writes on, and the next line tries again.
            if (const auto lock = file_lock::try_acquire(lock_file); lock && is_full(s.file, line.size(), s.max_bytes)) {
                std::error_code ec;
                std::filesystem::rename(s.file, old_file(s.file), ec);
            }
        }
        fs::append_file(s.file, as_bytes(line));
    } catch (const std::exception&) {
    }
}

}  // namespace

Level level() { return state().level.load(); }
void set_level(Level l) { state().level.store(l); }
void set_timestamps(bool on) { state().timestamps.store(on); }

bool set_level_by_name(std::string_view name) {
    const std::string n = text::lower(text::trim(name));
    if (n == "error") set_level(Level::Error);
    else if (n == "warn" || n == "warning") set_level(Level::Warn);
    else if (n == "info") set_level(Level::Info);
    else if (n == "debug") set_level(Level::Debug);
    else return false;
    return true;
}

void init_from_env() {
    if (auto v = env::get("CB_LOG")) (void)set_level_by_name(*v);
    if (env::is_set("CB_LOG_TIME")) set_timestamps(env::flag("CB_LOG_TIME"));
}

void set_file(const std::filesystem::path& p, std::uint64_t max_bytes) {
    std::lock_guard lock(state().mutex);
    state().file = p;
    state().max_bytes = max_bytes;
}

std::filesystem::path file() {
    std::lock_guard lock(state().mutex);
    return state().file;
}

std::filesystem::path old_file(const std::filesystem::path& p) {
    std::filesystem::path old = p;
    old.replace_filename(p.stem());
    old += ".old";
    old += p.extension();
    return old;
}

void record(std::string_view message) {
    std::lock_guard lock(state().mutex);
    to_file(state(), message);
}

bool enabled(Level l) { return static_cast<int>(l) <= static_cast<int>(level()); }

void write(Level l, std::string_view message) {
    const bool shown = enabled(l);
    if (!shown && l > Level::Warn) return;
    const std::string line = std::format("{}: {}", label(l), message);
    std::lock_guard lock(state().mutex);
    if (shown) err_text((state().timestamps.load() ? timestamp() : std::string()) + line + "\n");
    to_file(state(), line);
}

}  // namespace cb::log

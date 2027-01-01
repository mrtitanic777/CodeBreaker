// java/decompiler/decompiler.cpp -- see decompiler.hpp. Ported from Fernflower (de.fernflower.main.decompiler: BaseDecompiler, ConsoleDecompiler,
// PrintStreamLogger; main.extern.IFernflowerLogger), Copyright 2000-2015 JetBrains s.r.o., Apache License 2.0 (see NOTICE in this folder).
// cb-unity: alone (file-local helpers share names with the other decompiler sources)
#include "java/decompiler/decompiler.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <utility>

#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/sys.hpp"
#include "formats/zip.hpp"
#include "java/decompiler/classes.hpp"
#include "java/decompiler/context.hpp"
#include "java/decompiler/text_buffer.hpp"

namespace cb::java::decompiler {

// ---- IFernflowerLogger

std::string_view IFernflowerLogger::prefix(Severity severity) {
    switch (severity) {
        case Severity::TRACE: return "TRACE: ";
        case Severity::INFO: return "INFO:  ";
        case Severity::WARN: return "WARN:  ";
        case Severity::ERROR: return "ERROR: ";
    }
    return "";
}

std::optional<IFernflowerLogger::Severity> IFernflowerLogger::severity_of(std::string_view name) {
    std::string up(name);
    std::transform(up.begin(), up.end(), up.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (up == "TRACE") return Severity::TRACE;
    if (up == "INFO") return Severity::INFO;
    if (up == "WARN") return Severity::WARN;
    if (up == "ERROR") return Severity::ERROR;
    return std::nullopt;
}

// ---- PrintStreamLogger

void PrintStreamLogger::write_message(const std::string& message, Severity severity) {
    if (accepts(severity)) sink_(std::string(prefix(severity)) + indent_string(indent_) + message);
}

void PrintStreamLogger::write_message(const std::string& message, const std::exception& t) {
    if (accepts(Severity::ERROR)) {
        write_message(message, Severity::ERROR);
        sink_(t.what());   // (the original prints the stack trace here)
    }
}

void PrintStreamLogger::start_reading_class(const std::string& class_name) {
    if (accepts(Severity::INFO)) {
        write_message("Decompiling class " + class_name, Severity::INFO);
        ++indent_;
    }
}

void PrintStreamLogger::end_reading_class() {
    if (accepts(Severity::INFO)) {
        --indent_;
        write_message("... done", Severity::INFO);
    }
}

void PrintStreamLogger::start_class(const std::string& class_name) {
    if (accepts(Severity::INFO)) {
        write_message("Processing class " + class_name, Severity::TRACE);
        ++indent_;
    }
}

void PrintStreamLogger::end_class() {
    if (accepts(Severity::INFO)) {
        --indent_;
        write_message("... proceeded", Severity::TRACE);
    }
}

void PrintStreamLogger::start_method(const std::string& method_name) {
    if (accepts(Severity::INFO)) {
        write_message("Processing method " + method_name, Severity::TRACE);
        ++indent_;
    }
}

void PrintStreamLogger::end_method() {
    if (accepts(Severity::INFO)) {
        --indent_;
        write_message("... proceeded", Severity::TRACE);
    }
}

void PrintStreamLogger::start_write_class(const std::string& class_name) {
    if (accepts(Severity::INFO)) {
        write_message("Writing class " + class_name, Severity::TRACE);
        ++indent_;
    }
}

void PrintStreamLogger::end_write_class() {
    if (accepts(Severity::INFO)) {
        --indent_;
        write_message("... written", Severity::TRACE);
    }
}

// ---- DecompileResult

std::map<std::string, std::string> DecompileResult::java_texts() const {
    std::map<std::string, std::string> res;
    for (const OutputFile& f : files) {
        if (f.is_class) res[f.container.empty() ? f.path : f.container + "!/" + f.path] = f.content;
    }
    return res;
}

// ---- MemoryResultSaver

namespace {

std::string join_path(const std::string& path, const std::string& name) { return path.empty() ? name : path + "/" + name; }

std::string bytes_to_string(const Bytes& b) { return std::string(b.begin(), b.end()); }

}  // namespace

std::string MemoryResultSaver::archive_key(const std::string& path, const std::string& archive_name) { return join_path(path, archive_name); }

void MemoryResultSaver::save_folder(const std::string& path) {
    (void)path;   // (nothing to create in memory)
}

void MemoryResultSaver::copy_file(const std::string& source, const std::string& path, const std::string& entry_name) {
    try {
        OutputFile f;
        f.path = join_path(path, entry_name);
        f.content = bytes_to_string(fs::read_file(source));
        result_.files.push_back(std::move(f));
    } catch (const std::exception& ex) {
        DecompilerContext::get_logger().write_message("Cannot copy " + source + " to " + entry_name, ex);
    }
}

void MemoryResultSaver::save_class_file(const std::string& path, const std::string& qualified_name, const std::string& entry_name, const std::string& content,
                                        const std::vector<int>& mapping) {
    (void)mapping;
    OutputFile f;
    f.path = join_path(path, entry_name);
    f.content = content;
    f.is_class = true;
    f.qualified_name = qualified_name;
    result_.files.push_back(std::move(f));
}

void MemoryResultSaver::create_archive(const std::string& path, const std::string& archive_name, const std::optional<std::string>& manifest) {
    const std::string key = archive_key(path, archive_name);
    map_archive_entries_[key];
    result_.archives.push_back(key);
    if (manifest) {
        OutputFile f;
        f.container = key;
        f.path = "META-INF/MANIFEST.MF";
        f.content = *manifest;
        result_.files.push_back(std::move(f));
    }
}

bool MemoryResultSaver::check_entry(const std::string& entry_name, const std::string& file) {
    const bool added = map_archive_entries_[file].insert(entry_name).second;
    if (!added) {
        DecompilerContext::get_logger().write_message("Zip entry " + entry_name + " already exists in " + file, IFernflowerLogger::Severity::WARN);
    }
    return added;
}

void MemoryResultSaver::save_dir_entry(const std::string& path, const std::string& archive_name, const std::string& entry_name) {
    const std::string file = archive_key(path, archive_name);
    if (!check_entry(entry_name, file)) return;
    OutputFile f;
    f.container = file;
    f.path = entry_name;
    f.is_directory = true;
    result_.files.push_back(std::move(f));
}

void MemoryResultSaver::copy_entry(const std::string& source, const std::string& path, const std::string& archive_name, const std::string& entry) {
    const std::string file = archive_key(path, archive_name);
    if (!check_entry(entry, file)) return;

    try {
        const formats::ZipArchive src = formats::ZipArchive::open(source);
        const formats::ZipArchive::Entry* e = src.find(entry);
        if (e != nullptr) {
            OutputFile f;
            f.container = file;
            f.path = entry;
            f.content = bytes_to_string(src.read(*e));
            f.is_directory = e->is_directory();
            result_.files.push_back(std::move(f));
        }
    } catch (const std::exception& ex) {
        DecompilerContext::get_logger().write_message("Cannot copy entry " + entry + " from " + source + " to " + file, ex);
    }
}

void MemoryResultSaver::save_class_entry(const std::string& path, const std::string& archive_name, const std::string& qualified_name, const std::string& entry_name,
                                         const std::optional<std::string>& content) {
    const std::string file = archive_key(path, archive_name);
    if (!check_entry(entry_name, file)) return;

    OutputFile f;
    f.container = file;
    f.path = entry_name;
    f.content = content.value_or(std::string());
    f.is_class = !qualified_name.empty();   // a class that could not be decompiled is still an entry, empty (a directory entry has no class)
    f.qualified_name = qualified_name;
    result_.files.push_back(std::move(f));
}

void MemoryResultSaver::close_archive(const std::string& path, const std::string& archive_name) {
    map_archive_entries_.erase(archive_key(path, archive_name));
}

// ---- decompile

namespace {

// The original's recursions (statements in statements, expressions in expressions) run as deep as the code is nested, on Java frames that are smaller
// than ours: a big client jar overflows a program's usual 1 MB. The run gets a stack of its own, reserved (not committed) as it needs it.
constexpr std::size_t kRunStack = std::size_t{512} << 20;

// The files of a request read: the libraries first, then the sources (ConsoleDecompiler's order, and the original tool's): a class a library also has is
// the source's.
void add_spaces(Fernflower& fernflower, const DecompileRequest& request, const std::function<void(const std::string&)>& missing) {
    for (const std::filesystem::path& library : request.libraries) {
        if (std::filesystem::exists(library)) fernflower.add_space(library, false);
        else missing("warn: missing '" + library.string() + "', ignored");
    }
    for (const std::filesystem::path& source : request.sources) {
        if (std::filesystem::exists(source)) fernflower.add_space(source, true);
        else missing("warn: missing '" + source.string() + "', ignored");
    }
}

// Classes written on several threads at once. A class is written from its own files and what the others look like from outside, so each helper reads the
// request for itself (the class tree changes while a class is written, and is no thing to share) and takes the next class nobody has; the run's own
// thread takes them too, and saves all in their order. What is told of a class -- the log's lines, on_class_written -- is told in that order as well, one at a
// time, on whichever thread wrote it.
class Crew {
public:
    Crew(const DecompileRequest& request, std::size_t classes, std::size_t helpers) : request_(request), made_(classes) {
        for (std::size_t i = 0; i < helpers; ++i) threads_.emplace_back([this] { sys::run_with_stack(kRunStack, [this] { help(); }); });
    }
    ~Crew() {
        {
            std::lock_guard lock(mutex_);
            over_ = true;
        }
        changed_.notify_all();
        for (std::thread& t : threads_) t.join();
    }
    Crew(const Crew&) = delete;
    Crew& operator=(const Crew&) = delete;

    // The content of class `number`, asked for in order: written here when no helper has it; `lines` gets a helper's log.
    std::optional<std::string> content(std::size_t number, const std::function<std::optional<std::string>()>& write, std::vector<std::string>& lines) {
        pass(number);   // (those between are of classes with no file of their own)
        if (take(number)) {
            std::optional<std::string> text = write();
            finish(number, std::nullopt, {}, nullptr);
            return text;
        }
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return made_[number].state == State::made; });
        Made made = std::move(made_[number]);
        made_[number] = Made{State::made};
        lock.unlock();
        if (made.error) std::rethrow_exception(made.error);
        lines = std::move(made.log);
        return std::move(made.content);
    }

    // on_class_written of class `number`, once every class before it has been told of.
    void written(std::size_t number, ClassNode* root) {
        if (!request_.on_class_written) return;
        {
            std::unique_lock lock(mutex_);
            changed_.wait(lock, [&] { return over_ || turn_ == number; });
            if (over_) return;
        }
        request_.on_class_written(root);
    }

private:
    enum class State : std::uint8_t { free, taken, made };
    struct Made {
        State state = State::free;
        std::optional<std::string> content;
        std::vector<std::string> log;
        std::exception_ptr error;
    };

    bool take(std::size_t number) {
        std::lock_guard lock(mutex_);
        if (over_ || made_[number].state != State::free) return false;
        made_[number].state = State::taken;
        return true;
    }
    void finish(std::size_t number, std::optional<std::string> content, std::vector<std::string> log, std::exception_ptr error) {
        {
            std::lock_guard lock(mutex_);
            made_[number] = Made{State::made, std::move(content), std::move(log), std::move(error)};
            while (turn_ < made_.size() && made_[turn_].state == State::made) ++turn_;
        }
        changed_.notify_all();
    }
    // The classes before `number` that nobody has taken are not asked for.
    void pass(std::size_t number) {
        for (std::size_t i = passed_; i < number; ++i)
            if (take(i)) finish(i, std::nullopt, {}, nullptr);
        passed_ = number;
    }

    void help() {
        try {
            std::vector<std::string> lines;
            PrintStreamLogger logger([&lines](const std::string& line) { lines.push_back(line); });
            DecompileResult nothing;
            MemoryResultSaver saver(nothing);
            Fernflower fernflower(saver, request_.options, logger);
            add_spaces(fernflower, request_, [](const std::string&) {});
            fernflower.read_context();
            const std::vector<const StructClass*> classes = fernflower.own_classes();
            if (classes.size() != made_.size()) return;   // (the files have changed since: the run's own thread writes what is left)
            for (;;) {
                const std::size_t number = next_.fetch_add(1);
                if (number >= classes.size()) return;
                if (!take(number)) {
                    std::lock_guard lock(mutex_);
                    if (over_) return;
                    continue;
                }
                lines.clear();
                std::optional<std::string> content;
                std::exception_ptr error;
                try {
                    DecompilerContext::current().class_written = [this, number](ClassNode* root) { written(number, root); };
                    if (fernflower.get_class_entry_name(classes[number], ".class")) content = fernflower.get_class_content(classes[number]);
                } catch (...) {
                    error = std::current_exception();
                }
                finish(number, std::move(content), std::exchange(lines, {}), std::move(error));
            }
        } catch (...) {   // (a helper that could not start is one fewer)
        }
    }

    const DecompileRequest& request_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<Made> made_;
    std::size_t turn_ = 0;     // the first class not made yet
    std::size_t passed_ = 0;   // the run's own thread's
    std::atomic<std::size_t> next_ = 0;
    bool over_ = false;
    std::vector<std::thread> threads_;
};

// How many helpers a request is worth: a few classes are written sooner than its files are read again, and each helper has all of them in memory.
std::size_t helpers_for(const DecompileRequest& request, std::size_t classes) {
    if (sizeof(void*) == 4 || classes < 16 || DecompilerContext::option(pref::BYTECODE_SOURCE_MAPPING)) return 0;   // (32 bits: no room for the stacks)
    std::uintmax_t bytes = 0;
    for (const auto* list : {&request.libraries, &request.sources}) {
        for (const std::filesystem::path& p : *list) {
            std::error_code ec;
            if (std::filesystem::is_directory(p, ec)) {
                for (const auto& e : std::filesystem::recursive_directory_iterator(p, ec))
                    if (e.is_regular_file(ec)) bytes += e.file_size(ec);
            } else if (const std::uintmax_t size = std::filesystem::file_size(p, ec); !ec) {
                bytes += size;
            }
        }
    }
    constexpr std::uintmax_t kRoom = std::uintmax_t{1} << 30, kReadIs = 20;   // (a jar read is about twenty times its size)
    const std::uintmax_t fit = kRoom / std::max<std::uintmax_t>(1, bytes * kReadIs);
    const std::size_t most = static_cast<std::size_t>(std::min<std::uintmax_t>(fit, 4));   // (Minecraft, 823 files: 19 s alone, 6 s with four at 0.9 GB, 5 s with twelve at 1.7 GB)
    return std::min({most, classes / 8, static_cast<std::size_t>(std::max(0, parallel::workers() - 1))});
}

DecompileResult decompile_here(const DecompileRequest& request) {
    DecompileResult result;
    PrintStreamLogger logger([&result, &request](const std::string& line) {
        result.log.push_back(line);
        if (request.on_log) request.on_log(line);
    });
    MemoryResultSaver saver(result);

    Fernflower fernflower(saver, request.options, logger);
    DecompilerContext::current().class_written = request.on_class_written;
    std::unique_ptr<Crew> crew;   // (gone before `fernflower` is)
    try {
        add_spaces(fernflower, request, [&result](const std::string& line) { result.log.push_back(line); });
        const std::size_t classes = fernflower.own_classes().size();
        if (const std::size_t helpers = helpers_for(request, classes)) {
            crew = std::make_unique<Crew>(request, classes, helpers);
            fernflower.content_of = [&](std::size_t number, const StructClass* cl) {
                DecompilerContext::current().class_written = [&crew, number](ClassNode* root) { crew->written(number, root); };
                std::vector<std::string> lines;
                std::optional<std::string> content = crew->content(number, [&] { return fernflower.get_class_content(cl); }, lines);
                for (const std::string& line : lines) {
                    result.log.push_back(line);
                    if (request.on_log) request.on_log(line);
                }
                return content;
            };
        }
        fernflower.decompile_context();
    } catch (...) {
        fernflower.clear_context();
        throw;
    }
    fernflower.clear_context();
    return result;
}

}  // namespace

DecompileResult decompile(const DecompileRequest& request) {
    DecompileResult result;
    sys::run_with_stack(kRunStack, [&] { result = decompile_here(request); });
    return result;
}

int save_into_folder(const DecompileResult& result, const std::filesystem::path& folder) {
    std::set<std::string> containers;
    int classes = 0;
    for (const OutputFile& f : result.files) {
        const bool first_of_archive = !f.container.empty() && containers.insert(f.container).second;
        if (first_of_archive && !f.is_class && f.path == "META-INF/MANIFEST.MF") continue;   // (createArchive's manifest)
        const std::optional<std::filesystem::path> joined = fs::safe_join(folder, f.path);
        if (!joined) continue;   // (an entry named to land outside the folder is not written)
        const std::filesystem::path& p = *joined;
        if (f.is_directory) {
            std::filesystem::create_directories(p);
            continue;
        }
        fs::write_file(p, as_bytes(f.content));
        if (f.is_class) ++classes;
    }
    return classes;
}

bool parse_option_argument(const std::string& arg, std::map<std::string, std::string>& options) {
    if (arg.size() > 5 && arg[0] == '-' && arg[4] == '=') {
        std::string value = arg.substr(5);
        std::string up = value;
        std::transform(up.begin(), up.end(), up.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (up == "TRUE") value = "1";   // ("true".equalsIgnoreCase(value): any other value is kept as written)
        else if (up == "FALSE") value = "0";
        options[arg.substr(1, 3)] = value;
        return true;
    }
    return false;
}

}  // namespace cb::java::decompiler

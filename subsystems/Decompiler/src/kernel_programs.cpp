// decompile/kernel_programs.cpp -- see kernel_programs.hpp.
#include "decompile/kernel_programs.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <utility>

#include "CbDecompiler.h"
#include "core/dynlib.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/parallel.hpp"
#include "core/text.hpp"

namespace cb::decompile::kernel_programs {

namespace {

std::size_t programs_open() { return parallel::little_memory() ? 2 : 4; }
constexpr std::uint64_t kMemory = std::uint64_t{kMemoryMegabytes} << 20;

// Core.dll, loaded and started when first asked for. It stays for the life of the process: its watch over the limits runs in it.
class Kernel {
public:
    explicit Kernel(const std::filesystem::path& core)
        : platform_(DynLib::load(core.parent_path() / ("Platform" + fs::to_text(core.extension())))),
          core_(DynLib::load(core)),
          initialize(core_.function<decltype(&DcInitialize)>("DcInitialize")),
          open(core_.function<decltype(&DcOpenProgram)>("DcOpenProgram")),
          query(core_.function<decltype(&DcQueryProgram)>("DcQueryProgram")),
          enumerate(core_.function<decltype(&DcEnumerateFunctions)>("DcEnumerateFunctions")),
          function(core_.function<decltype(&DcDecompileFunction)>("DcDecompileFunction")),
          close(core_.function<decltype(&ObCloseHandle)>("ObCloseHandle")) {
        if (CB_FAILED(core_.function<decltype(&KeInitialize)>("KeInitialize")())) throw ToolError("Core", 0, "", "the kernel does not start");
    }

private:
    DynLib platform_, core_;   // (Platform first: Core needs it)

public:
    decltype(&DcInitialize) initialize;
    decltype(&DcOpenProgram) open;
    decltype(&DcQueryProgram) query;
    decltype(&DcEnumerateFunctions) enumerate;
    decltype(&DcDecompileFunction) function;
    decltype(&ObCloseHandle) close;
};

struct Program {
    Program(const Kernel& kernel, CbHandle handle) : kernel_(kernel), handle_(handle) {}
    ~Program() { kernel_.close(handle_); }
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;
    CbHandle handle() const { return handle_; }

private:
    const Kernel& kernel_;
    CbHandle handle_;
};

struct State {
    std::mutex lock;
    std::filesystem::path core, languages;   // what the kernel was started with: once per process
    std::unique_ptr<Kernel> kernel;          // null once started: it would not
    std::deque<std::pair<std::string, std::shared_ptr<Program>>> programs;   // the last asked about first
};

State& state() {
    static State* const only = new State;   // (never destroyed: a thread may still be decompiling when the program ends)
    return *only;
}

const Kernel* kernel_of(State& s, const std::filesystem::path& core, const std::filesystem::path& languages) {
    if (s.core.empty()) {
        s.core = core;
        s.languages = languages;
        try {
            auto kernel = std::make_unique<Kernel>(core);
            if (CB_SUCCEEDED(kernel->initialize(fs::to_text(languages).c_str(), kMemory, kSecondsPerFunction))) s.kernel = std::move(kernel);
        } catch (const Error&) {   // no kernel here, or an older one: the program does the work
        }
    }
    return s.core == core && s.languages == languages ? s.kernel.get() : nullptr;
}

std::shared_ptr<Program> program_of(State& s, const Kernel& kernel, const Request& request) {
    std::string key(request.key);
    for (const bool part : {request.structures, request.l2, request.frame16}) key += part ? '1' : '0';
    key += std::to_string(request.max_instructions);
    for (auto it = s.programs.begin(); it != s.programs.end(); ++it) {
        if (it->first != key) continue;
        std::rotate(s.programs.begin(), it, it + 1);
        return s.programs.front().second;
    }
    std::string lines(request.description);
    std::erase(lines, '\r');   // (decompiler.exe reads it as text)
    CbProgramRequest asked{};
    asked.size = sizeof asked;
    asked.options = (request.structures ? CB_PROGRAM_STRUCTURES : 0) | (request.l2 ? CB_PROGRAM_L2 : 0) | (request.frame16 ? CB_PROGRAM_FRAME16 : 0);
    asked.maxInstructions = request.max_instructions;
    asked.objectFlags = CB_OBJECT_UNIQUE_NAME;
    asked.name = "decompile";
    asked.description = lines.data();
    asked.descriptionSize = lines.size();
    CbHandle handle = CB_INVALID_HANDLE;
    if (CB_FAILED(kernel.open(&asked, &handle, nullptr, 0))) return nullptr;
    s.programs.emplace_front(std::move(key), std::make_shared<Program>(kernel, handle));
    if (s.programs.size() > programs_open()) s.programs.pop_back();   // (one still being asked closes when that is done)
    return s.programs.front().second;
}

// A failure that depends on what else the process is doing: the program, alone with the function, decides.
bool depends_on_load(std::string_view text) {
    return text.find("/* decompile failed: over the time limit") != std::string_view::npos ||
           (text.find("/* decompile failed: over the ") != std::string_view::npos && text.find(" MB) in ") != std::string_view::npos);
}

}  // namespace

bool may_replace(const std::filesystem::path& program) {
    if (fs::to_text(program.filename()) != fs::program_file("decompiler") || env::flag("CB_DECOMPILER_PROCESS")) return false;
    for (const char* own : {"CB_MEMORY_MB", "CB_MAX_STEPS", "CB_FUNCTION_SECONDS", "CB_MAX_INSTRUCTIONS", "CB_TRACE", "CB_CRASH_TRACE"})
        if (env::is_set(own)) return false;
    return true;
}

std::optional<std::filesystem::path> kernel_for(const std::filesystem::path& program, std::string_view description) {
    if (!may_replace(program)) return std::nullopt;
    if (!description.starts_with("arch\tx86:") && description.find("\narch\tx86:") == std::string_view::npos) return std::nullopt;
    constexpr std::string_view kName = sys::kWindows ? "Core.dll" : "Core.so";
    const std::filesystem::path core = program.parent_path() / std::string(kName);
    std::error_code ec;
    return std::filesystem::is_regular_file(core, ec) ? std::optional(core) : std::nullopt;
}

std::optional<std::string> decompile(const std::filesystem::path& core, const std::filesystem::path& languages, const Request& request,
                                     std::span<const Va> wanted, const std::function<void(std::size_t done)>& told) {
    const Kernel* kernel = nullptr;
    std::shared_ptr<Program> program;
    {
        State& s = state();
        const std::lock_guard hold(s.lock);
        kernel = kernel_of(s, core, languages);
        if (kernel != nullptr) program = program_of(s, *kernel, request);
    }
    if (program == nullptr) return std::nullopt;
    const std::set<Va> asked(wanted.begin(), wanted.end());
    std::string out, text;
    std::size_t done = 0;
    CbFunctionInfo function{};
    function.size = sizeof function;
    for (std::uint32_t i = 0;; ++i) {
        const CbStatus found = kernel->enumerate(program->handle(), i, &function);
        if (found == CB_STATUS_NO_MORE_ENTRIES) return out;
        if (CB_FAILED(found)) return std::nullopt;
        if (!asked.contains(static_cast<Va>(function.address))) continue;
        std::size_t required = 0;
        CbStatus made = kernel->function(program->handle(), i, text.data(), text.size(), &required);
        if (made == CB_STATUS_BUFFER_TOO_SMALL) {
            text.resize(required);
            made = kernel->function(program->handle(), i, text.data(), text.size(), &required);
        }
        if (CB_FAILED(made)) return std::nullopt;
        const std::string_view written(text.data(), required - 1);
        if (depends_on_load(written)) return std::nullopt;
        out += written;
        if (told) told(++done);
    }
}

}  // namespace cb::decompile::kernel_programs

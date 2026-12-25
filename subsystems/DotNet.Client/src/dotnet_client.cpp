// dotnet_client/dotnet_client.cpp -- see dotnet_client.hpp.
#include "dotnet_client/dotnet_client.hpp"

#include <exception>
#include <format>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include <nlohmann/json.hpp>

#include "CbDotNet.h"
#include "core/dynlib.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/sys.hpp"
#include "l2/l2.hpp"

namespace cb::dotnet_client {

namespace ir = cb::translate::ir;

namespace {

// ---- the DLL ----

struct Door {
    explicit Door(const std::filesystem::path& file) : dll(DynLib::load(file)) {
#define CB_DOTNET_FUNCTION(name) name = dll.function<decltype(name)>("CbDotNet_" #name)
        CB_DOTNET_FUNCTION(QueryVersion);
        std::uint32_t version = 0;
        if (CB_FAILED(QueryVersion(&version)) || (version >> 16) != (CB_DOTNET_VERSION >> 16))
            throw IoError(file, 0, "is of another version than this program");
        CB_DOTNET_FUNCTION(RunDecompiler);
        CB_DOTNET_FUNCTION(WriteCSharp);
        CB_DOTNET_FUNCTION(DescribeAssembly);
        CB_DOTNET_FUNCTION(ReadResources);
#undef CB_DOTNET_FUNCTION
    }
    DynLib dll;
    decltype(&CbDotNet_QueryVersion) QueryVersion = nullptr;
    decltype(&CbDotNet_RunDecompiler) RunDecompiler = nullptr;
    decltype(&CbDotNet_WriteCSharp) WriteCSharp = nullptr;
    decltype(&CbDotNet_DescribeAssembly) DescribeAssembly = nullptr;
    decltype(&CbDotNet_ReadResources) ReadResources = nullptr;
};

const Door& door() {
    // (never destroyed: it stays loaded until the process ends. A load that failed is tried again by the next call)
    static const Door* const loaded = [] {
        const std::filesystem::path own = sys::module_file(reinterpret_cast<const void*>(&door));   // (the program's, or cbsdk.dll's)
        return new Door((own.empty() ? fs::executable_path() : own).parent_path() / (sys::kWindows ? "DotNet.dll" : "DotNet.so"));
    }();
    return *loaded;
}

// ---- an error from inside, thrown here ----

// An error of type Base whose text is the one it had inside (Base's own constructor would put it together again).
template <class Base>
class Passed final : public Base {
public:
    template <class... Args>
    explicit Passed(std::string text, Args&&... args) : Base(std::forward<Args>(args)...), text_(std::move(text)) {}
    const char* what() const noexcept override { return text_.c_str(); }
    [[noreturn]] void raise() const override { throw *this; }
    std::shared_ptr<const Error> clone() const override { return std::make_shared<Passed>(*this); }

private:
    std::string text_;
};

[[noreturn]] void throw_again(const std::string& kind, const std::string& text) {
    if (kind == "bad_alloc") throw std::bad_alloc();
    if (kind == "UsageError") throw UsageError(text);
    if (kind == "InternalError") throw InternalError(text);
    if (kind == "NotFoundError") throw Passed<NotFoundError>(text, std::filesystem::path(), 0);
    if (kind == "AccessError") throw Passed<AccessError>(text, std::filesystem::path(), 0);
    if (kind == "IoError") throw Passed<IoError>(text, std::filesystem::path(), 0, "");
    if (kind == "UnsupportedError") throw Passed<UnsupportedError>(text, "dotnet", 0, "");
    if (kind == "TruncatedError") throw Passed<TruncatedError>(text, "dotnet", 0, 0, 0);
    if (kind == "FormatError") throw Passed<FormatError>(text, "dotnet", 0, "");
    if (kind == "exception") throw std::runtime_error(text);
    throw Error(text);
}

// ---- a call ----

// Calls `request(sink, context)` and hands each piece of its answer to `take(piece, text)`. What `take` throws waits until the DLL has
// returned: no exception goes through it.
template <class Request, class Take>
void ask(Request request, Take take) {
    struct Call {
        Take& take;
        std::string kind, text;
        std::exception_ptr thrown;
    } call{take, {}, {}, nullptr};
    const CbDotNetSink sink = [](void* context, std::uint32_t piece, const void* bytes, std::size_t size) {
        Call& c = *static_cast<Call*>(context);
        if (c.thrown) return;
        try {
            const std::string_view text(static_cast<const char*>(bytes), size);
            if (piece == CB_DOTNET_FAILURE_KIND) c.kind = text;
            else if (piece == CB_DOTNET_FAILURE_TEXT) c.text = text;
            else c.take(piece, text);
        } catch (...) {
            c.thrown = std::current_exception();
        }
    };
    const CbStatus status = request(sink, &call);
    if (call.thrown) std::rethrow_exception(call.thrown);
    if (CB_SUCCEEDED(status)) return;
    if (!call.kind.empty()) throw_again(call.kind, call.text);
    throw InternalError(std::format("DotNet.dll refused a call (status {:08X})", static_cast<std::uint32_t>(status)));
}

template <class Take>
void describe(const std::filesystem::path& file, std::optional<ByteView> image, std::uint32_t wanted, Take take) {
    const std::string path = fs::to_text(file);
    static constexpr char kNothing = 0;   // (an empty image is an image still, not "read the file")
    const void* const bytes = !image ? nullptr : image->empty() ? static_cast<const void*>(&kNothing) : image->data();
    ask([&](CbDotNetSink sink, void* context) {
            return door().DescribeAssembly(path.c_str(), bytes, image ? image->size() : 0, wanted, sink, context);
        }, take);
}

std::string name_of(const std::filesystem::path& file, std::optional<ByteView> image) {
    std::string name;
    describe(file, image, CB_DOTNET_WANT_NAME, [&](std::uint32_t, std::string_view text) { name = text; });
    return name;
}

std::vector<const char*> pointers(std::span<const std::string> texts) {
    std::vector<const char*> out;
    for (const std::string& t : texts) out.push_back(t.c_str());
    return out;
}

}  // namespace

// ---- the decompiler ----

Decompiled run_decompiler(std::span<const std::string> arguments) {
    const std::vector<const char*> given = pointers(arguments);
    Decompiled done;
    std::int32_t exit_code = 0;
    ask([&](CbDotNetSink sink, void* context) {
            return door().RunDecompiler(given.data(), static_cast<std::uint32_t>(given.size()), sink, context, &exit_code);
        }, [&](std::uint32_t piece, std::string_view text) { (piece == CB_DOTNET_OUTPUT ? done.out : done.err) = text; });
    done.exit_code = exit_code;
    return done;
}

// ---- writing C# ----

CSharp write_csharp(std::span<ir::Node* const> units, const CSharpOptions& options) {
    for (ir::Node* n : units)
        if (ir::get<ir::Unit>(n) == nullptr) throw UsageError("the C# back end writes Unit nodes");
    Arena arena;   // the rule set's copies of the Java units
    translate::l2::Restated restated{{units.begin(), units.end()}, {}};
    if (options.restate_java) restated = options.restate_java(arena, units);
    Json documents = Json::array();
    for (const ir::Node* n : restated.units) documents.push_back(translate::l2::to_json(*n));
    const std::string text = json::dump(documents, json::Style::Compact);

    const std::vector<std::string> names(restated.runtime.begin(), restated.runtime.end());
    const std::vector<const char*> name_pointers = pointers(names);
    const std::string folder = fs::to_text(options.runtime_dir);
    const CbDotNetRuntimeFiles runtime{sizeof(CbDotNetRuntimeFiles), static_cast<std::uint32_t>(names.size()), name_pointers.data(), folder.c_str()};
    CSharp written;
    ask([&](CbDotNetSink sink, void* context) {
            return door().WriteCSharp(text.data(), text.size(), options.restate_java ? &runtime : nullptr, sink, context);
        }, [&](std::uint32_t piece, std::string_view given) {
            switch (piece) {
                case CB_DOTNET_FILE_NAME: written.files.push_back({std::string(given), {}}); break;
                case CB_DOTNET_FILE_TEXT: written.files.back().text = given; break;
                case CB_DOTNET_DECLINED_WHERE: written.declined.push_back({std::string(given), {}, {}}); break;
                case CB_DOTNET_DECLINED_KIND: written.declined.back().kind = given; break;
                case CB_DOTNET_DECLINED_WHY: written.declined.back().why = given; break;
                default: break;
            }
        });
    return written;
}

std::vector<std::filesystem::path> CSharp::write(const std::filesystem::path& dir) const {
    fs::make_dirs(dir);
    std::vector<std::filesystem::path> paths;
    for (const File& f : files) {
        paths.push_back(dir / f.name);
        fs::write_text(paths.back(), f.text);
    }
    return paths;
}

std::vector<std::string> CSharp::reasons() const {
    std::vector<std::string> out;
    for (const Declined& d : declined) out.push_back(std::format("{} {}: {}", d.where, d.kind, d.why));
    return out;
}

// ---- reading an assembly ----

std::string assembly_name(const std::filesystem::path& file) { return name_of(file, std::nullopt); }
std::string assembly_name(const std::filesystem::path& file_name, ByteView image) { return name_of(file_name, image); }

std::vector<std::string> assembly_references(const std::filesystem::path& file) {
    std::vector<std::string> out;
    describe(file, std::nullopt, CB_DOTNET_WANT_REFERENCES, [&](std::uint32_t, std::string_view text) { out.emplace_back(text); });
    return out;
}

std::vector<TypeName> assembly_types(const std::filesystem::path& file) {
    std::vector<TypeName> out;
    describe(file, std::nullopt, CB_DOTNET_WANT_TYPES, [&](std::uint32_t piece, std::string_view text) {
        if (piece == CB_DOTNET_TYPE_NAMESPACE) out.push_back({std::string(text), {}});
        else out.back().name = text;
    });
    return out;
}

void read_resources(const std::filesystem::path& file, const std::function<void(const std::string& name, std::optional<ByteView> bytes)>& visit) {
    const std::string path = fs::to_text(file);
    std::optional<std::string> waiting;   // a name whose bytes have not come: when another piece follows, it has none
    const auto flush = [&] {
        if (waiting) visit(*std::exchange(waiting, std::nullopt), std::nullopt);
    };
    ask([&](CbDotNetSink sink, void* context) { return door().ReadResources(path.c_str(), sink, context); },
        [&](std::uint32_t piece, std::string_view text) {
            if (piece == CB_DOTNET_RESOURCE_NAME) {
                flush();
                waiting = std::string(text);
            } else {
                visit(*std::exchange(waiting, std::nullopt), ByteView(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
            }
        });
    flush();
}

}  // namespace cb::dotnet_client

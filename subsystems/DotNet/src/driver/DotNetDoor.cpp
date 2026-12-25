// DotNet.dll's functions (CbDotNet.h) over the .NET library. No exception and no C++ type leaves the DLL.
#include "CbDotNet.h"

#include <exception>
#include <new>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "dotnet/decompiler/csharp/l2_syntax_builder.hpp"
#include "dotnet/decompiler/ilspycmd/ilspycmd_program.hpp"
#include "dotnet/decompiler/metadata/metadata_file.hpp"
#include "dotnet/decompiler/metadata/resource.hpp"
#include "l2/l2.hpp"

namespace {

namespace csharp = cb::dotnet::decompiler::csharp;
namespace metadata = cb::dotnet::decompiler::metadata;

struct Answer {
    CbDotNetSink sink;
    void* context;
    void Give(std::uint32_t piece, std::string_view text) const { sink(context, piece, text.data(), text.size()); }
};

// Runs `work`; an exception is handed over as its two pieces.
template <class Work>
CbStatus Guarded(const Answer& answer, Work work) {
    try {
        work();
        return CB_STATUS_SUCCESS;
    } catch (const cb::Error& e) {
        answer.Give(CB_DOTNET_FAILURE_KIND, e.kind());
        answer.Give(CB_DOTNET_FAILURE_TEXT, e.what());
    } catch (const std::bad_alloc&) {
        answer.Give(CB_DOTNET_FAILURE_KIND, "bad_alloc");
        answer.Give(CB_DOTNET_FAILURE_TEXT, "out of memory");
        return CB_STATUS_NO_MEMORY;
    } catch (const std::exception& e) {
        answer.Give(CB_DOTNET_FAILURE_KIND, "exception");
        answer.Give(CB_DOTNET_FAILURE_TEXT, e.what());
    }
    return CB_STATUS_UNHANDLED_EXCEPTION;
}

}  // namespace

CbStatus CB_CALL CbDotNet_QueryVersion(uint32_t* version) {
    if (version == nullptr) return CB_STATUS_INVALID_PARAMETER;
    *version = CB_DOTNET_VERSION;
    return CB_STATUS_SUCCESS;
}

CbStatus CB_CALL CbDotNet_RunDecompiler(const char* const* arguments, uint32_t count, CbDotNetSink sink, void* context, int32_t* exitCode) {
    if ((arguments == nullptr && count != 0) || sink == nullptr || exitCode == nullptr) return CB_STATUS_INVALID_PARAMETER;
    const Answer answer{sink, context};
    return Guarded(answer, [&] {
        const std::vector<std::string> given(arguments, arguments + count);
        std::ostringstream out, err;
        *exitCode = cb::dotnet::decompiler::ilspycmd::run_ilspycmd(given, out, err);
        answer.Give(CB_DOTNET_OUTPUT, out.view());
        answer.Give(CB_DOTNET_ERROR_OUTPUT, err.view());
    });
}

CbStatus CB_CALL CbDotNet_WriteCSharp(const char* units, size_t size, const CbDotNetRuntimeFiles* restated, CbDotNetSink sink, void* context) {
    if (units == nullptr || sink == nullptr) return CB_STATUS_INVALID_PARAMETER;
    if (restated != nullptr && (restated->size < sizeof(CbDotNetRuntimeFiles) || restated->folder == nullptr ||
                                (restated->names == nullptr && restated->count != 0)))
        return CB_STATUS_INVALID_PARAMETER;
    const Answer answer{sink, context};
    return Guarded(answer, [&] {
        cb::Arena arena;
        std::vector<cb::translate::ir::Node*> nodes;
        for (const cb::Json& unit : cb::json::parse({units, size})) nodes.push_back(cb::translate::l2::from_json(arena, unit));
        csharp::L2CSharpOptions options;
        if (restated != nullptr) {   // (restated by the caller already: what is left is which files they use)
            options.runtime_dir = cb::fs::from_text(restated->folder);
            options.restate_java = [&](cb::Arena&, std::span<cb::translate::ir::Node* const> given) {
                return csharp::JavaRestated{{given.begin(), given.end()}, {restated->names, restated->names + restated->count}};
            };
        }
        csharp::L2CSharpProgram program(nodes, options);
        for (const csharp::L2File& file : program.files()) {
            answer.Give(CB_DOTNET_FILE_NAME, file.name);
            answer.Give(CB_DOTNET_FILE_TEXT, file.text);
        }
        for (const csharp::L2Gap& gap : program.ledger()) {
            answer.Give(CB_DOTNET_DECLINED_WHERE, gap.where);
            answer.Give(CB_DOTNET_DECLINED_KIND, gap.kind);
            answer.Give(CB_DOTNET_DECLINED_WHY, gap.why);
        }
    });
}

CbStatus CB_CALL CbDotNet_DescribeAssembly(const char* path, const void* image, size_t imageSize, uint32_t wanted, CbDotNetSink sink,
                                           void* context) {
    if (path == nullptr || sink == nullptr) return CB_STATUS_INVALID_PARAMETER;
    const Answer answer{sink, context};
    return Guarded(answer, [&] {
        const auto* bytes = static_cast<const std::uint8_t*>(image);
        const auto file = image == nullptr ? metadata::PEFile::open(cb::fs::from_text(path))
                                           : metadata::PEFile::from_bytes(cb::fs::from_text(path), cb::Bytes(bytes, bytes + imageSize));
        if ((wanted & CB_DOTNET_WANT_NAME) != 0) answer.Give(CB_DOTNET_ASSEMBLY_NAME, file->name());
        if ((wanted & (CB_DOTNET_WANT_REFERENCES | CB_DOTNET_WANT_TYPES)) == 0) return;
        const cb::dotnet::metadata::MetadataReader& tables = file->metadata();
        if ((wanted & CB_DOTNET_WANT_REFERENCES) != 0)
            for (const auto reference : tables.assembly_references())
                answer.Give(CB_DOTNET_REFERENCE_NAME, std::string(tables.get_string(tables.get_assembly_reference(reference).name())));
        if ((wanted & CB_DOTNET_WANT_TYPES) != 0)
            for (const auto handle : tables.type_definitions()) {
                const cb::dotnet::metadata::TypeDefinition type = tables.get_type_definition(handle);
                if (type.is_nested()) continue;
                answer.Give(CB_DOTNET_TYPE_NAMESPACE, std::string(tables.get_string(type.namespace_())));
                answer.Give(CB_DOTNET_TYPE_NAME, std::string(tables.get_string(type.name())));
            }
    });
}

CbStatus CB_CALL CbDotNet_ReadResources(const char* path, CbDotNetSink sink, void* context) {
    if (path == nullptr || sink == nullptr) return CB_STATUS_INVALID_PARAMETER;
    const Answer answer{sink, context};
    return Guarded(answer, [&] {
        const auto file = metadata::PEFile::open(cb::fs::from_text(path));
        for (const auto& resource : metadata::get_resources(*file)) {
            answer.Give(CB_DOTNET_RESOURCE_NAME, resource->name());
            if (const std::optional<cb::ByteView> bytes = resource->try_open_stream())
                sink(context, CB_DOTNET_RESOURCE_BYTES, bytes->data(), bytes->size());
        }
    });
}

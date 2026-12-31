// Core.dll's Bd functions (CbBuild.h). No lock is held while a tool runs.
#include "BodyCalls.hpp"
#include "CbBuild.h"
#include "ExportGate.hpp"

#include "build/own_compiler.hpp"
#include "build/tool_files.hpp"
#include "build/tool_folder_scope.hpp"
#include "build/tools.hpp"
#include "toolchain/x86asm/driver.hpp"

#include <algorithm>
#include <cstring>
#include <exception>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace tools = cb::build::tools;

bool IsFile(const CbToolFile& file) { return file.name != nullptr && (file.bytes != nullptr || file.size == 0); }

bool IsRun(const CbToolRun* run) {
    if (run == nullptr || run->size != sizeof(CbToolRun) || run->folder == nullptr || run->text == nullptr ||
        (run->arguments == nullptr && run->argumentCount != 0) || (run->files == nullptr && run->fileCount != 0) || (run->variables == nullptr && run->variableCount != 0)) {
        return false;
    }
    const auto isNull = [](const char* argument) { return argument == nullptr; };
    const auto isUnnamed = [](const CbToolVariable& variable) { return variable.name == nullptr || variable.value == nullptr; };
    return std::none_of(run->arguments, run->arguments + run->argumentCount, isNull) &&
           std::none_of(run->variables, run->variables + run->variableCount, isUnnamed) &&
           std::all_of(run->files, run->files + run->fileCount, IsFile);
}

void Tell(const CbToolRun& run, std::uint32_t stream, std::string_view text) {
    if (!text.empty()) {
        run.text(run.context, stream, text.data(), text.size());
    }
}

// Runs `operation()`, one run of a tool, and gives the caller what it said.
template <typename Operation>
CbStatus RunGuarded(CbToolRun& run, Operation operation) {
    return Core::WithManager([&](Core::ObjectManager&) -> CbStatus {
        std::optional<tools::Run> done;
        auto work = [&] { done = operation(); };
        try {
            if (cb::run_guarded([](void* context) { (*static_cast<decltype(work)*>(context))(); }, &work) != 0) {
                Tell(run, CB_TOOL_ERRORS, "the tool crashed");
                return CB_STATUS_UNHANDLED_EXCEPTION;
            }
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception& error) {
            Tell(run, CB_TOOL_ERRORS, error.what());
            return CB_STATUS_IO_ERROR;
        }
        run.exitCode = done->exit_code;
        Tell(run, CB_TOOL_OUTPUT, done->out);
        Tell(run, CB_TOOL_ERRORS, done->err);
        return CB_STATUS_SUCCESS;
    });
}

std::vector<std::string> ArgumentsOf(const CbToolRun& run) { return {run.arguments, run.arguments + run.argumentCount}; }

// Runs `operation(arguments, folder, variables)`: a compiler or the linker.
template <typename Operation>
CbStatus RunTool(CbToolRun& run, Operation operation) {
    if (!tools::available()) {
        return CB_STATUS_NOT_IMPLEMENTED;
    }
    return RunGuarded(run, [&] {
        const std::filesystem::path folder(std::u8string(run.folder, run.folder + std::strlen(run.folder)));
        tools::Environment variables;
        for (std::uint32_t i = 0; i < run.variableCount; ++i) {
            variables[run.variables[i].name] = run.variables[i].value;
        }
        if (run.fileCount == 0 && run.wrote == nullptr) {
            return operation(ArgumentsOf(run), folder, variables);
        }
        cb::build::tool_files::Table table;
        table.keeps_made = run.wrote != nullptr;
        {
            const cb::build::tool_folder::Scope in(cb::build::tool_folder::folder_text(folder, "the build tools"));
            for (const CbToolFile& file : std::span(run.files, run.fileCount)) {
                table.give(cb::build::tool_folder::resolve(file.name), {static_cast<const char*>(file.bytes), file.size});
            }
        }
        const cb::build::tool_files::Scope given(table);
        tools::Run done = operation(ArgumentsOf(run), folder, variables);
        for (const auto& [name, bytes] : table.made) {
            const CbToolFile file{name.c_str(), bytes.data(), bytes.size()};
            run.wrote(run.context, &file);
        }
        return done;
    });
}

bool IsAssembly(const CbAssembly* assembly) {
    return assembly != nullptr && assembly->size == sizeof(CbAssembly) && assembly->write != nullptr &&
           (assembly->files != nullptr || assembly->fileCount == 0) &&
           std::all_of(assembly->files, assembly->files + assembly->fileCount, IsFile);
}

cb::Bytes BytesOf(const CbToolFile& file) {
    const auto* const first = static_cast<const std::uint8_t*>(file.bytes);
    return {first, first + file.size};
}

}  // namespace

extern "C" CbStatus CB_CALL BdQueryTools(CbBuildInfo* info) {
    if (info == nullptr || info->size != sizeof(CbBuildInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return Core::WithManager([&](Core::ObjectManager&) {
        *info = CbBuildInfo{};
        info->size = sizeof(CbBuildInfo);
        info->isAvailable = tools::available() ? 1 : 0;
        const auto give = [](auto& field, std::string_view identity) { std::memcpy(field, identity.data(), std::min(identity.size(), sizeof field - 1)); };
        give(info->compilers, tools::compilers_identity());
        give(info->ownCompiler, tools::own_compiler_identity());
        give(info->ownLinker, tools::own_linker_identity());
        give(info->ownAssembler, tools::own_assembler_identity());
        return CB_STATUS_SUCCESS;
    });
}

namespace {

CbStatus CompileWithOwn(tools::Bits bits, CbToolRun* run, const CbBodySource* bodies) {
    if (!IsRun(run) || bodies != nullptr || run->wrote != nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return RunTool(*run, [&](const auto& arguments, const auto& folder, const auto& variables) {
        return tools::compile_c(bits, arguments, folder, variables);
    });
}

}  // namespace

extern "C" CbStatus CB_CALL BdCompileSource(uint32_t compiler, CbToolRun* run, const CbBodySource* bodies) {
    if (compiler == CB_COMPILER_OWN_16 || compiler == CB_COMPILER_OWN_32) {
        return CompileWithOwn(compiler == CB_COMPILER_OWN_16 ? tools::Bits::Sixteen : tools::Bits::ThirtyTwo, run, bodies);
    }
    if ((compiler != CB_COMPILER_I86 && compiler != CB_COMPILER_I386) || !IsRun(run) ||
        (bodies != nullptr && (bodies->size != sizeof(CbBodySource) || bodies->gives == nullptr || bodies->build == nullptr))) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return RunTool(*run, [&](const auto& arguments, const auto& folder, const auto& variables) {
        const tools::Compiler wanted = compiler == CB_COMPILER_I86 ? tools::Compiler::I86 : tools::Compiler::I386;
        if (bodies == nullptr) {
            return tools::compile(wanted, arguments, folder, variables);
        }
        Core::CallerBodies given(*bodies);
        return tools::compile(wanted, arguments, folder, variables, &given);
    });
}

extern "C" CbStatus CB_CALL BdLinkProgram(CbToolRun* run) {
    if (!IsRun(run)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    const CbStatus status = RunTool(*run, [](const auto& arguments, const auto& folder, const auto& variables) {
        return tools::link(arguments, folder, variables);
    });
    if (status == CB_STATUS_UNHANDLED_EXCEPTION) {
        tools::abandon_link();
    }
    return status;
}

extern "C" CbStatus CB_CALL BdRunOwnTool(uint32_t tool, CbToolRun* run) {
    if (tool == CB_ASSEMBLER_X86 && IsRun(run)) {
        return RunTool(*run, [](const auto& arguments, const auto& folder, const auto& variables) {
            return tools::assemble(arguments, folder, variables);
        });
    }
    const bool isLinker = tool == CB_LINKER_OWN_16 || tool == CB_LINKER_OWN_32;
    const bool isLibrarian = tool == CB_LIBRARIAN_OWN_16 || tool == CB_LIBRARIAN_OWN_32;
    const bool isImportLibrarian = tool == CB_IMPORT_LIBRARIAN_OWN_16;
    if ((!isLinker && !isLibrarian && !isImportLibrarian && tool != CB_RESOURCE_COMPILER_OWN_16 && tool != CB_RESOURCE_COMPILER_OWN_32) || !IsRun(run) || run->fileCount != 0 || run->wrote != nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    const tools::Bits bits = tool == CB_LINKER_OWN_16 || tool == CB_LIBRARIAN_OWN_16 || tool == CB_RESOURCE_COMPILER_OWN_16 ? tools::Bits::Sixteen : tools::Bits::ThirtyTwo;
    const CbStatus status = RunTool(*run, [&](const auto& arguments, const auto& folder, const auto& variables) {
        return isLinker ? tools::link_c(bits, arguments, folder, variables) : isLibrarian ? tools::library_c(bits, arguments, folder) : isImportLibrarian ? tools::import_library_c(arguments, folder) : tools::compile_resources(bits, arguments, folder, variables);
    });
    if (status == CB_STATUS_UNHANDLED_EXCEPTION && isLinker) {
        tools::abandon_link();
    }
    return status;
}

extern "C" CbStatus CB_CALL BdAssembleSource(CbToolRun* run, const CbAssembly* assembly) {
    if (!IsRun(run) || !IsAssembly(assembly)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return RunGuarded(*run, [&] {
        cb::build::x86asm::Request request;
        request.args = ArgumentsOf(*run);
        request.cwd = run->folder;
        for (std::size_t i = 0; i < assembly->fileCount; ++i) {
            request.files[assembly->files[i].name] = BytesOf(assembly->files[i]);
        }
        if (assembly->read != nullptr) {
            request.read = [assembly](const std::string& name) -> std::optional<cb::Bytes> {
                CbToolFile file{};
                if (assembly->read(assembly->context, name.c_str(), &file) == 0) {
                    return std::nullopt;
                }
                return BytesOf(file);
            };
        }
        cb::build::x86asm::RunResult made = cb::build::x86asm::run_engine(request, assembly->hasCrLf != 0);
        for (const auto& [name, bytes] : made.files) {
            const CbToolFile file{name.c_str(), bytes.data(), bytes.size()};
            assembly->write(assembly->context, &file);
        }
        tools::Run done;
        done.exit_code = made.exit;
        done.out = std::move(made.out);
        done.err = std::move(made.err);
        return done;
    });
}

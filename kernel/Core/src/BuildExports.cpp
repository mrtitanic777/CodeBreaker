// Core.dll's Bd functions (CbBuild.h). No lock is held while a tool runs.
#include "BodyCalls.hpp"
#include "CbBuild.h"
#include "ExportGate.hpp"

#include "build/tools.hpp"

#include <algorithm>
#include <cstring>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace tools = cb::build::tools;

bool IsRun(const CbToolRun* run) {
    if (run == nullptr || run->size != sizeof(CbToolRun) || run->folder == nullptr || run->text == nullptr ||
        (run->arguments == nullptr && run->argumentCount != 0) || (run->variables == nullptr && run->variableCount != 0)) {
        return false;
    }
    const auto isNull = [](const char* argument) { return argument == nullptr; };
    const auto isUnnamed = [](const CbToolVariable& variable) { return variable.name == nullptr || variable.value == nullptr; };
    return std::none_of(run->arguments, run->arguments + run->argumentCount, isNull) &&
           std::none_of(run->variables, run->variables + run->variableCount, isUnnamed);
}

void Tell(const CbToolRun& run, std::uint32_t stream, std::string_view text) {
    if (!text.empty()) {
        run.text(run.context, stream, text.data(), text.size());
    }
}

// Runs `operation(arguments, folder, variables)`, one run of a tool, and gives the caller what it said.
template <typename Operation>
CbStatus RunTool(CbToolRun& run, Operation operation) {
    return Core::WithManager([&](Core::ObjectManager&) -> CbStatus {
        if (!tools::available()) {
            return CB_STATUS_NOT_IMPLEMENTED;
        }
        const std::vector<std::string> arguments(run.arguments, run.arguments + run.argumentCount);
        const std::filesystem::path folder(std::u8string(run.folder, run.folder + std::strlen(run.folder)));
        tools::Environment variables;
        for (std::uint32_t i = 0; i < run.variableCount; ++i) {
            variables[run.variables[i].name] = run.variables[i].value;
        }
        std::optional<tools::Run> done;
        auto work = [&] { done = operation(arguments, folder, variables); };
        try {
            if (Core::RunGuarded([](void* context) { (*static_cast<decltype(work)*>(context))(); }, &work) != 0) {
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

}  // namespace

extern "C" CbStatus CB_CALL BdQueryTools(CbBuildInfo* info) {
    if (info == nullptr || info->size != sizeof(CbBuildInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return Core::WithManager([&](Core::ObjectManager&) {
        *info = CbBuildInfo{};
        info->size = sizeof(CbBuildInfo);
        info->isAvailable = tools::available() ? 1 : 0;
        const std::string_view identity = tools::compilers_identity();
        std::memcpy(info->compilers, identity.data(), std::min(identity.size(), sizeof info->compilers - 1));
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL BdCompileSource(uint32_t compiler, CbToolRun* run, const CbBodySource* bodies) {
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

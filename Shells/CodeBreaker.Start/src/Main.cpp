// CodeBreaker.Start.exe: finds out what computer this is and runs the CodeBreaker built for it.
#include "ProgramChoice.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace {

std::string FindProgramFolder() {
    size_t required = 0;
    CbPlatform_GetProgramFolder(nullptr, 0, &required);
    std::string folder(required, '\0');
    if (required == 0 || CB_FAILED(CbPlatform_GetProgramFolder(folder.data(), folder.size(), &required))) {
        return {};
    }
    folder.pop_back();  // the terminator
    return folder;
}

bool HasProgram(const std::string& folder) {
    size_t required = 0;
    return CbPlatform_FindFiles(folder.c_str(), "codebreaker.exe", 0, nullptr, 0, &required) == CB_STATUS_BUFFER_TOO_SMALL;
}

void PrintComputer(const CbPlatformInfo& computer, const char* build) {
    std::printf("%s (%u.%u.%u), %u-bit, %s processor, %u processors, %u MB of memory\n", GetWindowsName(&computer),
                computer.systemMajor, computer.systemMinor, computer.systemBuild, computer.nativeBits, computer.processor,
                computer.processorCount, static_cast<unsigned>(computer.memoryBytes >> 20));
    std::printf("CodeBreaker's build for it: %s\n", build);
}

// A double-clicked program's console closes as it ends: wait, so that the message can be read.
int Fail(const CbPlatformInfo& computer, const char* message) {
    std::fprintf(stderr, "CodeBreaker: %s\n", message);
    if (computer.ownsConsole != 0) {
        std::fprintf(stderr, "Press Enter to close.\n");
        std::getchar();
    }
    return 1;
}

}  // namespace

int main(int argumentCount, char** arguments) {
    CbPlatformInfo computer{};
    computer.size = sizeof computer;
    if (CB_FAILED(CbPlatform_GetInfo(&computer))) {
        return Fail(computer, "this computer could not be read");
    }
    const CbProgramChoice choice = ChooseProgram(&computer);
    if (choice.folder == nullptr) {
        return Fail(computer, "it runs on Windows XP and later");
    }
    const std::string root = FindProgramFolder() + "\\CodeBreaker";
    std::string build = choice.folder;
    if (!HasProgram(root + "\\" + build) && choice.fallback != nullptr) {
        build = choice.fallback;
    }
    const std::string folder = root + "\\" + build;
    if (argumentCount == 2 && std::strcmp(arguments[1], "--this-computer") == 0) {
        PrintComputer(computer, build.c_str());
        return 0;
    }
    if (!HasProgram(folder)) {
        return Fail(computer, (folder + "\\codebreaker.exe is not there: copy the whole USB folder").c_str());
    }

    const std::string program = folder + "\\codebreaker.exe";
    uint32_t exitCode = 0;
    CbStatus status = CB_STATUS_SUCCESS;
    if (argumentCount > 1) {
        status = CbPlatform_RunProgram(program.c_str(), nullptr, CB_RUN_OWN_ARGUMENTS, &exitCode);
    } else if (choice.window != 0) {
        status = CbPlatform_RunProgram(program.c_str(), nullptr, CB_RUN_DETACHED, nullptr);
    } else {
        PrintComputer(computer, build.c_str());
        // cmd drops the first and the last quote of what follows /k
        const std::string prompt = "/k \"set \"PATH=" + folder + ";%PATH%\"&&codebreaker help\"";
        status = CbPlatform_RunProgram("cmd.exe", prompt.c_str(), 0, &exitCode);
    }
    if (CB_FAILED(status)) {
        return Fail(computer, (program + ": " + CbPlatform_GetStatusName(status)).c_str());
    }
    return static_cast<int>(exitCode);
}

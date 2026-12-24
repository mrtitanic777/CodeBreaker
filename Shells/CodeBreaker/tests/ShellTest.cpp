// CodeBreaker.exe's tests: each command, through RunShell, the code the program runs.
#include "ProcessorCommand.hpp"
#include "Shell.hpp"

#include <cstdio>
#include <sstream>
#include <string>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "ShellTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

int Run(std::vector<std::string> arguments, std::string& out, std::string& errors) {
    std::ostringstream outStream;
    std::ostringstream errorStream;
    int code = Shell::RunShell(arguments, outStream, errorStream);
    out = outStream.str();
    errors = errorStream.str();
    return code;
}

}  // namespace

int main() {
    std::string out;
    std::string errors;
    EXPECT(Run({}, out, errors) == 0);
    EXPECT(out.rfind("\\ ", 0) == 0 && out.find("  ObjectTypes") != std::string::npos);
    EXPECT(out.find("    Directory") != std::string::npos && out.find("ObjectType\n") != std::string::npos);

    EXPECT(Run({"namespace", "\\ObjectTypes", "--depth", "0"}, out, errors) == 0);
    EXPECT(out.rfind("\\ObjectTypes", 0) == 0 && out.find('\n') == out.size() - 1);

    EXPECT(Run({"namespace", "\\Missing"}, out, errors) == 1);
    EXPECT(errors.find("CB_STATUS_OBJECT_NAME_NOT_FOUND") != std::string::npos);

    EXPECT(Run({"drivers"}, out, errors) == 0 && out.rfind("\\Drivers", 0) == 0);
    EXPECT(Run({"open", "NoSuchFile.exe"}, out, errors) == 1 && errors.find("CB_STATUS_FILE_NOT_FOUND") != std::string::npos);
    EXPECT(Run({"open"}, out, errors) == 2);
    EXPECT(Run({"list"}, out, errors) == 2);
    EXPECT(Run({"processors"}, out, errors) == 0 && out.find("z80") != std::string::npos && out.find("x86-64") != std::string::npos);
    EXPECT(Run({"disasm"}, out, errors) == 2);
    EXPECT(Run({"disasm", "NoSuchFile.exe"}, out, errors) == 1 && errors.find("CB_STATUS_FILE_NOT_FOUND") != std::string::npos);
    EXPECT(Shell::ProcessorOf("x86", 16) == "x86-16" && Shell::ProcessorOf("x86", 32) == "x86-32");
    EXPECT(Shell::ProcessorOf("Z80", 16) == "z80" && Shell::ProcessorOf("Nothing", 32).empty());
    EXPECT(Run({"list", "NoSuchDisc.iso"}, out, errors) == 1 && errors.find("CB_STATUS_FILE_NOT_FOUND") != std::string::npos);
    EXPECT(Run({"extract-file", "NoSuchDisc.iso", "A.TXT"}, out, errors) == 2);
    EXPECT(Run({"version"}, out, errors) == 0 && out.find("Core 0.1") != std::string::npos);
    EXPECT(Run({"help"}, out, errors) == 0 && out.find("usage") != std::string::npos);
    EXPECT(Run({"list", "--help"}, out, errors) == 0 && out.find("usage") != std::string::npos);
    for (const char* command : Shell::Commands) {
        Run({command}, out, errors);
        EXPECT(errors.find("unknown command") == std::string::npos);
    }
    EXPECT(Run({"frobnicate"}, out, errors) == 2);
    EXPECT(Run({"namespace", "--depth", "x"}, out, errors) == 2);
    if (failures != 0) {
        std::fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    std::printf("Shell tests passed\n");
    return 0;
}

// Worker.exe's requests: a program opened, its functions in the description's order, and what it refuses.
#include "CbDecompiler.h"
#include "CodeBreaker.h"
#include "WorkerRequests.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "WorkerTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

std::string Answers(const std::string& requests) {
    std::istringstream in(requests);
    std::ostringstream out;
    AnswerRequests(in, out);
    return out.str();
}

}  // namespace

int main() {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "cb_worker_test";
    std::filesystem::create_directories(folder);
    const std::string code = (folder / "code.bin").generic_string(), description = (folder / "description.txt").generic_string();
    // sum(a, b): mov eax,[esp+4]; add eax,[esp+8]; ret -- subtract: the same with sub
    std::ofstream(code, std::ios::binary) << std::string("\x8b\x44\x24\x04\x03\x44\x24\x08\xc3\x8b\x44\x24\x04\x2b\x44\x24\x08\xc3", 18);
    std::ofstream(description) << "arch\tx86:LE:32:default:windows\nbytes\t401000\t" << code
                               << "\t0\t12\nF\t401000\tsum\t0\nF\t401009\tsubtract\t0\n";
    const std::string languages = std::string(CB_TEST_SOURCE_DIR) + "/../../kernel/Core.Decompiler/src/decompile/engine/languages";
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    EXPECT(DcInitialize(languages.c_str(), uint64_t{1} << 30, 60) == CB_STATUS_SUCCESS);

    EXPECT(Answers("decompile 401000\nnonsense\n") == "refused\nrefused\n");
    EXPECT(Answers("open 0 0 " + description + ".none\n") == "refused\n");
    const std::string both = Answers("open 0 0 " + description + "\ndecompile 401009 401000\n");
    EXPECT(both.rfind("opened\nat 401000\ntext ", 0) == 0 && both.find("\nat 401009\ntext ") != std::string::npos && both.ends_with("\ndone\n"));
    EXPECT(both.find("sum") != std::string::npos && both.find("sum") < both.find("subtract"));
    const std::string one = Answers("open 0 0 " + description + "\ndecompile 401009\ndecompile\n");
    EXPECT(one.find("sum") == std::string::npos && one.ends_with("\ndone\ndone\n"));

    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
    std::filesystem::remove_all(folder);
    if (failures != 0) {
        std::fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    std::printf("Worker tests passed\n");
    return 0;
}

// Judge.exe's tests: the store takes a match only from the judge, and anything else from anyone; and the judge has nothing in it that makes a build.
#include "JudgeProgram.hpp"

#include "store/function_store.hpp"
#include "store/judge_seat.hpp"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "JudgeTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

bool Records(cb::store::FunctionStore& store, const char* address, const char* verdict) {
    cb::store::Record record;
    record.addr = address;
    record.sig = "s";
    record.verdict = verdict;
    try {
        store.record("module", "decompile", "1", "profile", record);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// Whether this program, which has all of Judge.exe in it, also has what the decompiler is given its surroundings by. The compiler keeps the name of a
// class with virtual functions in a program that uses it. (the name is put together here, so that this test does not hold it itself)
bool HasMakers(const char* program) {
    std::string name = "Kit";
    name += "Environment";
    std::ifstream file(program, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return bytes.empty() || bytes.find(name) != std::string::npos;
}

}  // namespace

int main(int, char** started) {
#if defined(__MINGW32__)
    (void)started;  // (GCC's linker for Windows takes a source file whole, used or not, so the makers' code is in this judge, never called)
    (void)HasMakers;
#else
    EXPECT(!HasMakers(started[0]));  // (engine/lane_makers.cpp is linked in by a program that calls install_lane_makers)
#endif
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "cb_judge_test";
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
    {
        cb::store::FunctionStore store(folder / "functions.sqlite", folder / "db");
        store.add_module("module", "m.dll", "m.dll", "pe");
        EXPECT(!cb::store::in_judge_seat());
        EXPECT(!Records(store, "1000", "equivalent"));
        EXPECT(!Records(store, "1000", "same"));  // an older spelling of it
        EXPECT(!Records(store, "1000", "consistent"));
        EXPECT(Records(store, "1000", "divergent") && Records(store, "2000", "inconclusive"));
        char program[] = "Judge";
        char* arguments[] = {program, nullptr};
        EXPECT(RunJudge(1, arguments) == 1);  // started by hand: it says what it is for
        EXPECT(cb::store::in_judge_seat());
        EXPECT(Records(store, "1000", "equivalent"));
    }
    std::filesystem::remove_all(folder, ignored);
    if (failures == 0) {
        std::printf("Judge tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}

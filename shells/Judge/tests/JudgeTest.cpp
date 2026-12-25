// Judge.exe's tests: the store takes a match only from the judge, and anything else from anyone.
#include "JudgeProgram.hpp"

#include "store/function_store.hpp"
#include "store/judge_seat.hpp"

#include <cstdio>
#include <exception>
#include <filesystem>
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

}  // namespace

int main() {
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

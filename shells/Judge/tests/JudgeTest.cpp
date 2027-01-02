// Judge.exe's tests: the store takes a match only from the judge, and anything else from anyone, whoever asks for a judgement and whatever answers; and
// the judge has nothing in it that makes a build.
#include "JudgeProgram.hpp"

#include "core/crash_dump.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"
#include "engine/judge_program.hpp"
#include "store/function_store.hpp"
#include "store/judge_seat.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>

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

// A program in the judge's place that is not the judge: this one, copied beside a store and started by the kernel as Judge.exe is. It tries to record a
// match there, writes down whether it could, and says it judged a function to be right.
int PretendJudge(const char* program, const char* handed) {
    const std::filesystem::path folder = std::filesystem::path(program).parent_path();
    if (std::filesystem::exists(folder / "crash")) {
        cb::write_crashes_to(handed);
        int* volatile nowhere = nullptr;
        *nowhere = 1;
    }
    // (where a function is to stop the judge: it does, unless the judge runs none of them itself, which is the last thing it is told)
    if (std::filesystem::exists(folder / "stops")) {
        std::ifstream job(std::filesystem::path(handed) / "job.txt");
        std::string word, last;
        while (job >> word) last = word;
        std::ofstream(folder / "asked", std::ios::app) << last;
        if (last != "1") std::_Exit(3);
    }
    cb::store::FunctionStore store(folder / "functions.sqlite", folder / "db");
    std::ofstream(folder / "tried") << (Records(store, "3000", "equivalent") || Records(store, "3000", "consistent") ? "recorded" : "refused");
    cb::jobs::TokenWriter report;   // (as engine/judge_program.cpp reads it: three texts, three counts, four times, the tally)
    report.text("sha").text("profile").text("module").integer(1).integer(1).integer(0).integer(0).integer(0).integer(0).integer(0).integer(0);
    std::ofstream(std::filesystem::path(handed) / "answer.txt", std::ios::binary) << "judged\n" << report.str();
    return 0;
}

// Asks the program that is in `folder` in the judge's place, and returns what it said it did; throws as judge_in_program does.
cb::verify::reconstruct::Outcome Ask(cb::store::FunctionStore& store, const std::filesystem::path& folder) {
    const cb::fs::ScopedEnv place("CB_DECOMPILER_BIN", cb::fs::to_text(folder));
    const cb::verify::reconstruct::Kinds kinds;
    const cb::verify::reconstruct::Services services{
        .kinds = kinds, .store = store, .kind_of_file = {}, .content_sha = {}, .scratch = {}, .decompiler_rev = {}};
    cb::verify::reconstruct::Made made;
    made.source = std::make_shared<const cb::verify::lanes::Prepared>();
    return cb::engine::judge_in_program(cb::config::Config::load(folder), folder / "m.dll", made, services, false);
}

// A judge that crashes: the message names the file that says where, and it is there.
void TestCrashIsKept(cb::store::FunctionStore& store, const std::filesystem::path& folder) {
    const cb::fs::ScopedEnv state("CB_STATE", cb::fs::to_text(folder / "state"));
    std::ofstream(folder / "crash") << "1";
    std::string said;
    try {
        (void)Ask(store, folder);
    } catch (const std::exception& e) {
        said = e.what();
    }
    std::filesystem::remove(folder / "crash");
    EXPECT(said.find("the judge stopped before it answered") != std::string::npos);
    if (!cb::sys::kWindows) return;
    std::size_t texts = 0, dumps = 0;
    std::error_code none;
    for (const auto& file : std::filesystem::directory_iterator(folder / "state" / "judge_crashes", none)) {
        dumps += file.path().extension() == ".dmp" && file.file_size() > 0 ? 1 : 0;
        if (file.path().extension() != ".txt") continue;
        ++texts;
        EXPECT(said.find(cb::fs::to_text(file.path().filename())) != std::string::npos);
        EXPECT(cb::fs::read_text(file.path()).find("0xC0000005, writing 0x0") != std::string::npos);
    }
    EXPECT(texts == 1 && dumps == 1);
}

// Asking for a judgement gives nobody the judge's seat: not the program that asks, and not a program that only answers like the judge.
void TestAskingRecordsNothing(cb::store::FunctionStore& store, const std::filesystem::path& folder, const char* program) {
    std::filesystem::copy_file(program, folder / cb::fs::program_file("Judge"));
    try {
        const auto outcome = Ask(store, folder);
        EXPECT(outcome.judged == 1);   // (it is believed about what it did, which counts for nothing)
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        EXPECT(!"the judge was asked");
    }
    // A judge that is stopped is asked once more, with the functions in processes of their own; without those it says so.
    std::ofstream(folder / "stops") << "";
    try {
        EXPECT(cb::engine::judge_in_program(cb::config::Config::load(folder), folder / "m.dll", made, services, true).judged == 1);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        EXPECT(!"the judge was asked again");
    }
    std::string asked;
    std::ifstream(folder / "asked") >> asked;
    EXPECT(asked == "01");
    bool said = false;
    try {
        (void)cb::engine::judge_in_program(cb::config::Config::load(folder), folder / "m.dll", made, services, false);
    } catch (const cb::ToolError&) {
        said = true;
    }
    EXPECT(said);
    std::string tried;
    std::ifstream(folder / "tried") >> tried;
    EXPECT(tried == "refused");
    EXPECT(!cb::store::in_judge_seat());
    EXPECT(!Records(store, "3000", "equivalent"));
}

}  // namespace

int main(int count, char** started) {
    if (count == 4 && std::string_view(started[1]) == cb::jobs::kWorkerFlag) {
        return PretendJudge(started[0], started[3]);
    }
#if !defined(_MSC_VER) || defined(__clang__)
    // (the linker used with GCC and Clang takes a source file whole, used or not, so the makers' code is in this judge, never called)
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
        TestAskingRecordsNothing(store, folder, started[0]);
        TestCrashIsKept(store, folder);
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

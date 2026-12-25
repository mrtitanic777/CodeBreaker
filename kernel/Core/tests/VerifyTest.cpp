// Core.dll's Vf functions: the judge started, listened to, stopped and heard. The judge here is this program itself, started again
// (PretendJudge): it judges nothing and only does what the folder's "job" says.
#include "CbVerify.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "VerifyTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

std::filesystem::path PathFrom(const std::string& text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); }

void Write(const std::filesystem::path& file, const std::string& text) { std::ofstream(file, std::ios::binary) << text; }

std::string Read(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// A folder for one judgement, removed at the end.
struct Folder {
    explicit Folder(const char* job)
        : path(std::filesystem::temp_directory_path() / ("cb_core_vf_" + std::to_string(std::random_device{}()))) {
        std::filesystem::create_directories(path);
        Write(path / "job", job);
        text = path.generic_string();
    }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    std::filesystem::path path;
    std::string text;
};

// What one judgement told.
struct Heard {
    std::vector<std::string> steps;
    std::string report;
    std::string reason;
    std::uint32_t exitCode = 0;
    bool stop = false;
};

void CB_CALL OnStep(void* context, std::uint32_t step, std::uint64_t done, std::uint64_t total) {
    static_cast<Heard*>(context)->steps.push_back(std::to_string(step) + " " + std::to_string(done) + " " + std::to_string(total));
}
std::uint32_t CB_CALL WantsStop(void* context) { return static_cast<Heard*>(context)->stop ? 1 : 0; }
void CB_CALL OnReport(void* context, const void* text, std::size_t size) {
    static_cast<Heard*>(context)->report.assign(static_cast<const char*>(text), size);
}

CbStatus Ask(const char* program, const Folder& folder, Heard& heard) {
    CbJudgeRequest request{};
    request.size = sizeof request;
    request.program = program;
    request.folder = folder.text.c_str();
    request.step = OnStep;
    request.stop = WantsStop;
    request.report = OnReport;
    request.context = &heard;
    char reason[64] = "before";
    const CbStatus status = VfAskJudge(&request, reason, sizeof reason);
    heard.reason = reason;
    heard.exitCode = request.exitCode;
    return status;
}

void TestAnswers(const char* judge) {
    const Folder judged("judged");
    Heard heard;
    EXPECT(Ask(judge, judged, heard) == CB_STATUS_SUCCESS);
    EXPECT(heard.report == "12 of 34\nmore" && heard.reason.empty());
    EXPECT((heard.steps == std::vector<std::string>{"1 0 0", "2 0 5000000000", "2 5000000000 5000000000"}));

    const Folder failed("failed");
    Heard why;
    EXPECT(Ask(judge, failed, why) == CB_STATUS_UNSUCCESSFUL);
    EXPECT(why.reason == "no such module" && why.report.empty());

    // (without routines, and without room for a reason)
    CbJudgeRequest bare{};
    bare.size = sizeof bare;
    bare.program = judge;
    bare.folder = failed.text.c_str();
    EXPECT(VfAskJudge(&bare, nullptr, 0) == CB_STATUS_UNSUCCESSFUL);
}

// A judge that dies, one that says nothing and one that says something else have judged nothing.
void TestNoAnswer(const char* judge) {
    const Folder died("died"), silent("silent"), strange("strange");
    Heard heard;
    EXPECT(Ask(judge, died, heard) == CB_STATUS_UNHANDLED_EXCEPTION && heard.exitCode == 9);   // (its answer said "judged")
    EXPECT(Ask(judge, silent, heard) == CB_STATUS_UNHANDLED_EXCEPTION && heard.exitCode == 0);
    EXPECT(Ask(judge, strange, heard) == CB_STATUS_UNHANDLED_EXCEPTION);
    EXPECT(heard.report.empty());
    EXPECT(Ask("no/such/Judge.exe", silent, heard) == CB_STATUS_FILE_NOT_FOUND);
}

void TestStop(const char* judge) {
    const Folder waits("waits");
    Heard heard;
    heard.stop = true;
    EXPECT(Ask(judge, waits, heard) == CB_STATUS_CANCELLED);
}

// Three at once: each waits until all three have begun, so one that waited for another would never end.
void TestAtOnce(const char* judge) {
    const Folder meeting("meets");
    std::atomic<int> judged{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 3; ++i) {
        threads.emplace_back([&, i] {
            const Folder own(("meets " + std::to_string(i) + " " + meeting.text).c_str());
            Heard heard;
            judged += Ask(judge, own, heard) == CB_STATUS_SUCCESS ? 1 : 0;
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    EXPECT(judged == 3);
}

// Waits for `ready`, at most 20 seconds.
template <typename Ready>
bool WaitFor(Ready ready) {
    for (int i = 0; i < 2000; ++i) {
        if (ready()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

}  // namespace

// The judge's side, when this program was started as one: its exit code.
int PretendJudge(const char* work, const char* folderText) {
    const std::filesystem::path folder = PathFrom(folderText);
    const std::string job = Read(folder / "job");
    if (std::string(work) != CB_JUDGE_WORK) {
        return 2;
    }
    if (job == "judged") {
        Write(folder / CB_JUDGE_STEPS_FILE, "1 0 0\n2 0 5000000000\n2 5000000000 5000000000\n2 half");
        Write(folder / CB_JUDGE_ANSWER_FILE, "judged\n12 of 34\nmore");
    } else if (job == "failed") {
        Write(folder / CB_JUDGE_ANSWER_FILE, "failed\nno such module");
    } else if (job == "died") {
        Write(folder / CB_JUDGE_ANSWER_FILE, "judged\nall of it");
        return 9;
    } else if (job == "strange") {
        Write(folder / CB_JUDGE_ANSWER_FILE, "judged all of it\n");
    } else if (job == "waits") {
        const bool told = WaitFor([&] { return std::filesystem::exists(folder / CB_JUDGE_STOP_FILE); });
        Write(folder / CB_JUDGE_ANSWER_FILE, told ? CB_JUDGE_STOPPED : CB_JUDGE_JUDGED);
    } else if (job.starts_with("meets ")) {
        const std::filesystem::path meeting = PathFrom(job.substr(8));
        Write(meeting / job.substr(6, 1), "here");
        const bool all = WaitFor([&] {
            return std::filesystem::exists(meeting / "0") && std::filesystem::exists(meeting / "1") && std::filesystem::exists(meeting / "2");
        });
        Write(folder / CB_JUDGE_ANSWER_FILE, all ? CB_JUDGE_JUDGED : CB_JUDGE_FAILED);
    }
    return 0;
}

int RunVerifyTests(const char* judge) {
    const Folder folder("judged");
    Heard heard;
    EXPECT(Ask(judge, folder, heard) == CB_STATUS_NOT_INITIALIZED);
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    EXPECT(VfAskJudge(nullptr, nullptr, 0) == CB_STATUS_INVALID_PARAMETER);
    EXPECT(Ask(nullptr, folder, heard) == CB_STATUS_INVALID_PARAMETER);
    TestAnswers(judge);
    TestNoAnswer(judge);
    TestStop(judge);
    TestAtOnce(judge);
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
    return failures;
}

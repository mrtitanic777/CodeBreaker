// Core.dll's Vf functions (CbVerify.h). All that is known of a judgement is on the stack of the call that asks for it.
#include "CbVerify.h"
#include "ExportGate.hpp"

#include "core/fs.hpp"
#include "core/parts.hpp"
#include "core/process.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

namespace {

constexpr auto ListenEvery = std::chrono::milliseconds(100);

void Tell(std::string_view why, char* reason, size_t reasonSize) {
    if (reason != nullptr && reasonSize != 0) {
        const size_t length = std::min(why.size(), reasonSize - 1);
        std::memcpy(reason, why.data(), length);
        reason[length] = '\0';
    }
}

// Reads the judge's steps as it writes them and passes them on; asks it to stop.
class JudgeListener {
public:
    JudgeListener(const std::filesystem::path& folder, const CbJudgeRequest& request)
        : folder_(folder), request_(request), thread_([this] { Listen(); }) {}
    ~JudgeListener() {
        {
            const std::lock_guard hold(lock_);
            done_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    JudgeListener(const JudgeListener&) = delete;
    JudgeListener& operator=(const JudgeListener&) = delete;

private:
    // (an exception here ends the listening, not the process: the judge's answer still comes)
    void Listen() noexcept {
        try {
            for (bool last = false; !last;) {
                {
                    std::unique_lock hold(lock_);
                    last = wake_.wait_for(hold, ListenEvery, [&] { return done_; });
                }
                PassOnSteps();
                if (!stopping_ && !last && request_.stop != nullptr && request_.stop(request_.context) != 0) {
                    stopping_ = true;
                    cb::fs::write_text(folder_ / CB_JUDGE_STOP_FILE, "");
                }
            }
        } catch (const std::exception&) {
        }
    }

    // The lines written since; one still being written is left for the next time.
    void PassOnSteps() {
        std::ifstream in(folder_ / CB_JUDGE_STEPS_FILE, std::ios::binary);
        in.seekg(static_cast<std::streamoff>(read_));
        for (std::string line; std::getline(in, line) && !in.eof();) {
            read_ += line.size() + 1;
            std::istringstream words(line);
            std::uint32_t step = 0;
            std::uint64_t done = 0, total = 0;
            if (words >> step >> done >> total && request_.step != nullptr) {
                request_.step(request_.context, step, done, total);
            }
        }
    }

    const std::filesystem::path folder_;
    const CbJudgeRequest& request_;
    std::mutex lock_;
    std::condition_variable wake_;
    bool done_ = false;
    bool stopping_ = false;    // (this and read_: the thread's alone)
    std::uint64_t read_ = 0;
    std::thread thread_;       // (last: it uses the others)
};

CbStatus AskJudge(CbJudgeRequest& request, char* reason, size_t reasonSize) {
    const std::filesystem::path folder = cb::fs::from_text(request.folder);
    std::error_code ignored;
    if (!cb::parts::is_there(cb::fs::from_text(request.program))) {
        return CB_STATUS_FILE_NOT_FOUND;
    }
    cb::process::ProcessSpec spec;
    spec.argv = {request.program, CB_JUDGE_FLAG, CB_JUDGE_WORK, request.folder};
    spec.out = cb::process::Capture::Discard;
    spec.err = cb::process::Capture::Inherit;
    {
        const JudgeListener listener(folder, request);
        request.exitCode = cb::process::run(spec).exit_code;
    }
    const std::filesystem::path file = folder / CB_JUDGE_ANSWER_FILE;
    if (request.exitCode != 0 || !std::filesystem::is_regular_file(file, ignored)) {
        return CB_STATUS_UNHANDLED_EXCEPTION;
    }
    const std::string answer = cb::fs::read_text(file);
    const size_t end = std::min(answer.find('\n'), answer.size());
    const std::string_view word = std::string_view(answer).substr(0, end);
    const std::string_view rest = std::string_view(answer).substr(std::min(end + 1, answer.size()));
    if (word == CB_JUDGE_JUDGED) {
        if (request.report != nullptr) {
            request.report(request.context, rest.data(), rest.size());
        }
        return CB_STATUS_SUCCESS;
    }
    if (word == CB_JUDGE_STOPPED) {
        return CB_STATUS_CANCELLED;
    }
    if (word == CB_JUDGE_FAILED) {
        Tell(rest, reason, reasonSize);
        return CB_STATUS_UNSUCCESSFUL;
    }
    return CB_STATUS_UNHANDLED_EXCEPTION;
}

}  // namespace

extern "C" CbStatus CB_CALL VfAskJudge(CbJudgeRequest* request, char* reason, size_t reasonSize) {
    Tell("", reason, reasonSize);
    if (request == nullptr || request->size != sizeof(CbJudgeRequest) || request->program == nullptr ||
        request->folder == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    request->exitCode = 0;
    return Core::WithManager([&](Core::ObjectManager&) -> CbStatus {
        try {
            return AskJudge(*request, reason, reasonSize);
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception& e) {
            Tell(e.what(), reason, reasonSize);
            return CB_STATUS_IO_ERROR;
        }
    });
}

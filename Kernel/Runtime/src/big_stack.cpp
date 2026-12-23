#include "core/big_stack.hpp"

#include <exception>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace cb::detail {

namespace {

struct Job {
    const std::function<void()>* work = nullptr;
    std::exception_ptr error;
#ifdef _WIN32
    LPVOID caller = nullptr;   // the fiber to go back to when the work ends
#endif

    void run() noexcept {
        try {
            (*work)();
        } catch (...) {
            error = std::current_exception();
        }
    }
};

}  // namespace

#ifdef _WIN32

namespace {

VOID CALLBACK fiber_main(LPVOID param) {
    Job* job = static_cast<Job*>(param);
    job->run();
    SwitchToFiber(job->caller);   // (a fiber's function must not return: that would end the thread; the caller deletes this fiber)
}

}  // namespace

void run_on_big_stack_impl(const std::function<void()>& work, std::size_t stack_bytes) {
    Job job;
    job.work = &work;

    bool converted = false;
    LPVOID me = nullptr;
#ifdef _WIN64
    const bool already = IsThreadAFiber() != FALSE;
#else   // (Windows XP has no IsThreadAFiber: a thread that is no fiber has this mark, or nothing, in the fiber's place)
    const bool already = GetCurrentFiber() != nullptr && GetCurrentFiber() != reinterpret_cast<LPVOID>(0x1E00);
#endif
    if (already) {
        me = GetCurrentFiber();
    } else {
        me = ConvertThreadToFiber(nullptr);
        converted = me != nullptr;
    }
    LPVOID big = nullptr;
    if (me) big = CreateFiberEx(std::size_t{1} << 20, stack_bytes, FIBER_FLAG_FLOAT_SWITCH, fiber_main, &job);
    if (!big) {   // no fiber to be had: the work runs here, on the caller's own stack
        if (converted) ConvertFiberToThread();
        work();
        return;
    }
    job.caller = me;
    SwitchToFiber(big);
    DeleteFiber(big);   // (it is suspended in its last switch, not running: safe to delete)
    if (converted) ConvertFiberToThread();
    if (job.error) std::rethrow_exception(job.error);
}

#else

namespace {

void* thread_main(void* param) {
    static_cast<Job*>(param)->run();
    return nullptr;
}

}  // namespace

void run_on_big_stack_impl(const std::function<void()>& work, std::size_t stack_bytes) {
    Job job;
    job.work = &work;

    pthread_attr_t attr;
    bool started = false;
    pthread_t thread;
    if (pthread_attr_init(&attr) == 0) {
        if (pthread_attr_setstacksize(&attr, stack_bytes) == 0)
            started = pthread_create(&thread, &attr, thread_main, &job) == 0;
        pthread_attr_destroy(&attr);
    }
    if (!started) {   // no big thread to be had: the work runs here
        work();
        return;
    }
    pthread_join(thread, nullptr);
    if (job.error) std::rethrow_exception(job.error);
}

#endif

}  // namespace cb::detail

// core/big_stack.hpp -- run a piece of work on a stack far larger than a thread's own.
//
// The translator's writers recurse as deeply as the trees they write, and a default thread stack (1 MB on Windows) is too small
// for the deepest ones. `run_on_big_stack` runs the work on a 512 MB stack (reserved, committed as it is used) and gives back
// what the work returned, or throws what it threw: the caller sees an ordinary call.
//
// On Windows the work runs on a fiber made for the call and deleted when it ends; a thread that was not yet a fiber is
// converted for the call and converted back after it, and a thread that already is one (also the call made from inside another
// run_on_big_stack) is left as it was. On other systems the work runs on a thread made with the large stack, which the call
// waits for; should that thread not start, the work runs on the caller's own stack.
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>

namespace cb {

inline constexpr std::size_t kBigStackBytes = std::size_t{512} << 20;

namespace detail {
// Runs `work` on the big stack; an exception it throws is rethrown here.
void run_on_big_stack_impl(const std::function<void()>& work, std::size_t stack_bytes);
}  // namespace detail

template <class F>
auto run_on_big_stack(F&& work, std::size_t stack_bytes = kBigStackBytes) -> std::invoke_result_t<F&> {
    using R = std::invoke_result_t<F&>;
    if constexpr (std::is_void_v<R>) {
        detail::run_on_big_stack_impl([&] { work(); }, stack_bytes);
    } else {
        std::optional<R> result;
        detail::run_on_big_stack_impl([&] { result.emplace(work()); }, stack_bytes);
        return std::move(*result);
    }
}

}  // namespace cb

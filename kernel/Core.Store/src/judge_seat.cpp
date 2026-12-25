#include "store/judge_seat.hpp"

#include <atomic>

namespace cb::store {
namespace {
std::atomic<bool> g_seated{false};
}

void take_judge_seat() { g_seated = true; }
bool in_judge_seat() { return g_seated; }

}  // namespace cb::store

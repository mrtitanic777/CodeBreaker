// Where a translation unit's names, types, declarations and trees live: made one by one, gone all at once. They point at each other freely.
#pragma once

#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cb::build::front {

// A name or a text that is there once: two that are equal have the same address.
using Name = const std::string*;

class Arena {
public:
    Arena() = default;
    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;
    // (the last made goes first)
    ~Arena() {
        while (!made_.empty()) made_.pop_back();
    }

    template <class T, class... Args>
    T* make(Args&&... args) {
        auto owned = std::make_unique<Owned<T>>(std::forward<Args>(args)...);
        T* const made = &owned->value;
        made_.push_back(std::move(owned));
        return made;
    }

    Name name(std::string_view text) { return &*names_.emplace(text).first; }

private:
    struct Any {
        virtual ~Any() = default;
    };
    template <class T>
    struct Owned final : Any {
        template <class... Args>
        explicit Owned(Args&&... args) : value(std::forward<Args>(args)...) {}
        T value;
    };

    std::deque<std::unique_ptr<Any>> made_;
    std::unordered_set<std::string> names_;   // (its elements stay where they are)
};

// What a node of a kind is, or a null pointer when it is of another. Each class names its kinds with `static bool is(Kind)`.
template <class T, class Base>
T* as(Base* node) {
    return node != nullptr && T::is(node->kind) ? static_cast<T*>(node) : nullptr;
}
template <class T, class Base>
const T* as(const Base* node) {
    return node != nullptr && T::is(node->kind) ? static_cast<const T*>(node) : nullptr;
}

}  // namespace cb::build::front

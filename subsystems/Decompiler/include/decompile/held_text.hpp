// decompile/held_text.hpp -- a function's text (its C and its document) held until all of a program's are there.
//
// They are some 20 KB each and a large DLL has thousands. On a computer with little memory (core/parallel.hpp) each is held deflated, and is text only
// while it is worked on.
#pragma once

#include <cstddef>
#include <string>

#include "core/bytes.hpp"

namespace cb::decompile {

class HeldText {
public:
    HeldText() = default;
    explicit HeldText(std::string text);                   // deflated as the computer asks for
    HeldText(std::string text, bool deflated);

    std::string text() const;
    std::string take();                                    // the text, and nothing is held any more
    std::size_t size() const { return size_; }             // of the text
    std::size_t held() const { return plain_.size() + deflated_.size(); }
    bool empty() const { return size_ == 0; }

private:
    std::string plain_;
    Bytes deflated_;
    std::size_t size_ = 0;
};

}  // namespace cb::decompile

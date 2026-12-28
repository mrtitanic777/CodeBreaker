// decompile/held_text.cpp -- see held_text.hpp.
#include "decompile/held_text.hpp"

#include <utility>

#include "core/error.hpp"
#include "core/parallel.hpp"
#include "formats/deflate.hpp"

namespace cb::decompile {

namespace {
constexpr std::size_t kSmall = 512;   // (not worth it)
}

HeldText::HeldText(std::string text) : HeldText(std::move(text), parallel::little_memory()) {}

HeldText::HeldText(std::string text, bool deflated) : size_(text.size()) {
    if (!deflated || size_ < kSmall) {
        plain_ = std::move(text);
        return;
    }
    deflated_ = formats::deflate::compress(as_bytes(text), 1);
}

std::string HeldText::text() const {
    if (deflated_.empty()) return plain_;
    const formats::deflate::Inflated whole = formats::deflate::inflate_exact(deflated_, size_);
    if (whole.data.size() != size_) throw FormatError("held text", 0, "it does not inflate to what it was");
    return std::string(as_text(whole.data));
}

std::string HeldText::take() {
    std::string out = deflated_.empty() ? std::move(plain_) : text();
    *this = HeldText();
    return out;
}

}  // namespace cb::decompile

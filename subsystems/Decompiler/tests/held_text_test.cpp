// decompile/held_text.hpp: what is held comes back as it was, deflated or not, and small where it was asked to be.
#include "decompile/held_text.hpp"

#include <string>

#include "core/testing.hpp"

using cb::decompile::HeldText;

CB_TEST("decompile.held_text.comes_back_as_it_was", [] {
    std::string source;
    for (int i = 0; i < 2000; ++i) source += "    local_" + std::to_string(i) + " = sub_401000(param_1, " + std::to_string(i * 7) + ");\n";
    source += '\0';
    for (const bool deflated : {false, true})
        for (const std::string& text : {std::string(), std::string("int f(void);\n"), source}) {
            HeldText held(text, deflated);
            CB_CHECK(held.size() == text.size() && held.empty() == text.empty());
            CB_CHECK(held.text() == text);
            if (deflated && text.size() > 10000) CB_CHECK(held.held() * 4 < text.size());
            HeldText moved = std::move(held);
            CB_CHECK(moved.take() == text);
            CB_CHECK(moved.empty() && moved.held() == 0 && moved.text().empty());
        }
});

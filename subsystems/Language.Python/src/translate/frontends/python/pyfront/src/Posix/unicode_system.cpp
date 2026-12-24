// unicode_system.cpp -- elsewhere: no tables; the callers fall back on their own rules.
#include "translate/frontends/python/pyfront/src/unicode.hpp"
#include "translate/frontends/python/pyfront/src/unicode_system.hpp"

namespace pyfront::uni {

bool available() {
    return false;
}

bool lookup_name(std::string_view name, uint32_t& cp) {
    (void)name; (void)cp;
    return false;
}

int printable(uint32_t cp) {
    (void)cp;
    return -1;
}

int xid_start(uint32_t cp) {
    (void)cp;
    return -1;
}

int xid_continue(uint32_t cp) {
    (void)cp;
    return -1;
}

bool nfkc(std::string_view utf8, std::string& out) {
    out.assign(utf8);
    return false;
}

bool page_to_utf8(const std::string&, std::string_view, std::string&) { return false; }

}  // namespace pyfront::uni

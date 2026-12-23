// unicode.cpp -- see unicode.hpp. What the system's Unicode tables and code pages answer is in Windows/ and Posix/.
#include "translate/frontends/python/pyfront/src/unicode.hpp"

#include <cctype>

#include "translate/frontends/python/pyfront/src/unicode_system.hpp"

namespace pyfront::uni {

void encode(std::string& out, uint32_t cp) {
    if (cp < 0x80) out.push_back((char)cp);
    else if (cp < 0x800) { out.push_back((char)(0xC0 | (cp >> 6))); out.push_back((char)(0x80 | (cp & 0x3F))); }
    else if (cp < 0x10000) { out.push_back((char)(0xE0 | (cp >> 12))); out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F))); }
    else { out.push_back((char)(0xF0 | (cp >> 18))); out.push_back((char)(0x80 | ((cp >> 12) & 0x3F))); out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F))); }
}

bool to_utf8(std::string_view encoding, std::string_view bytes, std::string& out) {
    std::string key;
    for (char c : encoding)
        if (std::isalnum((unsigned char)c)) key.push_back((char)std::tolower((unsigned char)c));
    if (key == "latin1" || key == "iso88591" || key == "isolatin1" || key == "l1" || key == "8859" || key == "cp819") {
        out.clear();
        for (char c : bytes) encode(out, (unsigned char)c);
        return true;
    }
    if (key == "utf8" || key == "utf8sig") { out.assign(bytes); return true; }
    return page_to_utf8(key, bytes, out);
}

}  // namespace pyfront::uni

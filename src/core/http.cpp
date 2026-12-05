// core/http.cpp -- what http::get is on every system (the request itself: http_win.cpp, http_posix.cpp).
#include "core/http.hpp"

#include <algorithm>
#include <cctype>

#include "core/fs.hpp"

namespace cb::http {

bool is_http_url(std::string_view text) {
    auto starts = [&](std::string_view p) {
        return text.size() >= p.size() &&
               std::equal(p.begin(), p.end(), text.begin(), [](char a, char b) { return a == static_cast<char>(std::tolower(static_cast<unsigned char>(b))); });
    };
    return starts("http://") || starts("https://");
}

void get_to_file(std::string_view url, const std::filesystem::path& file, const Options& options) {
    const Bytes body = get(url, options);
    cb::fs::write_file_atomic(file, body);
}

}  // namespace cb::http

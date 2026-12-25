// cb-unity: alone
// build/host/Posix/host_library.cpp -- see host_library.hpp.
#include "build/host/Posix/host_library.hpp"

#undef long
#undef qsort

#include <dirent.h>
#include <fnmatch.h>

#include "core/env.hpp"

// ---- sorting -----------------------------------------------------------------------------------------------------------------------------

namespace {

// The order Windows' qsort leaves equal elements in follows from its algorithm, so this is that algorithm: a quicksort that takes the middle
// element of first, middle and last (put in order first) as its pivot, sorts parts of up to eight by moving the largest to the end, and does
// the larger part later.
class Sorter {
public:
    Sorter(std::size_t size, int (*compare)(const void*, const void*)) : size_(size), compare_(compare) {}

    void sort(char* low, char* high) const {
        struct Part {
            char* low;
            char* high;
        };
        std::vector<Part> later;
        for (;;) {
            const std::size_t count = static_cast<std::size_t>(high - low) / size_ + 1;
            if (count <= 8) {
                sort_few(low, high);
            } else {
                char* middle = low + (count / 2) * size_;
                if (more(low, middle)) swap(low, middle);
                if (more(low, high)) swap(low, high);
                if (more(middle, high)) swap(middle, high);
                char* up = low;
                char* down = high;
                for (;;) {
                    if (middle > up) {
                        do up += size_;
                        while (up < middle && !more(up, middle));
                    }
                    if (middle <= up) {
                        do up += size_;
                        while (up <= high && !more(up, middle));
                    }
                    do down -= size_;
                    while (down > middle && more(down, middle));
                    if (down < up) break;
                    swap(up, down);
                    if (middle == down) middle = up;
                }
                // (what equals the pivot needs no more sorting)
                down += size_;
                if (middle < down) {
                    do down -= size_;
                    while (down > middle && compare_(down, middle) == 0);
                }
                if (middle >= down) {
                    do down -= size_;
                    while (down > low && compare_(down, middle) == 0);
                }
                if (down - low >= high - up) {
                    if (low < down) later.push_back({low, down});
                    if (up < high) {
                        low = up;
                        continue;
                    }
                } else {
                    if (up < high) later.push_back({up, high});
                    if (low < down) {
                        high = down;
                        continue;
                    }
                }
            }
            if (later.empty()) return;
            low = later.back().low;
            high = later.back().high;
            later.pop_back();
        }
    }

private:
    bool more(const char* a, const char* b) const { return compare_(a, b) > 0; }
    void swap(char* a, char* b) const {
        if (a != b) std::swap_ranges(a, a + size_, b);
    }
    void sort_few(char* low, char* high) const {
        for (; high > low; high -= size_) {
            char* largest = low;
            for (char* p = low + size_; p <= high; p += size_)
                if (more(p, largest)) largest = p;
            swap(largest, high);
        }
    }

    std::size_t size_;
    int (*compare_)(const void*, const void*);
};

// ---- text files --------------------------------------------------------------------------------------------------------------------------

ssize_t write_lines(void* cookie, const char* data, std::size_t size) {
    std::string out;
    out.reserve(size + size / 16);
    for (std::size_t i = 0; i < size; ++i) {
        if (data[i] == '\n') out += '\r';
        out += data[i];
    }
    return std::fwrite(out.data(), 1, out.size(), static_cast<std::FILE*>(cookie)) == out.size() ? static_cast<ssize_t>(size) : 0;
}

int close_lines(void* cookie) { return std::fclose(static_cast<std::FILE*>(cookie)); }

}  // namespace

void cb_host_qsort(void* base, size_t count, size_t size, int (*compare)(const void*, const void*)) {
    if (count < 2 || size == 0) return;
    char* low = static_cast<char*>(base);
    Sorter(size, compare).sort(low, low + (count - 1) * size);
}

FILE* cb_host_fopen_text(const char* name) {
    std::FILE* file = std::fopen(name, "wb");
    if (file == nullptr) return nullptr;
    cookie_io_functions_t calls{};
    calls.write = &write_lines;
    calls.close = &close_lines;
    std::FILE* lines = fopencookie(file, "w", calls);
    if (lines == nullptr) std::fclose(file);
    return lines;
}

std::vector<std::string> cb_host_files_matching(const std::string& pattern) {
    const std::size_t slash = pattern.rfind('/');
    const std::string folder = slash == std::string::npos ? "." : pattern.substr(0, slash + 1);
    std::string last = slash == std::string::npos ? pattern : pattern.substr(slash + 1);
    if (last == "*.*") last = "*";   // (every name, also one without a dot)
    std::vector<std::string> names;
    DIR* dir = ::opendir(folder.c_str());
    if (dir == nullptr) return names;
    while (const dirent* entry = ::readdir(dir)) {
        const std::string name = entry->d_name;
        struct stat about{};
        if (name.starts_with('.') || ::fnmatch(last.c_str(), name.c_str(), FNM_CASEFOLD | FNM_NOESCAPE) != 0) continue;
        if (::stat((folder + "/" + name).c_str(), &about) == 0 && S_ISREG(about.st_mode)) names.push_back(name);
    }
    ::closedir(dir);
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                            [](unsigned char x, unsigned char y) { return std::toupper(x) < std::toupper(y); });
    });
    return names;
}

// ---- the rest ----------------------------------------------------------------------------------------------------------------------------

std::string cb_host_program() {
    std::error_code ec;
    return std::filesystem::read_symlink("/proc/self/exe", ec).string();
}

off_t filelength(int file) {
    struct stat about{};
    return ::fstat(file, &about) == 0 ? about.st_size : -1;
}

void _makepath(char* path, const char* drive, const char* dir, const char* name, const char* extension) {
    std::string out;
    if (drive != nullptr && drive[0] != '\0') {
        out += drive[0];
        out += ':';
    }
    if (dir != nullptr && dir[0] != '\0') {
        out += dir;
        if (out.back() != '\\' && out.back() != '/') out += '\\';
    }
    if (name != nullptr) out += name;
    if (extension != nullptr && extension[0] != '\0') {
        if (extension[0] != '.') out += '.';
        out += extension;
    }
    if (out.size() >= _MAX_PATH) out.clear();
    std::memcpy(path, out.c_str(), out.size() + 1);
}

char* _fullpath(char* buffer, const char* path, size_t size) {
    std::error_code ec;
    std::string whole = std::filesystem::absolute(path, ec).lexically_normal().string();
    std::replace(whole.begin(), whole.end(), '/', '\\');   // (as every name the tools make)
    if (ec || buffer == nullptr || whole.size() + 1 > size) return nullptr;
    std::memcpy(buffer, whole.c_str(), whole.size() + 1);
    return buffer;
}

void _searchenv(const char* name, const char* variable, char* buffer) {
    buffer[0] = '\0';
    if (::access(name, F_OK) == 0) {
        if (_fullpath(buffer, name, _MAX_PATH) == nullptr) buffer[0] = '\0';
        return;
    }
    const std::string list = cb::env::inherited(variable).value_or("");
    for (std::string_view rest = list; !rest.empty();) {
        const std::size_t end = std::min(rest.find(':'), rest.size());
        const std::string candidate = std::string(rest.substr(0, end)) + "/" + name;
        if (candidate.size() < _MAX_PATH && ::access(candidate.c_str(), F_OK) == 0) {
            std::memcpy(buffer, candidate.c_str(), candidate.size() + 1);
            return;
        }
        rest.remove_prefix(std::min(end + 1, rest.size()));
    }
}

int _heapshrink() { return 0; }

int getch() { return std::getchar(); }

int spawnlp(int, const char*, const char*, ...) {
    errno = ENOENT;
    return -1;
}

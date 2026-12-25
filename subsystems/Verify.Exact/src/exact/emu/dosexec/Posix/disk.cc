// Posix/disk.cc -- disk.h elsewhere: a host path is POSIX's, and a DOS name is found as DOS finds it, without regard to case.
#include "exact/emu/dosexec/disk.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <sys/stat.h>
#include <unistd.h>

namespace cbd {

// UTF-8 to wide text (wchar_t is a code point here).
static std::wstring wide(const std::string &s) {
    std::wstring out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int extra = c < 0x80 ? 0 : c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        uint32_t cp = extra == 0 ? c : c & (0x3Fu >> extra);
        for (int k = 1; k <= extra && i + size_t(k) < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + size_t(k)]) & 0x3Fu);
        out.push_back(wchar_t(cp));
        i += size_t(extra) + 1;
    }
    return out;
}

static std::filesystem::path host(const std::wstring &p) { return std::filesystem::path(utf8(p)); }

std::wstring abspath(const std::wstring &p) {
    // posixpath.abspath: normpath(join(cwd, p))
    std::error_code ec;
    std::filesystem::path a = std::filesystem::absolute(host(p.empty() ? L"." : p), ec).lexically_normal();
    std::string s = a.string();
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return wide(s);
}

// `name` in the folder as DOS finds it: the entry of that name whatever its case (the name itself when there is none,
// or when two differ only in case and one of them is the name).
static std::wstring existing_case(const std::wstring &folder, const std::wstring &name) {
    std::error_code ec;
    if (std::filesystem::exists(host(folder) / utf8(name), ec)) return name;
    std::wstring lower = name;
    for (auto &c : lower) c = simple_lower(c);
    for (std::filesystem::directory_iterator it(host(folder), ec), end; !ec && it != end; it.increment(ec)) {
        std::wstring entry = wide(it->path().filename().string()), entry_lower = entry;
        for (auto &c : entry_lower) c = simple_lower(c);
        if (entry_lower == lower) return entry;
    }
    return name;
}

std::wstring path_join(const std::wstring &a, const std::vector<std::wstring> &parts) {
    // posixpath.join for parts without a separator in them (what hostpath gives it), each part as DOS finds it
    std::wstring out = a;
    for (const auto &b : parts) {
        const std::wstring part = existing_case(out.empty() ? L"." : out, b);
        if (!out.empty() && out.back() != L'/') out += L'/';
        out += part;
    }
    return out;
}

PyErr last_error(const std::wstring &filename) { return errno_error(errno, filename); }

bool disk_isfile(const std::wstring &p) {
    struct stat st;
    return ::stat(utf8(p).c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool disk_stat(const std::wstring &p, int64_t &size, uint64_t &mtime) {
    struct stat st;
    if (::stat(utf8(p).c_str(), &st) != 0)
        return false;
    size = int64_t(st.st_size);
    mtime = uint64_t(st.st_mtim.tv_sec) * 1000000000u + uint64_t(st.st_mtim.tv_nsec);
    return true;
}

int64_t disk_getsize(const std::wstring &p) {
    int64_t size;
    uint64_t mt;
    if (!disk_stat(p, size, mt))
        throw last_error(p);
    return size;
}

void disk_remove(const std::wstring &p) {
    if (::unlink(utf8(p).c_str()) != 0)
        throw last_error(p);
}

void disk_replace(const std::wstring &a, const std::wstring &b) {
    if (::rename(utf8(a).c_str(), utf8(b).c_str()) != 0)
        throw last_error(a);
}

int sys_read(int fd, void *b, size_t n) { return int(::read(fd, b, n)); }
int sys_write(int fd, const void *b, size_t n) { return int(::write(fd, b, n)); }
int64_t sys_seek(int fd, int64_t off, int whence) { return int64_t(::lseek(fd, off_t(off), whence)); }
int64_t sys_tell(int fd) { return int64_t(::lseek(fd, 0, SEEK_CUR)); }
int sys_truncate(int fd, int64_t size) { return ::ftruncate(fd, off_t(size)) == 0 ? 0 : errno; }
void sys_close(int fd) { ::close(fd); }
int sys_open(const std::wstring &p, int flags, int &fd) {
    fd = ::open(utf8(p).c_str(), flags | O_CLOEXEC, 0666);
    return fd < 0 ? errno : 0;
}

}  // namespace cbd

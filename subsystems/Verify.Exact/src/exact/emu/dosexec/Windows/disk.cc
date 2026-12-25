// Windows/disk.cc -- disk.h on Windows.
#include "exact/emu/dosexec/disk.h"

#include <cerrno>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#ifdef _MSC_VER
#pragma warning(disable : 4996)   // (_wsopen: Windows XP's C runtime has none of the _s functions MSVC wants in their place)
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace cbd {

std::wstring abspath(const std::wstring &p) {
    if (p.empty())
        return abspath(L".");
    DWORD n = GetFullPathNameW(p.c_str(), 0, nullptr, nullptr);
    if (!n)
        return p;
    std::wstring out(n, L'\0');
    DWORD m = GetFullPathNameW(p.c_str(), n, &out[0], nullptr);
    out.resize(m);
    return out;
}

std::wstring path_join(const std::wstring &a, const std::vector<std::wstring> &parts) {
    // ntpath.join for parts without a separator in them (what hostpath gives it)
    std::wstring rdrive = drive_of(a), rpath = a.substr(rdrive.size());
    for (const auto &b : parts) {
        std::wstring bdrive = drive_of(b), bpath = b.substr(bdrive.size());
        if (!bdrive.empty() && normcase(bdrive) != normcase(rdrive)) {
            rdrive = bdrive;
            rpath = bpath;
            continue;
        }
        if (!bdrive.empty())
            rdrive = bdrive;
        if (!rpath.empty() && !is_sep(rpath.back()))
            rpath += L'\\';
        rpath += bpath;
    }
    if (!rpath.empty() && !is_sep(rpath[0]) && !rdrive.empty() && rdrive.back() != L':')
        return rdrive + L"\\" + rpath;
    return rdrive + rpath;
}

static PyErr win_error(DWORD w, const std::wstring &filename) {
    wchar_t *buf = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, w, 0, (LPWSTR)&buf, 0, nullptr);
    std::wstring m = buf ? buf : L"";
    if (buf) LocalFree(buf);
    while (!m.empty() && (m.back() == L'\r' || m.back() == L'\n' || m.back() == L' ' || m.back() == L'.'))
        m.pop_back();
    return PyErr{CBD_OS, -int(w), utf8(m), filename};
}

bool disk_isfile(const std::wstring &p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_DEVICE);
}

bool disk_stat(const std::wstring &p, int64_t &size, uint64_t &mtime) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d))
        return false;
    size = (int64_t(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
    mtime = (uint64_t(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
    return true;
}

int64_t disk_getsize(const std::wstring &p) {
    int64_t size;
    uint64_t mt;
    if (!disk_stat(p, size, mt))
        throw win_error(GetLastError(), p);
    return size;
}

void disk_remove(const std::wstring &p) {
    if (!DeleteFileW(p.c_str()))
        throw win_error(GetLastError(), p);
}

void disk_replace(const std::wstring &a, const std::wstring &b) {
    if (!MoveFileExW(a.c_str(), b.c_str(), MOVEFILE_REPLACE_EXISTING))
        throw win_error(GetLastError(), a);
}

PyErr last_error(const std::wstring &filename) { return win_error(GetLastError(), filename); }

int sys_read(int fd, void *b, size_t n) { return _read(fd, b, unsigned(n)); }
int sys_write(int fd, const void *b, size_t n) { return _write(fd, b, unsigned(n)); }
int64_t sys_seek(int fd, int64_t off, int whence) { return _lseeki64(fd, off, whence); }
int64_t sys_tell(int fd) { return _telli64(fd); }
int sys_truncate(int fd, int64_t size) { return _chsize_s(fd, size); }   // (0, or the error)
void sys_close(int fd) { _close(fd); }
int sys_open(const std::wstring &p, int flags, int &fd) {   // (0, or the error)
    fd = _wsopen(p.c_str(), flags | _O_BINARY | _O_NOINHERIT, _SH_DENYNO, _S_IREAD | _S_IWRITE);
    return fd < 0 ? errno : 0;
}

}  // namespace cbd

// What a path that starts with \\?\ is, asked in a way every Windows answers. The C++ library's file questions (is_regular_file,
// file_size, last_write_time ...) are the C runtime's _wstat64, and Windows XP's refuses any path with a '?' in it: there every file
// asked for by its long path "does not exist". This stands in the runtime's place (the linker's --wrap, see CbBuildSettings.cmake)
// and answers for those paths itself; every other path is still the runtime's.
#include <sys/stat.h>
#include <windows.h>

#include <cerrno>
#include <cwchar>
#include <cwctype>
#include <initializer_list>

namespace {

using Stat = int(__cdecl*)(const wchar_t*, struct _stat64*);

long long seconds(const FILETIME& t) {
    const auto ticks = static_cast<long long>(static_cast<unsigned long long>(t.dwHighDateTime) << 32 | t.dwLowDateTime);
    return ticks == 0 ? 0 : (ticks - 116444736000000000LL) / 10000000;
}

bool is_program(const wchar_t* path) {
    const wchar_t* const dot = std::wcsrchr(path, L'.');
    if (dot == nullptr) return false;
    for (const wchar_t* e : {L".exe", L".com", L".bat", L".cmd"}) {
        if (_wcsicmp(dot, e) == 0) return true;
    }
    return false;
}

}   // namespace

extern "C" {

extern Stat __real__imp___wstat64;

static int __cdecl cb_wstat64(const wchar_t* path, struct _stat64* out) {
    if (path == nullptr || std::wcsncmp(path, LR"(\\?\)", 4) != 0) return __real__imp___wstat64(path, out);
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &d) == 0) {
        switch (GetLastError()) {
            case ERROR_ACCESS_DENIED:
            case ERROR_SHARING_VIOLATION: errno = EACCES; break;
            default: errno = ENOENT;
        }
        return -1;
    }
    *out = {};
    const bool folder = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    int mode = folder ? _S_IFDIR | _S_IEXEC : _S_IFREG | (is_program(path) ? _S_IEXEC : 0);
    mode |= _S_IREAD | ((d.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0 ? 0 : _S_IWRITE);
    out->st_mode = static_cast<unsigned short>(mode | (mode & 0700) >> 3 | (mode & 0700) >> 6);
    out->st_nlink = 1;
    out->st_dev = out->st_rdev = static_cast<_dev_t>(std::iswalpha(path[4]) != 0 && path[5] == L':' ? std::towupper(path[4]) - L'A' : 0);
    out->st_size = folder ? 0 : static_cast<long long>(static_cast<unsigned long long>(d.nFileSizeHigh) << 32 | d.nFileSizeLow);
    out->st_mtime = seconds(d.ftLastWriteTime);
    out->st_atime = d.ftLastAccessTime.dwLowDateTime != 0 || d.ftLastAccessTime.dwHighDateTime != 0 ? seconds(d.ftLastAccessTime) : out->st_mtime;
    out->st_ctime = d.ftCreationTime.dwLowDateTime != 0 || d.ftCreationTime.dwHighDateTime != 0 ? seconds(d.ftCreationTime) : out->st_mtime;
    return 0;
}

Stat __wrap__imp___wstat64 = cb_wstat64;

}   // extern "C"

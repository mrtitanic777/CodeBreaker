// fs.cc -- the files a run sees: paths as Python's os.path makes them, the MemFS (dos.py MemFS /
// MemFile) and the disk as dos.py's ropen and os calls reach it.
//
// Disk files are the CRT's own descriptors, opened as Python's open() opens them (_wsopen, share
// read+write, binary; open(2) elsewhere).  Python's are buffered; these are not -- what a program writes is on the
// disk at once, as under DOS (a child an EXEC starts sees all of its parent's writes).
//
// Paths are Windows' on Windows (ntpath). Elsewhere a host path is POSIX's, and a DOS name is found as DOS finds it,
// without regard to case (path_join). A MemFS key is the same text on both: absolute, backslashes, lower case.
#include "exact/emu/dosexec/dosexec.h"
#include "exact/emu/dosexec/cbdos.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <cwctype>
#include <fcntl.h>
#include <filesystem>
#include <mutex>
#include <shared_mutex>
#include <sys/stat.h>
#include <thread>
#include <chrono>
#ifdef _WIN32
#include <io.h>
#include <share.h>
#ifdef _MSC_VER
#pragma warning(disable : 4996)   // (_wsopen, _wfsopen: Windows XP's C runtime has none of the _s functions MSVC wants in their place)
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace cbd {

#ifndef _WIN32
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
#endif

// One character in lower case as .NET's ToLowerInvariant and Windows' invariant locale make it for the scripts a DOS name can
// hold (ASCII, Latin-1, Latin Extended-A, Greek, Cyrillic): the same on every system, where towlower follows the C library's
// locale. Any other character is left as it is.
wchar_t simple_lower(wchar_t c) {
    const uint32_t u = uint32_t(c);
    if (u < 0x80) return (u >= 'A' && u <= 'Z') ? wchar_t(u + 32) : c;
    if (u >= 0xC0 && u <= 0xDE && u != 0xD7) return wchar_t(u + 32);
    if (u >= 0x100 && u <= 0x137 && u != 0x130 && u != 0x131) return (u & 1) == 0 ? wchar_t(u + 1) : c;
    if (u >= 0x139 && u <= 0x148) return (u & 1) == 1 ? wchar_t(u + 1) : c;
    if (u >= 0x14A && u <= 0x177) return (u & 1) == 0 ? wchar_t(u + 1) : c;
    if (u == 0x178) return wchar_t(0xFF);
    if (u >= 0x179 && u <= 0x17E) return (u & 1) == 1 ? wchar_t(u + 1) : c;
    if (u == 0x386) return wchar_t(0x3AC);
    if (u >= 0x388 && u <= 0x38A) return wchar_t(u + 37);
    if (u >= 0x391 && u <= 0x3AB && u != 0x3A2) return wchar_t(u + 32);
    if (u >= 0x410 && u <= 0x42F) return wchar_t(u + 32);
    if (u >= 0x400 && u <= 0x40F) return wchar_t(u + 80);
    return c;
}

// ---- os.path ------------------------------------------------------------------------------------
#ifdef _WIN32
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

std::wstring normcase(const std::wstring &p) {
    // (the case mapping is the same on every system: simple_lower, not the host's LCMapStringEx or towlower)
    std::wstring s = p;
    for (auto &c : s) c = c == L'/' ? L'\\' : simple_lower(c);
    return s;
}
#else
std::wstring abspath(const std::wstring &p) {
    // posixpath.abspath: normpath(join(cwd, p))
    std::error_code ec;
    std::filesystem::path a = std::filesystem::absolute(host(p.empty() ? L"." : p), ec).lexically_normal();
    std::string s = a.string();
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return wide(s);
}

std::wstring normcase(const std::wstring &p) {
    // (the key's form is Windows': backslashes, lower case -- the same text exact/emu/dos.cpp's MemFS::key makes)
    std::wstring s = p;
    for (auto &c : s) {
        if (c == L'/') c = L'\\';
        else c = simple_lower(c);
    }
    return s;
}
#endif

std::wstring pkey(const std::wstring &p) { return normcase(abspath(p)); }

static bool is_sep(wchar_t c) { return c == L'\\' || c == L'/'; }

static std::wstring drive_of(const std::wstring &p) {
    if (p.size() >= 2 && p[1] == L':')
        return p.substr(0, 2);
    return L"";
}

#ifdef _WIN32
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
#else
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
#endif

std::wstring basename(const std::wstring &p) {
    std::wstring s = p.substr(drive_of(p).size());
    size_t i = s.find_last_of(L"\\/");
    return i == std::wstring::npos ? s : s.substr(i + 1);
}

static std::vector<std::wstring> components(const std::wstring &rest) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t c : rest) {
        if (is_sep(c)) {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool same_drive(const std::wstring &a, const std::wstring &b) {
    return normcase(drive_of(abspath(a))) == normcase(drive_of(abspath(b)));
}

std::wstring relpath(const std::wstring &path, const std::wstring &start) {
    std::wstring sa = abspath(start), pa = abspath(path);
    std::wstring sd = drive_of(sa), pd = drive_of(pa);
    if (normcase(sd) != normcase(pd)) {
        PyErr e{CBD_VALUE, 0, "path is on mount '" + utf8(pd) + "', start on mount '" + utf8(sd) + "'", L""};
        throw e;
    }
    auto sl = components(sa.substr(sd.size())), pl = components(pa.substr(pd.size()));
    size_t i = 0;
    while (i < sl.size() && i < pl.size() && normcase(sl[i]) == normcase(pl[i]))
        i++;
    std::vector<std::wstring> rel;
    for (size_t k = i; k < sl.size(); k++)
        rel.push_back(L"..");
    for (size_t k = i; k < pl.size(); k++)
        rel.push_back(pl[k]);
    if (rel.empty())
        return L".";
    std::wstring o = rel[0];
    for (size_t k = 1; k < rel.size(); k++)
        o += L"\\" + rel[k];
    return o;
}

// ---- errors as Python's os module reports them ------------------------------------------------------
static PyErr errno_error(int e, const std::wstring &filename) {
    return PyErr{CBD_OS, e, strerror(e), filename};
}

#ifdef _WIN32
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

static bool disk_stat(const std::wstring &p, int64_t &size, uint64_t &mtime) {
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

static PyErr last_error(const std::wstring &filename) { return win_error(GetLastError(), filename); }

static int sys_read(int fd, void *b, size_t n) { return _read(fd, b, unsigned(n)); }
static int sys_write(int fd, const void *b, size_t n) { return _write(fd, b, unsigned(n)); }
static int64_t sys_seek(int fd, int64_t off, int whence) { return _lseeki64(fd, off, whence); }
static int64_t sys_tell(int fd) { return _telli64(fd); }
static int sys_truncate(int fd, int64_t size) { return _chsize_s(fd, size); }   // (0, or the error)
static void sys_close(int fd) { _close(fd); }
static int sys_open(const std::wstring &p, int flags, int &fd) {   // (0, or the error)
    fd = _wsopen(p.c_str(), flags | _O_BINARY | _O_NOINHERIT, _SH_DENYNO, _S_IREAD | _S_IWRITE);
    return fd < 0 ? errno : 0;
}
#else
static PyErr last_error(const std::wstring &filename) { return errno_error(errno, filename); }

bool disk_isfile(const std::wstring &p) {
    struct stat st;
    return ::stat(utf8(p).c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

static bool disk_stat(const std::wstring &p, int64_t &size, uint64_t &mtime) {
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

static int sys_read(int fd, void *b, size_t n) { return int(::read(fd, b, n)); }
static int sys_write(int fd, const void *b, size_t n) { return int(::write(fd, b, n)); }
static int64_t sys_seek(int fd, int64_t off, int whence) { return int64_t(::lseek(fd, off_t(off), whence)); }
static int64_t sys_tell(int fd) { return int64_t(::lseek(fd, 0, SEEK_CUR)); }
static int sys_truncate(int fd, int64_t size) { return ::ftruncate(fd, off_t(size)) == 0 ? 0 : errno; }
static void sys_close(int fd) { ::close(fd); }
static int sys_open(const std::wstring &p, int flags, int &fd) {
    fd = ::open(utf8(p).c_str(), flags | O_CLOEXEC, 0666);
    return fd < 0 ? errno : 0;
}
#endif

// ---- a disk file (ropen) --------------------------------------------------------------------------------
struct DiskFile : File {
    int fd;
    bool writable;
    DiskFile(int fd, bool w) : fd(fd), writable(w) {}
    ~DiskFile() override { close(); }
    Bytes read(int64_t n) override {
        Bytes out;
        uint8_t buf[65536];
        while (n < 0 || int64_t(out.size()) < n) {
            int64_t want = n < 0 ? int64_t(sizeof buf) : std::min<int64_t>(int64_t(sizeof buf), n - int64_t(out.size()));
            int got = sys_read(fd, buf, size_t(want));
            if (got < 0)
                throw errno_error(errno, L"");
            if (got == 0)
                break;
            out.insert(out.end(), buf, buf + got);
        }
        return out;
    }
    void write(const uint8_t *d, size_t n) override {
        if (!writable)
            throw PyErr{CBD_UNSUPPORTED, 0, "write", L""};
        size_t done = 0;
        while (done < n) {
            int w = sys_write(fd, d + done, std::min<size_t>(n - done, 1u << 30));
            if (w < 0)
                throw errno_error(errno, L"");
            done += size_t(w);
        }
    }
    int64_t seek(int64_t off, int whence) override {
        if (whence < 0 || whence > 2)
            throw PyErr{CBD_VALUE, 0, fmt("whence value %d unsupported", whence), L""};
        int64_t r = sys_seek(fd, off, whence);
        if (r < 0)
            throw errno_error(errno, L"");
        return r;
    }
    int64_t tell() override { return sys_tell(fd); }
    void truncate() override { truncate_to(tell()); }
    void truncate_to(int64_t size) override {
        if (!writable)
            throw PyErr{CBD_UNSUPPORTED, 0, "truncate", L""};
        if (size < 0)
            throw errno_error(EINVAL, L"");
        int e = sys_truncate(fd, size);
        if (e)
            throw errno_error(e, L"");
    }
    void close() override {
        if (fd >= 0) {
            sys_close(fd);
            fd = -1;
        }
    }
};

FileP disk_open(const std::wstring &p, const char *mode) {
    int flags = 0;
    bool w = true;
    if (!strcmp(mode, "rb")) { flags |= O_RDONLY; w = false; }
    else if (!strcmp(mode, "r+b")) flags |= O_RDWR;
    else flags |= O_RDWR | O_CREAT | O_TRUNC;          // "w+b"
    for (int k = 0; k < 40; k++) {                        // ropen: a busy machine refuses for a moment
        int fd = -1;
        const int e = sys_open(p, flags, fd);
        if (!e)
            return std::make_shared<DiskFile>(fd, w);
        if (e == ENOENT || k == 39)
            throw errno_error(e, p);
        std::this_thread::sleep_for(std::chrono::microseconds(int64_t(50000) * (k + 1)));
    }
    return nullptr;
}

Bytes disk_read(const std::wstring &p) {
    FileP f = disk_open(p, "rb");
    Bytes b = f->read(-1);
    f->close();
    return b;
}

// ---- the MemFS --------------------------------------------------------------------------------------
struct MemFile : File {                                  // dos.py MemFile
    BufP buf;
    int64_t pos = 0;
    explicit MemFile(BufP b) : buf(std::move(b)) {}
    Bytes read(int64_t n) override {
        int64_t len = int64_t(buf->size());
        int64_t end = n < 0 ? len : std::min(len, pos + n);
        Bytes d;
        if (end > pos)
            d.assign(buf->begin() + pos, buf->begin() + end);
        pos = std::max(pos, end);
        return d;
    }
    void write(const uint8_t *d, size_t n) override {
        if (pos > int64_t(buf->size()))
            buf->resize(size_t(pos), 0);
        size_t end = size_t(pos) + n;
        if (end > buf->size())
            buf->resize(end);
        std::memcpy(buf->data() + pos, d, n);
        pos += int64_t(n);
    }
    int64_t seek(int64_t off, int whence) override {
        int64_t p = whence == 0 ? off : whence == 1 ? pos + off : int64_t(buf->size()) + off;
        pos = std::max<int64_t>(0, p);
        return pos;
    }
    int64_t tell() override { return pos; }
    void truncate() override { truncate_to(pos); }
    void truncate_to(int64_t size) override {
        if (size < int64_t(buf->size()))
            buf->resize(size_t(std::max<int64_t>(0, size)));
    }
};

struct DiskEntry { uint64_t mtime; int64_t size; Bytes data; };
static std::unordered_map<std::wstring, DiskEntry> DISK;  // MemFS.DISK: the tools' own files, read once
static std::shared_mutex DISK_LOCK;

bool MemFS::hidden(const std::wstring &k) const {
    for (const auto &h : hide)
        if (k.compare(0, h.size(), h) == 0)
            return true;
    return false;
}

Bytes MemFS::disk(const std::wstring &p) {
    std::wstring k = pkey(p);
    int64_t size;
    uint64_t mt;
    if (!disk_stat(p, size, mt))
        throw last_error(p);
    {
        std::shared_lock<std::shared_mutex> hold(DISK_LOCK);
        auto it = DISK.find(k);
        if (it != DISK.end() && it->second.mtime == mt && it->second.size == size)
            return it->second.data;
    }
    Bytes b = disk_read(p);
    std::unique_lock<std::shared_mutex> hold(DISK_LOCK);
    DISK[k] = DiskEntry{mt, size, b};
    return b;
}

bool MemFS::isfile(const std::wstring &p) {
    std::wstring k = pkey(p);
    if (files.count(k))
        return true;
    return !gone.count(k) && !hidden(k) && disk_isfile(p);
}

int64_t MemFS::getsize(const std::wstring &p) {
    std::wstring k = pkey(p);
    auto it = files.find(k);
    return it != files.end() ? int64_t(it->second->size()) : disk_getsize(p);
}

Bytes MemFS::read(const std::wstring &p) {
    std::wstring k = pkey(p);
    auto it = files.find(k);
    return it != files.end() ? *it->second : disk(p);
}

FileP MemFS::open(const std::wstring &p, const char *mode) {
    std::wstring k = pkey(p);
    if (strchr(mode, 'w')) {
        files[k] = std::make_shared<Bytes>();
        gone.erase(k);
    } else if (!files.count(k)) {
        if (!isfile(p))
            throw PyErr{CBD_OS, 0, utf8(p), p};         // (FileNotFoundError(p))
        files[k] = std::make_shared<Bytes>(disk(p));
    }
    touched.insert(k);                                 // (its bytes may change through the file)
    return std::make_shared<MemFile>(files[k]);
}

void MemFS::put(const std::wstring &p, const Bytes &b) {
    std::wstring k = pkey(p);
    files[k] = std::make_shared<Bytes>(b);
    gone.erase(k);
    touched.insert(k);
}

void MemFS::remove(const std::wstring &p) {
    std::wstring k = pkey(p);
    auto it = files.find(k);
    if (it != files.end()) {
        files.erase(it);
    } else if (!isfile(p)) {
        throw PyErr{CBD_OS, 0, utf8(p), p};
    }
    gone.insert(k);
    touched.insert(k);
}

void MemFS::replace(const std::wstring &a, const std::wstring &b) {
    put(b, read(a));
    remove(a);
}

}  // namespace cbd

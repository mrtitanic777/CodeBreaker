// disk.h -- what fs.cc asks of the system the program runs on: paths, and the disk's files by their descriptors. Windows/disk.cc and
// Posix/disk.cc; the build takes one.
#pragma once

#include "exact/emu/dosexec/dosexec.h"

#include <cstdint>
#include <string>

namespace cbd {

// fs.cc's own, for both
bool is_sep(wchar_t c);
std::wstring drive_of(const std::wstring &p);
PyErr errno_error(int e, const std::wstring &filename);

PyErr last_error(const std::wstring &filename);           // the system's last error, as Python's os module reports it
bool disk_stat(const std::wstring &p, int64_t &size, uint64_t &mtime);

int sys_open(const std::wstring &p, int flags, int &fd);   // (0, or the error)
int sys_read(int fd, void *b, size_t n);
int sys_write(int fd, const void *b, size_t n);
int64_t sys_seek(int fd, int64_t off, int whence);
int64_t sys_tell(int fd);
int sys_truncate(int fd, int64_t size);                    // (0, or the error)
void sys_close(int fd);

}  // namespace cbd

// build/host/Posix/host_library.hpp -- what OpenWatcom's compilers and linker use of Windows' C library and Linux's does not have.
//
// The two (build/x86cc, build/x86link) are built as OpenWatcom builds them for a Windows host, on every system, so that the same input gives
// the same bytes: names are joined with '\', lists with ';', an object file ends in ".obj" and a text file's lines in CR LF. This header is
// forced into every file of theirs off Windows (comp_cfg/h/cbcxx.h, link/cbcxx.h). It gives the names they call; what a file name means to
// the system is settled at one place, tool_folder::resolve (core/dos_name.hpp).
#pragma once

// Every standard header the two use, before `long` is given its Windows size below.
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <bitset>
#include <cassert>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <climits>
#include <cmath>
#include <concepts>
#include <csetjmp>
#include <csignal>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include <alloca.h>
#include <fcntl.h>
#include <float.h>
#include <malloc.h>
#include <math.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "core/dos_name.hpp"

// `long` has 32 bits on Windows and 64 here. The sources count on 32: sums that wrap (the hash of a symbol table), values kept in a record,
// signs that are extended. So in them `long` is an int; `long long` is written int_64 (watcom.h), and the system's own calls take
// and give 64 bits as declared above.
#define long int

#define __int64 int64_t   // (used as `__int64` and, through watcom.h, as uint_64: never after `unsigned` in a file built here)

#define _MAX_PATH 4096
#define _MAX_DRIVE 3
#define _MAX_DIR 4096
#define _MAX_FNAME 4096
#define _MAX_EXT 4096

#define O_BINARY 0
#define O_TEXT 0
#ifndef S_IREAD
#define S_IREAD S_IRUSR
#define S_IWRITE S_IWUSR
#define S_IEXEC S_IXUSR
#endif
#define P_WAIT 0

#define stricmp strcasecmp
#define strnicmp strncasecmp
#define qsort cb_host_qsort   // (Windows' order of elements that compare equal: it shows in a map, and in line numbers)

// Sorts as Windows' C library does, so elements that compare equal come out in the same order.
void cb_host_qsort(void* base, size_t count, size_t size, int (*compare)(const void*, const void*));

// fopen for writing a text file, whose lines end in CR LF as Windows' C library writes them.
FILE* cb_host_fopen_text(const char* name);

// The files (no folders, no hidden ones) `pattern` names, whose last part may hold * and ?: their names alone, in the order of an NTFS folder.
std::vector<std::string> cb_host_files_matching(const std::string& pattern);

std::string cb_host_program();   // this program's own file

off_t filelength(int file);
void _makepath(char* path, const char* drive, const char* dir, const char* name, const char* extension);
char* _fullpath(char* buffer, const char* path, size_t size);
void _searchenv(const char* name, const char* variable, char* buffer);
int _heapshrink();
int getch();
// (cvpack and wlib are Windows programs: -1 and ENOENT, as Windows says for a program that is not there)
int spawnlp(int mode, const char* path, const char* name, ...);

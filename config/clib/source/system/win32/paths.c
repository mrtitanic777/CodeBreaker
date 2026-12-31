/* _sys_attributes _sys_set_attributes _sys_file_of _sys_set_written _sys_delete _sys_rename _sys_make_folder _sys_remove_folder _sys_change_folder _sys_folder _sys_drive _sys_change_drive _sys_disk_space _sys_find _sys_find_next _sys_find_close: files and folders by their names */
#include <stdlib.h>
#include <string.h>
#include "win32.h"

typedef struct {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    char cFileName[260];
    char cAlternateFileName[14];
} WIN32_FIND_DATA;
typedef struct {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD dwVolumeSerialNumber, nFileSizeHigh, nFileSizeLow, nNumberOfLinks, nFileIndexHigh, nFileIndexLow;
} BY_HANDLE_FILE_INFORMATION;

API DWORD SYSTEM GetFileAttributesA(const char *path);
API BOOL SYSTEM SetFileAttributesA(const char *path, DWORD attributes);
API BOOL SYSTEM GetFileInformationByHandle(HANDLE file, BY_HANDLE_FILE_INFORMATION *information);
API BOOL SYSTEM SetFileTime(HANDLE file, const FILETIME *made, const FILETIME *read, const FILETIME *written);
API BOOL SYSTEM SystemTimeToFileTime(const SYSTEMTIME *parts, FILETIME *time);
API BOOL SYSTEM LocalFileTimeToFileTime(const FILETIME *local, FILETIME *time);
API BOOL SYSTEM DeleteFileA(const char *path);
API BOOL SYSTEM MoveFileA(const char *from, const char *to);
API BOOL SYSTEM CreateDirectoryA(const char *path, SECURITY_ATTRIBUTES *security);
API BOOL SYSTEM RemoveDirectoryA(const char *path);
API BOOL SYSTEM SetCurrentDirectoryA(const char *path);
API DWORD SYSTEM GetCurrentDirectoryA(DWORD size, char *path);
API DWORD SYSTEM GetFullPathNameA(const char *path, DWORD size, char *full, char **name);
API DWORD SYSTEM GetLogicalDrives(void);
API BOOL SYSTEM SetEnvironmentVariableA(const char *name, const char *value);
API BOOL SYSTEM GetDiskFreeSpaceA(const char *root, DWORD *sectors, DWORD *bytes, DWORD *free_clusters, DWORD *clusters);
API HANDLE SYSTEM FindFirstFileA(const char *path, WIN32_FIND_DATA *found);
API BOOL SYSTEM FindNextFileA(HANDLE search, WIN32_FIND_DATA *found);
API BOOL SYSTEM FindClose(HANDLE search);

int __cdecl _sys_attributes(const char *path, unsigned *attributes) {
    const DWORD found = GetFileAttributesA(path);
    if (found == 0xffffffffUL) return _win32_error();
    *attributes = found & 0x37;
    return 0;
}

int __cdecl _sys_set_attributes(const char *path, unsigned attributes) {
    return RESULT(SetFileAttributesA(path, attributes == 0 ? 0x80 : attributes));       /* FILE_ATTRIBUTE_NORMAL */
}

int __cdecl _sys_file_of(long handle, struct sys_file *file) {
    BY_HANDLE_FILE_INFORMATION found;
    if (!GetFileInformationByHandle((HANDLE)handle, &found)) return _win32_error();
    file->attributes = found.dwFileAttributes & 0x37;
    file->size = found.nFileSizeLow;
    file->name[0] = 0;
    _win32_time(&found.ftLastWriteTime, &file->written);
    _win32_time(&found.ftLastAccessTime, &file->read);
    _win32_time(&found.ftCreationTime, &file->made);
    return 0;
}

int __cdecl _sys_set_written(long handle, const struct sys_time *written) {
    SYSTEMTIME parts;
    FILETIME local, time;
    memset(&parts, 0, sizeof(parts));
    parts.wYear = (unsigned short)written->year;
    parts.wMonth = (unsigned short)written->month;
    parts.wDay = (unsigned short)written->day;
    parts.wHour = (unsigned short)written->hour;
    parts.wMinute = (unsigned short)written->minute;
    parts.wSecond = (unsigned short)written->second;
    return RESULT(SystemTimeToFileTime(&parts, &local) && LocalFileTimeToFileTime(&local, &time) && SetFileTime((HANDLE)handle, 0, 0, &time));
}

int __cdecl _sys_delete(const char *path) { return RESULT(DeleteFileA(path)); }
int __cdecl _sys_rename(const char *from, const char *to) { return RESULT(MoveFileA(from, to)); }
int __cdecl _sys_make_folder(const char *path) { return RESULT(CreateDirectoryA(path, 0)); }
int __cdecl _sys_remove_folder(const char *path) { return RESULT(RemoveDirectoryA(path)); }

/* Windows has one folder in use; that of each drive is kept in the environment, for all programs started from here. */
int __cdecl _sys_change_folder(const char *path) {
    char folder[261], name[4];
    if (!SetCurrentDirectoryA(path)) return _win32_error();
    if (GetCurrentDirectoryA(sizeof(folder), folder) != 0 && folder[1] == ':') {
        name[0] = '=';
        name[1] = folder[0];
        name[2] = ':';
        name[3] = 0;
        SetEnvironmentVariableA(name, folder);
    }
    return 0;
}

size_t __cdecl _sys_folder(int drive, char *to, size_t size) {
    char folder[261], path[] = "A:.", *name;
    DWORD length;
    if (drive != 0) {
        if (drive < 0 || drive > 26 || (GetLogicalDrives() >> (drive - 1) & 1) == 0) return 0;
        path[0] = (char)('A' + drive - 1);
        length = GetFullPathNameA(path, sizeof(folder), folder, &name);
    } else {
        length = GetCurrentDirectoryA(sizeof(folder), folder);
    }
    if (length == 0 || length >= sizeof(folder)) return 0;
    if (length < size) strcpy(to, folder);
    return length + 1;
}

int __cdecl _sys_drive(void) {
    char folder[261];
    const DWORD length = GetCurrentDirectoryA(sizeof(folder), folder);
    if (length == 0 || length >= sizeof(folder) || folder[1] != ':') return 0;
    return (folder[0] & ~0x20) - 'A' + 1;
}

int __cdecl _sys_change_drive(int drive) {
    char path[] = "A:";
    if (drive < 1 || drive > 26) return 15;                 /* ERROR_INVALID_DRIVE */
    path[0] = (char)('A' + drive - 1);
    return RESULT(SetCurrentDirectoryA(path));
}

int __cdecl _sys_disk_space(int drive, unsigned long space[4]) {
    char root[] = "A:\\";
    root[0] = (char)('A' + drive - 1);
    return RESULT(GetDiskFreeSpaceA(drive == 0 ? 0 : root, &space[2], &space[3], &space[1], &space[0]));
}

/* ---- looking for files. A search is a handle of Windows and the attributes that may be there. */

struct search {
    HANDLE handle;
    unsigned attributes;
};

/* What is found, but for hidden files, system files and folders that were not asked for. */
static int next(struct search *search, WIN32_FIND_DATA *found, struct sys_file *file) {
    while (found->dwFileAttributes & (SYS_HIDDEN | SYS_SYSTEM | SYS_FOLDER) & ~search->attributes)
        if (!FindNextFileA(search->handle, found)) return _win32_error();
    file->attributes = found->dwFileAttributes & 0x37;
    file->size = found->nFileSizeLow;
    strcpy(file->name, found->cFileName);
    _win32_time(&found->ftLastWriteTime, &file->written);
    _win32_time(&found->ftLastAccessTime, &file->read);
    _win32_time(&found->ftCreationTime, &file->made);
    return 0;
}

int __cdecl _sys_find(const char *path, unsigned attributes, long *search, struct sys_file *file) {
    WIN32_FIND_DATA found;
    struct search *made = _sys_allocate(sizeof(struct search), 0);
    int error;
    if (made == 0) return 8;                                /* ERROR_NOT_ENOUGH_MEMORY */
    made->attributes = attributes;
    made->handle = FindFirstFileA(path, &found);
    if (made->handle == NO_HANDLE) {
        error = _win32_error();
        _sys_release(made);
        return error;
    }
    error = next(made, &found, file);
    *search = (long)made;
    if (error != 0) _sys_find_close(*search);
    return error;
}

int __cdecl _sys_find_next(long search, struct sys_file *file) {
    struct search *mine = (struct search *)search;
    WIN32_FIND_DATA found;
    return FindNextFileA(mine->handle, &found) ? next(mine, &found, file) : _win32_error();
}

int __cdecl _sys_find_close(long search) {
    struct search *mine = (struct search *)search;
    const int error = RESULT(FindClose(mine->handle));
    _sys_release(mine);
    return error;
}

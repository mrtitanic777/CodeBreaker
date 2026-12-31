/* _sys_attributes _sys_set_attributes _sys_file_of _sys_set_written _sys_delete _sys_rename _sys_make_folder _sys_remove_folder _sys_change_folder _sys_folder _sys_drive _sys_change_drive _sys_disk_space _sys_find _sys_find_next _sys_find_close: files and folders by their names */
#include <stdlib.h>
#include <string.h>
#include "win32.h"

typedef struct {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    character cFileName[260];
    character cAlternateFileName[14];
} WIN32_FIND_DATA;
typedef struct {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD dwVolumeSerialNumber, nFileSizeHigh, nFileSizeLow, nNumberOfLinks, nFileIndexHigh, nFileIndexLow;
} BY_HANDLE_FILE_INFORMATION;

#define PLACE 261                       /* room for a folder */

API DWORD SYSTEM SYSTEMS(GetFileAttributes)(const character *path);
API BOOL SYSTEM SYSTEMS(SetFileAttributes)(const character *path, DWORD attributes);
API BOOL SYSTEM GetFileInformationByHandle(HANDLE file, BY_HANDLE_FILE_INFORMATION *information);
API BOOL SYSTEM SetFileTime(HANDLE file, const FILETIME *made, const FILETIME *read, const FILETIME *written);
API BOOL SYSTEM SystemTimeToFileTime(const SYSTEMTIME *parts, FILETIME *time);
API BOOL SYSTEM LocalFileTimeToFileTime(const FILETIME *local, FILETIME *time);
API BOOL SYSTEM SYSTEMS(DeleteFile)(const character *path);
API BOOL SYSTEM SYSTEMS(MoveFile)(const character *from, const character *to);
API BOOL SYSTEM SYSTEMS(CreateDirectory)(const character *path, SECURITY_ATTRIBUTES *security);
API BOOL SYSTEM SYSTEMS(RemoveDirectory)(const character *path);
API BOOL SYSTEM SYSTEMS(SetCurrentDirectory)(const character *path);
API DWORD SYSTEM SYSTEMS(GetCurrentDirectory)(DWORD size, character *path);
API DWORD SYSTEM SYSTEMS(GetFullPathName)(const character *path, DWORD size, character *full, character **name);
API DWORD SYSTEM GetLogicalDrives(void);
API BOOL SYSTEM SYSTEMS(SetEnvironmentVariable)(const character *name, const character *value);
API BOOL SYSTEM GetDiskFreeSpaceA(const char *root, DWORD *sectors, DWORD *bytes, DWORD *free_clusters, DWORD *clusters);
API HANDLE SYSTEM SYSTEMS(FindFirstFile)(const character *path, WIN32_FIND_DATA *found);
API BOOL SYSTEM SYSTEMS(FindNextFile)(HANDLE search, WIN32_FIND_DATA *found);
API BOOL SYSTEM FindClose(HANDLE search);

int __cdecl SYS(attributes)(const character *path, unsigned *attributes) {
    const DWORD found = SYSTEMS(GetFileAttributes)(path);
    if (found == 0xffffffffUL) return _win32_error();
    *attributes = found & 0x37;
    return 0;
}

int __cdecl SYS(set_attributes)(const character *path, unsigned attributes) {
    return RESULT(SYSTEMS(SetFileAttributes)(path, attributes == 0 ? 0x80 : attributes));       /* FILE_ATTRIBUTE_NORMAL */
}

#ifndef WIDE_TEXT                       /* (these have no name) */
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

#endif

int __cdecl SYS(delete)(const character *path) { return RESULT(SYSTEMS(DeleteFile)(path)); }
int __cdecl SYS(rename)(const character *from, const character *to) { return RESULT(SYSTEMS(MoveFile)(from, to)); }
int __cdecl SYS(make_folder)(const character *path) { return RESULT(SYSTEMS(CreateDirectory)(path, 0)); }
int __cdecl SYS(remove_folder)(const character *path) { return RESULT(SYSTEMS(RemoveDirectory)(path)); }

/* Windows has one folder in use; that of each drive is kept in the environment, for all programs started from here. */
int __cdecl SYS(change_folder)(const character *path) {
    character folder[PLACE], name[4];
    if (!SYSTEMS(SetCurrentDirectory)(path)) return _win32_error();
    if (SYSTEMS(GetCurrentDirectory)(PLACE, folder) != 0 && folder[1] == ':') {
        name[0] = '=';
        name[1] = folder[0];
        name[2] = ':';
        name[3] = 0;
        SYSTEMS(SetEnvironmentVariable)(name, folder);
    }
    return 0;
}

size_t __cdecl SYS(folder)(int drive, character *to, size_t size) {
    character folder[PLACE], path[] = TEXT("A:."), *name;
    DWORD length;
    if (drive != 0) {
        if (drive < 0 || drive > 26 || (GetLogicalDrives() >> (drive - 1) & 1) == 0) return 0;
        path[0] = (character)('A' + drive - 1);
        length = SYSTEMS(GetFullPathName)(path, PLACE, folder, &name);
    } else {
        length = SYSTEMS(GetCurrentDirectory)(PLACE, folder);
    }
    if (length == 0 || length >= PLACE) return 0;
    if (length < size) STR(cpy)(to, folder);
    return length + 1;
}

#ifndef WIDE_TEXT
int __cdecl _sys_drive(void) {
    char folder[PLACE];
    const DWORD length = SYSTEMS(GetCurrentDirectory)(PLACE, folder);
    if (length == 0 || length >= PLACE || folder[1] != ':') return 0;
    return (folder[0] & ~0x20) - 'A' + 1;
}

int __cdecl _sys_change_drive(int drive) {
    char path[] = "A:";
    if (drive < 1 || drive > 26) return 15;                 /* ERROR_INVALID_DRIVE */
    path[0] = (character)('A' + drive - 1);
    return RESULT(SYSTEMS(SetCurrentDirectory)(path));
}

int __cdecl _sys_disk_space(int drive, unsigned long space[4]) {
    char root[] = "A:\\";
    root[0] = (character)('A' + drive - 1);
    return RESULT(GetDiskFreeSpaceA(drive == 0 ? 0 : root, &space[2], &space[3], &space[1], &space[0]));
}

#endif

/* ---- looking for files. A search is a handle of Windows and the attributes that may be there. */

struct search {
    HANDLE handle;
    unsigned attributes;
};

/* What is found, but for hidden files, system files and folders that were not asked for. */
static int next(struct search *search, WIN32_FIND_DATA *found, struct NAMED(sys_file, sys_wide_file) *file) {
    while (found->dwFileAttributes & (SYS_HIDDEN | SYS_SYSTEM | SYS_FOLDER) & ~search->attributes)
        if (!SYSTEMS(FindNextFile)(search->handle, found)) return _win32_error();
    file->attributes = found->dwFileAttributes & 0x37;
    file->size = found->nFileSizeLow;
    STR(cpy)(file->name, found->cFileName);
    _win32_time(&found->ftLastWriteTime, &file->written);
    _win32_time(&found->ftLastAccessTime, &file->read);
    _win32_time(&found->ftCreationTime, &file->made);
    return 0;
}

int __cdecl SYS(find)(const character *path, unsigned attributes, long *search, struct NAMED(sys_file, sys_wide_file) *file) {
    WIN32_FIND_DATA found;
    struct search *made = _sys_allocate(sizeof(struct search), 0);
    int error;
    if (made == 0) return 8;                                /* ERROR_NOT_ENOUGH_MEMORY */
    made->attributes = attributes;
    made->handle = SYSTEMS(FindFirstFile)(path, &found);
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

int __cdecl SYS(find_next)(long search, struct NAMED(sys_file, sys_wide_file) *file) {
    struct search *mine = (struct search *)search;
    WIN32_FIND_DATA found;
    return SYSTEMS(FindNextFile)(mine->handle, &found) ? next(mine, &found, file) : _win32_error();
}

#ifndef WIDE_TEXT
int __cdecl _sys_find_close(long search) {
    struct search *mine = (struct search *)search;
    const int error = RESULT(FindClose(mine->handle));
    _sys_release(mine);
    return error;
}
#endif

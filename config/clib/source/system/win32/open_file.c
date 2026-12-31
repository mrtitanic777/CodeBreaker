/* _sys_open: a file opened */
#include "win32.h"

API HANDLE SYSTEM SYSTEMS(CreateFile)(const character *name, DWORD access, DWORD share, SECURITY_ATTRIBUTES *security, DWORD creation, DWORD attributes, HANDLE like);

int __cdecl SYS(open)(const character *path, int how, int share, unsigned attributes, long *handle) {
    static const DWORD shares[] = {3, 0, 1, 2, 3};          /* FILE_SHARE_READ 1, FILE_SHARE_WRITE 2 */
    SECURITY_ATTRIBUTES security;
    DWORD access = 0, creation, flags = attributes == 0 ? 0x80 : attributes;    /* FILE_ATTRIBUTE_NORMAL */
    HANDLE file;
    security.nLength = sizeof(security);
    security.lpSecurityDescriptor = 0;
    security.bInheritHandle = (how & SYS_NOT_INHERITED) == 0;
    if (how & SYS_READ) access |= 0x80000000UL;             /* GENERIC_READ */
    if (how & SYS_WRITE) access |= 0x40000000UL;            /* GENERIC_WRITE */
    if (how & SYS_NEW) creation = 1;                        /* CREATE_NEW */
    else if ((how & SYS_CREATE) && (how & SYS_EMPTY)) creation = 2;     /* CREATE_ALWAYS */
    else if (how & SYS_CREATE) creation = 4;                /* OPEN_ALWAYS */
    else if (how & SYS_EMPTY) creation = 5;                 /* TRUNCATE_EXISTING */
    else creation = 3;                                      /* OPEN_EXISTING */
    if (how & SYS_DELETE) {
        access |= 0x00010000UL;                             /* DELETE */
        flags |= 0x04000000UL;                              /* FILE_FLAG_DELETE_ON_CLOSE */
    }
    if (share < 0 || share > 0x40 || share % 16 != 0) return 87;        /* ERROR_INVALID_PARAMETER */
    file = SYSTEMS(CreateFile)(path, access, shares[share / 16], &security, creation, flags, 0);
    if (file == NO_HANDLE) return _win32_error();
    *handle = (long)file;
    return 0;
}

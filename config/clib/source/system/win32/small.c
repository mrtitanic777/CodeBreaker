/* _beep _sleep _seterrormode _getdrives _getsystime _setsystime: small services of the computer */
#include <direct.h>
#include <stdlib.h>
#include <time.h>
#include "win32.h"

API BOOL SYSTEM Beep(DWORD hertz, DWORD milliseconds);
API void SYSTEM Sleep(DWORD milliseconds);
API unsigned SYSTEM SetErrorMode(unsigned mode);
API DWORD SYSTEM GetLogicalDrives(void);
API void SYSTEM GetLocalTime(SYSTEMTIME *to);
API BOOL SYSTEM SetLocalTime(const SYSTEMTIME *time);

void __cdecl _beep(unsigned hertz, unsigned milliseconds) { Beep(hertz, milliseconds); }
void __cdecl _sleep(unsigned long milliseconds) { Sleep(milliseconds == 0 ? 1 : milliseconds); }
void __cdecl _seterrormode(int mode) { SetErrorMode((unsigned)mode); }
unsigned long __cdecl _getdrives(void) { return GetLogicalDrives(); }

/* The time here; the milliseconds are the result. */
unsigned __cdecl _getsystime(struct tm *to) {
    static const short before[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    SYSTEMTIME now;
    GetLocalTime(&now);
    to->tm_year = now.wYear - 1900;
    to->tm_mon = now.wMonth - 1;
    to->tm_mday = now.wDay;
    to->tm_hour = now.wHour;
    to->tm_min = now.wMinute;
    to->tm_sec = now.wSecond;
    to->tm_wday = now.wDayOfWeek;
    to->tm_yday = before[to->tm_mon] + now.wDay - 1 + (now.wMonth > 2 && now.wYear % 4 == 0 && (now.wYear % 100 != 0 || now.wYear % 400 == 0));
    to->tm_isdst = -1;
    return now.wMilliseconds;
}

/* 0, or Windows' number of the error. The parts of the time may be beyond their limits, as with mktime. */
unsigned __cdecl _setsystime(struct tm *time, unsigned milliseconds) {
    SYSTEMTIME wanted;
    mktime(time);
    wanted.wYear = (unsigned short)(time->tm_year + 1900);
    wanted.wMonth = (unsigned short)(time->tm_mon + 1);
    wanted.wDayOfWeek = (unsigned short)time->tm_wday;
    wanted.wDay = (unsigned short)time->tm_mday;
    wanted.wHour = (unsigned short)time->tm_hour;
    wanted.wMinute = (unsigned short)time->tm_min;
    wanted.wSecond = (unsigned short)time->tm_sec;
    wanted.wMilliseconds = (unsigned short)milliseconds;
    return (unsigned)RESULT(SetLocalTime(&wanted));
}

/* _sys_now _sys_ticks _sys_zone _win32_time: the clock */
#include "win32.h"

typedef struct {
    long Bias;
    wchar_t StandardName[32];
    SYSTEMTIME StandardDate;
    long StandardBias;
    wchar_t DaylightName[32];
    SYSTEMTIME DaylightDate;
    long DaylightBias;
} TIME_ZONE_INFORMATION;

API void SYSTEM GetLocalTime(SYSTEMTIME *time);
API DWORD SYSTEM GetTickCount(void);
API DWORD SYSTEM GetTimeZoneInformation(TIME_ZONE_INFORMATION *zone);
API BOOL SYSTEM FileTimeToLocalFileTime(const FILETIME *time, FILETIME *local);
API BOOL SYSTEM FileTimeToSystemTime(const FILETIME *time, SYSTEMTIME *parts);

static void copy(const SYSTEMTIME *from, struct sys_time *to) {
    to->year = from->wYear;
    to->month = from->wMonth;
    to->day = from->wDay;
    to->hour = from->wHour;
    to->minute = from->wMinute;
    to->second = from->wSecond;
    to->thousandth = from->wMilliseconds;
}

void __cdecl _win32_time(const FILETIME *from, struct sys_time *to) {
    FILETIME local;
    SYSTEMTIME parts;
    to->year = 0;
    if ((from->dwLowDateTime != 0 || from->dwHighDateTime != 0) && FileTimeToLocalFileTime(from, &local) && FileTimeToSystemTime(&local, &parts))
        copy(&parts, to);
}

void __cdecl _sys_now(struct sys_time *now) {
    SYSTEMTIME parts;
    GetLocalTime(&parts);
    copy(&parts, now);
}

unsigned long __cdecl _sys_ticks(void) { return GetTickCount(); }

int __cdecl _sys_zone(long *minutes, int *is_summer) {
    TIME_ZONE_INFORMATION zone;
    const DWORD now = GetTimeZoneInformation(&zone);
    if (now == 0xffffffffUL) return 0;
    *minutes = zone.Bias + (zone.StandardDate.wMonth != 0 ? zone.StandardBias : 0);
    *is_summer = now == 2;
    return 1;
}

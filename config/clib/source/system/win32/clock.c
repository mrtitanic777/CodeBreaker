/* _sys_now _sys_ticks _sys_zone _win32_time: the clock */
#include <string.h>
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
API int SYSTEM WideCharToMultiByte(unsigned page, DWORD how, const wchar_t *from, int count, char *to, int size, const char *instead, BOOL *was_used);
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

static void change(const SYSTEMTIME *from, struct sys_change *to) {
    to->year = from->wYear;
    to->month = from->wMonth;
    to->weekday = from->wDayOfWeek;
    to->day = from->wDay;
    to->hour = from->wHour;
    to->minute = from->wMinute;
}

int __cdecl _sys_zone(struct sys_zone *to) {
    TIME_ZONE_INFORMATION zone;
    const DWORD now = GetTimeZoneInformation(&zone);
    if (now == 0xffffffffUL) return 0;
    memset(to, 0, sizeof(*to));
    to->minutes = zone.Bias;
    if (zone.StandardDate.wMonth != 0 && zone.DaylightDate.wMonth != 0) {
        to->minutes += zone.StandardBias;
        to->summer = zone.DaylightBias - zone.StandardBias;
        change(&zone.StandardDate, &to->to_winter);
        change(&zone.DaylightDate, &to->to_summer);
    }
    WideCharToMultiByte(0, 0, zone.StandardName, -1, to->names[0], sizeof(to->names[0]) - 1, 0, 0);
    WideCharToMultiByte(0, 0, zone.DaylightName, -1, to->names[1], sizeof(to->names[1]) - 1, 0, 0);
    to->is_summer = now == 2;
    return 1;
}

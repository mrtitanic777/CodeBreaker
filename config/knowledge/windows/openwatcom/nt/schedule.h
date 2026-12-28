/* schedule.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define SCHEDULE_INTERVAL 0L
#define SCHEDULE_BANDWIDTH 1L
#define SCHEDULE_PRIORITY 2L
#define SCHEDULE_DATA_ENTRIES 168
typedef struct _SCHEDULE_HEADER { ULONG Type; ULONG Offset; } SCHEDULE_HEADER;
typedef SCHEDULE_HEADER *PSCHEDULE_HEADER;
typedef struct _SCHEDULE { ULONG Size; ULONG Bandwidth; ULONG NumberOfSchedules; SCHEDULE_HEADER Schedules[1]; } SCHEDULE;
typedef SCHEDULE *PSCHEDULE;

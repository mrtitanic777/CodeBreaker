/* The report on this computer. It opens files only to read them, runs none of them, and writes one file: the report, beside itself.
   Every Windows function called here is in Windows NT 3.1 and Windows 95; a newer one is asked for by name and done without. */
#include "Discovery.h"

#include "ProgramFile.h"
#include "RunMode.h"

#include <windows.h>

#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__GNUC__)
#include <cpuid.h>
#endif

#define PATH_SIZE 520

/* The report is written through this: to the file, to the console, or both. */
typedef struct Output {
    HANDLE file;
    HANDLE console;
    int toConsole;
    int failed;
    char text[4096];
    unsigned used;
} Output;

static Output Report; /* (static, as the arrays below: without a C runtime a large stack frame has no one to touch its pages) */

static unsigned Length(const char* text) {
    unsigned length = 0;
    while (text[length] != 0) {
        ++length;
    }
    return length;
}

static void Flush(void) {
    DWORD written = 0;
    if (Report.used != 0 && Report.file != INVALID_HANDLE_VALUE &&
        (!WriteFile(Report.file, Report.text, Report.used, &written, 0) || written != Report.used)) {
        Report.failed = 1;
    }
    Report.used = 0;
}

static void Put(const char* text) {
    const unsigned length = Length(text);
    unsigned i;
    DWORD written;
    if (Report.toConsole && length != 0) {
        WriteFile(Report.console, text, length, &written, 0);
    }
    for (i = 0; i < length; ++i) {
        if (Report.used == sizeof Report.text) {
            Flush();
        }
        Report.text[Report.used++] = text[i];
    }
}

static void PutNumber(unsigned long number) {
    char text[12];
    unsigned at = sizeof text - 1;
    text[at] = 0;
    do {
        text[--at] = (char)('0' + number % 10);
        number /= 10;
    } while (number != 0);
    Put(text + at);
}

static void PutLine(const char* name, const char* value) {
    Put(name);
    Put(value);
    Put("\r\n");
}

/* folder + "\" + name; an empty text when it does not fit. */
static void JoinPath(char* path, const char* folder, const char* name) {
    const unsigned first = Length(folder);
    const unsigned second = Length(name);
    unsigned i, at = 0;
    path[0] = 0;
    if (first + second + 2 > PATH_SIZE) {
        return;
    }
    for (i = 0; i < first; ++i) {
        path[at++] = folder[i];
    }
    if (at != 0 && path[at - 1] != '\\') {
        path[at++] = '\\';
    }
    for (i = 0; i <= second; ++i) {
        path[at++] = name[i];
    }
}

/* A file's bytes, read-only, as Windows maps them. */
typedef struct MappedFile {
    HANDLE file, mapping;
    const unsigned char* bytes;
    unsigned long size;
} MappedFile;

static void CloseMapped(MappedFile* mapped) {
    if (mapped->bytes != 0) {
        UnmapViewOfFile(mapped->bytes);
    }
    if (mapped->mapping != 0) {
        CloseHandle(mapped->mapping);
    }
    if (mapped->file != INVALID_HANDLE_VALUE) {
        CloseHandle(mapped->file);
    }
    mapped->bytes = 0;
    mapped->mapping = 0;
    mapped->file = INVALID_HANDLE_VALUE;
}

static int OpenMapped(MappedFile* mapped, const char* path) {
    DWORD high = 0;
    mapped->mapping = 0;
    mapped->bytes = 0;
    mapped->file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (mapped->file == INVALID_HANDLE_VALUE) {
        return 0;
    }
    mapped->size = GetFileSize(mapped->file, &high);
    if (high == 0 && mapped->size != 0 && mapped->size < 0x40000000UL) {
        mapped->mapping = CreateFileMappingA(mapped->file, 0, PAGE_READONLY, 0, 0, 0);
        if (mapped->mapping != 0) {
            mapped->bytes = (const unsigned char*)MapViewOfFile(mapped->mapping, FILE_MAP_READ, 0, 0, 0);
        }
    }
    if (mapped->bytes == 0) {
        CloseMapped(mapped);
        return 0;
    }
    return 1;
}

typedef struct System {
    unsigned major, minor, build;
    int isNt;
    char servicePack[128];
    char folder[PATH_SIZE];     /* where this program's own DLLs are found */
    char folder64[PATH_SIZE];   /* a 64-bit Windows' 64-bit ones; empty elsewhere */
    unsigned long memory;       /* megabytes */
    int hasSse2;
} System;

#ifdef __clang__
#pragma clang diagnostic ignored "-Wdeprecated-declarations" /* GetVersion: all a Windows before RtlGetVersion has */
#endif

static System Computer;

static void ReadVersion(void) {
    typedef LONG(WINAPI * GetVersionRoutine)(OSVERSIONINFOW*);
    const HMODULE nt = GetModuleHandleA("ntdll.dll");
    union { FARPROC any; GetVersionRoutine ask; } routine = {0};
    static OSVERSIONINFOW found;
    unsigned i;
    if (nt != 0) { /* the true version: GetVersion answers 6.2 to programs that do not name Windows 10 */
        routine.any = GetProcAddress(nt, "RtlGetVersion");
    }
    found.dwOSVersionInfoSize = sizeof found;
    if (routine.any != 0 && routine.ask(&found) == 0) {
        Computer.major = found.dwMajorVersion;
        Computer.minor = found.dwMinorVersion;
        Computer.build = found.dwBuildNumber;
        Computer.isNt = 1;
        for (i = 0; i + 1 < sizeof Computer.servicePack && found.szCSDVersion[i] != 0; ++i) {
            Computer.servicePack[i] = found.szCSDVersion[i] < 127 ? (char)found.szCSDVersion[i] : '?';
        }
    } else {
        const DWORD version = GetVersion();
        Computer.major = version & 0xFF;
        Computer.minor = (version >> 8) & 0xFF;
        Computer.isNt = (version >> 31) == 0;
        Computer.build = Computer.isNt ? (version >> 16) & 0x7FFF : 0;
    }
}

static const char* SystemName(void) {
    const unsigned version = Computer.major * 100 + Computer.minor;
    if (!Computer.isNt) {
        return version >= 490 ? "Windows Me" : version >= 410 ? "Windows 98" : version >= 400 ? "Windows 95" : "Windows 3.1 with Win32s";
    }
    switch (version) {
        case 500: return "Windows 2000";
        case 501: return "Windows XP";
        case 502: return "Windows XP x64 or Server 2003";
        case 600: return "Windows Vista";
        case 601: return "Windows 7";
        case 602: return "Windows 8";
        case 603: return "Windows 8.1";
        case 1000: return Computer.build >= 22000 ? "Windows 11" : "Windows 10";
        default: return version < 500 ? "Windows NT" : "a newer Windows";
    }
}

static void ReadFolders(void) {
#ifndef _WIN64
    static char windows[PATH_SIZE];
#endif
    if (GetSystemDirectoryA(Computer.folder, PATH_SIZE) == 0) {
        Computer.folder[0] = 0;
    }
#ifdef _WIN64
    JoinPath(Computer.folder64, Computer.folder, "");
#else
    if (GetWindowsDirectoryA(windows, PATH_SIZE) != 0) { /* the name a 32-bit program sees the 64-bit folder under */
        JoinPath(Computer.folder64, windows, "Sysnative");
        if (GetFileAttributesA(Computer.folder64) == INVALID_FILE_ATTRIBUTES) {
            Computer.folder64[0] = 0;
        }
    }
#endif
}

static void ReadMemory(void) {
    typedef BOOL(WINAPI * GetMemoryRoutine)(MEMORYSTATUSEX*);
    union { FARPROC any; GetMemoryRoutine ask; } routine;
    static MEMORYSTATUSEX found;
    routine.any = GetProcAddress(GetModuleHandleA("kernel32.dll"), "GlobalMemoryStatusEx");
    found.dwLength = sizeof found;
    if (routine.any != 0 && routine.ask(&found)) {
        Computer.memory = (unsigned long)(found.ullTotalPhys >> 20);
    } else {
        MEMORYSTATUS old;
        old.dwLength = sizeof old;
        GlobalMemoryStatus(&old);
        Computer.memory = (unsigned long)(old.dwTotalPhys >> 20);
    }
}

static int AskProcessor(unsigned leaf, unsigned answer[4]) {
#if defined(_MSC_VER)
    int found[4];
    __cpuid(found, (int)(leaf & 0x80000000U));
    if ((unsigned)found[0] < leaf) {
        return 0;
    }
    __cpuid(found, (int)leaf);
    answer[0] = (unsigned)found[0];
    answer[1] = (unsigned)found[1];
    answer[2] = (unsigned)found[2];
    answer[3] = (unsigned)found[3];
    return 1;
#else /* (it first asks whether the processor has the instruction: a 386 does not) */
    return __get_cpuid(leaf, &answer[0], &answer[1], &answer[2], &answer[3]);
#endif
}

static void PutProcessor(void) {
    unsigned answer[4];
    char text[52];
    unsigned part, i;
    SYSTEM_INFO system;
    static const unsigned order[3] = {1, 3, 2};
    GetSystemInfo(&system);
    Put("processor: ");
    if (AskProcessor(0x80000004U, answer)) {
        for (part = 0; part < 3; ++part) {
            AskProcessor(0x80000002U + part, answer);
            for (i = 0; i < 16; ++i) {
                text[part * 16 + i] = (char)(answer[i / 4] >> (8 * (i % 4)));
            }
        }
        text[48] = 0;
        for (i = Length(text); i != 0 && text[i - 1] == ' '; --i) { /* (makers fill it up with spaces, on either side) */
            text[i - 1] = 0;
        }
        for (i = 0; text[i] == ' '; ++i) {
        }
        Put(text + i);
    } else if (AskProcessor(0, answer)) {
        for (i = 0; i < 12; ++i) {
            text[i] = (char)(answer[order[i / 4]] >> (8 * (i % 4)));
        }
        text[12] = 0;
        Put(text);
        AskProcessor(1, answer);
        Put(", family ");
        PutNumber((answer[0] >> 8) & 15);
        Put(", model ");
        PutNumber((answer[0] >> 4) & 15);
    } else {
        PutNumber(system.dwProcessorType);
    }
    Put(", ");
    PutNumber(system.dwNumberOfProcessors);
    Put(system.dwNumberOfProcessors == 1 ? " processor\r\n" : " processors\r\n");
    Put("instructions:");
    if (AskProcessor(1, answer)) {
        Put((answer[3] & (1U << 15)) != 0 ? " cmov" : "");
        Put((answer[3] & (1U << 23)) != 0 ? " mmx" : "");
        Put((answer[3] & (1U << 25)) != 0 ? " sse" : "");
        Put((answer[3] & (1U << 26)) != 0 ? " sse2" : "");
        Put((answer[2] & (1U << 19)) != 0 ? " sse4.1" : "");
        Put((answer[2] & (1U << 28)) != 0 ? " avx" : "");
        Computer.hasSse2 = (answer[3] & (1U << 26)) != 0;
    } else {
        Put(" the 386's");
    }
    Put("\r\n");
}

static void PutVersion(const CbProgramFile* file) {
    unsigned version[4];
    unsigned i;
    if (!CbReadFileVersion(file, version)) {
        Put("-");
        return;
    }
    for (i = 0; i < 4; ++i) {
        Put(i == 0 ? "" : ".");
        PutNumber(version[i]);
    }
}

/* One build of CodeBreaker held against this Windows. */
typedef struct Comparison {
    const char* folder;       /* the build's own */
    const char* systemFolder;
    unsigned long missing;
    unsigned long checked;
    unsigned neededMajor, neededMinor;
    char library[64];         /* the one open now: a program's functions come library by library */
    int libraryFound;
    MappedFile mapped;
    CbProgramFile exports;
} Comparison;

static Comparison Current;

static int StartsWith(const char* text, const char* start) {
    for (; *start != 0; ++text, ++start) {
        if ((*text | 32) != *start) {
            return 0;
        }
    }
    return 1;
}

static int CheckNeeded(void* context, const char* library, const char* name, unsigned ordinal) {
    Comparison* comparison = (Comparison*)context;
    static char path[PATH_SIZE];
    unsigned i;
    if (lstrcmpiA(library, comparison->library) != 0) {
        CloseMapped(&comparison->mapped);
        for (i = 0; i + 1 < sizeof comparison->library && library[i] != 0; ++i) {
            comparison->library[i] = library[i];
        }
        comparison->library[i] = 0;
        JoinPath(path, comparison->folder, library);
        comparison->libraryFound = OpenMapped(&comparison->mapped, path);
        if (!comparison->libraryFound) {
            JoinPath(path, comparison->systemFolder, library);
            comparison->libraryFound = OpenMapped(&comparison->mapped, path);
        }
        if (comparison->libraryFound) {
            comparison->libraryFound = CbOpenProgramFile(&comparison->exports, comparison->mapped.bytes, comparison->mapped.size);
        }
        if (!comparison->libraryFound && !StartsWith(library, "api-ms-")) { /* (those are names Windows itself resolves) */
            ++comparison->missing;
            PutLine("missing: ", library);
        }
    }
    ++comparison->checked;
    if (comparison->libraryFound && !CbOffersFunction(&comparison->exports, name, ordinal)) {
        ++comparison->missing;
        Put("missing: ");
        Put(library);
        Put("!");
        if (name != 0) {
            Put(name);
        } else {
            Put("#");
            PutNumber(ordinal);
        }
        Put("\r\n");
    }
    return 1;
}

typedef void (*FoundProgram)(const char* name, const CbProgramFile* file);

static int EndsWith(const char* text, const char* end) {
    const unsigned length = Length(text), wanted = Length(end);
    return length >= wanted && lstrcmpiA(text + length - wanted, end) == 0;
}

static unsigned long EachProgram(const char* folder, const char* extension, FoundProgram use) {
    static WIN32_FIND_DATAA found;
    static char path[PATH_SIZE];
    unsigned long count = 0;
    HANDLE search;
    JoinPath(path, folder, "*.*");
    search = FindFirstFileA(path, &found);
    if (search == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        MappedFile mapped;
        CbProgramFile file;
        if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 || !EndsWith(found.cFileName, extension)) {
            continue;
        }
        JoinPath(path, folder, found.cFileName);
        if (!OpenMapped(&mapped, path)) {
            continue;
        }
        if (CbOpenProgramFile(&file, mapped.bytes, mapped.size)) {
            ++count;
            use(found.cFileName, &file);
        }
        CloseMapped(&mapped);
    } while (FindNextFileA(search, &found));
    FindClose(search);
    return count;
}

static void CompareProgram(const char* name, const CbProgramFile* file) {
    const unsigned long before = Current.missing;
    Current.library[0] = 0;
    if (file->systemMajor > Current.neededMajor ||
        (file->systemMajor == Current.neededMajor && file->systemMinor > Current.neededMinor)) {
        Current.neededMajor = file->systemMajor;
        Current.neededMinor = file->systemMinor;
    }
    CbListNeededFunctions(file, CheckNeeded, &Current);
    CloseMapped(&Current.mapped);
    if (Current.missing != before) {
        PutLine("  needed by: ", name);
    }
}

/* The build's mode here, or -1 when it is not on the stick. */
static int CompareBuild(const char* title, const char* folder, const char* systemFolder) {
    static const char* const modes[3] = {"everything on this computer", "small jobs only", "a kernel on another computer"};
    CbComputerFacts facts;
    CbRunMode mode;
    unsigned lacks;
    unsigned long programs;
    Current.folder = folder;
    Current.systemFolder = systemFolder;
    Current.missing = Current.checked = 0;
    Current.neededMajor = Current.neededMinor = 0;
    Current.mapped.file = INVALID_HANDLE_VALUE;
    if (GetFileAttributesA(folder) == INVALID_FILE_ATTRIBUTES) {
        return -1;
    }
    Put("\r\n[");
    Put(title);
    Put("]\r\n");
    programs = EachProgram(folder, ".exe", CompareProgram) + EachProgram(folder, ".dll", CompareProgram);
    if (programs == 0) {
        Put("no programs\r\n");
        return -1;
    }
    facts.systemMajor = Computer.major;
    facts.systemMinor = Computer.minor;
    facts.neededMajor = Current.neededMajor;
    facts.neededMinor = Current.neededMinor;
    facts.missingFunctions = Current.missing;
    facts.hasSse2 = Computer.hasSse2;
    facts.memoryMegabytes = Computer.memory;
    mode = CbChooseRunMode(&facts, &lacks);
    Put("functions needed: ");
    PutNumber(Current.checked);
    Put(", missing: ");
    PutNumber(Current.missing);
    PutLine("\r\nhow it can run: ", modes[mode]);
    if ((lacks & CB_LACKS_SYSTEM) != 0) {
        Put("because: Windows is older than ");
        PutNumber(Current.neededMajor);
        Put(".");
        PutNumber(Current.neededMinor);
        Put("\r\n");
    }
    Put((lacks & CB_LACKS_FUNCTIONS) != 0 ? "because: Windows lacks the functions above\r\n" : "");
    Put((lacks & CB_LACKS_PROCESSOR) != 0 ? "because: the processor has no SSE2 (a Pentium 4 is the first that has)\r\n" : "");
    Put((lacks & CB_LACKS_MEMORY) != 0 ? "because: decompiling a small program takes about 256 MB of memory\r\n" : "");
    return (int)mode;
}

static void PutFunctionName(void* context, const char* name) {
    (void)context;
    PutLine("  ", name);
}

static void PutLibrary(const char* name, const CbProgramFile* file) {
    Put(name);
    Put(" ");
    PutVersion(file);
    Put(" ");
    PutNumber(CbCountOfferedFunctions(file));
    Put("\r\n");
}

/* The libraries programs are made for: every function by name, so that what is missing can be written. */
static void PutFunctions(void) {
    static const char* const libraries[] = {"kernel32.dll", "ntdll.dll", "advapi32.dll", "user32.dll", "gdi32.dll", "msvcrt.dll",
                                            "ws2_32.dll", "wsock32.dll", "shell32.dll", "ole32.dll", "comdlg32.dll"};
    static char path[PATH_SIZE];
    unsigned i;
    for (i = 0; i < sizeof libraries / sizeof *libraries; ++i) {
        MappedFile mapped;
        CbProgramFile file;
        JoinPath(path, Computer.folder, libraries[i]);
        if (!OpenMapped(&mapped, path)) {
            continue;
        }
        if (CbOpenProgramFile(&file, mapped.bytes, mapped.size)) {
            Put("\r\n[functions of ");
            Put(libraries[i]);
            Put("]\r\n");
            CbListOfferedFunctions(&file, PutFunctionName, 0);
        }
        CloseMapped(&mapped);
    }
}

/* This program's folder. */
static void FindOwnFolder(char* folder) {
    unsigned i, end = 0;
    if (GetModuleFileNameA(0, folder, PATH_SIZE - 1) == 0) {
        folder[0] = 0;
    }
    folder[PATH_SIZE - 1] = 0;
    for (i = 0; folder[i] != 0; ++i) {
        if (folder[i] == '\\') {
            end = i;
        }
    }
    folder[end] = 0;
}

/* The first of Discovery1.txt, Discovery2.txt ... that is not there yet: a report on another computer is never lost. */
static HANDLE MakeReport(const char* folder, char* path) {
    char name[16] = "Discovery00.txt";
    unsigned number;
    for (number = 1; number < 100; ++number) {
        HANDLE file;
        name[9] = (char)('0' + number / 10);
        name[10] = (char)('0' + number % 10);
        JoinPath(path, folder, name);
        file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, 0);
        if (file != INVALID_HANDLE_VALUE) {
            return file;
        }
        if (GetLastError() != ERROR_FILE_EXISTS) {
            break;
        }
    }
    path[0] = 0;
    return INVALID_HANDLE_VALUE;
}

int CbDiscover(void) {
    static char folder[PATH_SIZE], build[PATH_SIZE], path[PATH_SIZE];
    unsigned long libraries;
    int mode, best;
    FindOwnFolder(folder);
    Report.console = GetStdHandle(STD_OUTPUT_HANDLE);
    Report.toConsole = Report.console != 0 && Report.console != INVALID_HANDLE_VALUE;
    Report.file = MakeReport(folder, path);

    Put("CodeBreaker Discovery 1\r\n\r\n[computer]\r\n");
    ReadVersion();
    ReadFolders();
    ReadMemory();
    Put("system: ");
    Put(SystemName());
    Put(" (");
    PutNumber(Computer.major);
    Put(".");
    PutNumber(Computer.minor);
    Put(".");
    PutNumber(Computer.build);
    Put(")");
    Put(Computer.servicePack[0] != 0 ? ", " : "");
    Put(Computer.servicePack);
    Put(Computer.folder64[0] != 0 ? ", 64-bit\r\n" : ", 32-bit\r\n");
    PutProcessor();
    Put("memory: ");
    PutNumber(Computer.memory);
    Put(" MB\r\n");

    JoinPath(build, folder, "CodeBreaker\\win32");
    best = CompareBuild("CodeBreaker, 32-bit", build, Computer.folder);
    if (Computer.folder64[0] != 0) {
        JoinPath(build, folder, "CodeBreaker\\win64");
        mode = CompareBuild("CodeBreaker, 64-bit", build, Computer.folder64);
        if (mode >= 0 && (best < 0 || mode < best)) {
            best = mode;
        }
    }

    Report.toConsole = 0; /* the lists are long: they go to the report only */
    Put("\r\n[libraries: name, version, functions]\r\n");
    libraries = EachProgram(Computer.folder, ".dll", PutLibrary);
    PutFunctions();
    Flush();
    Report.toConsole = Report.console != 0 && Report.console != INVALID_HANDLE_VALUE;
    if (Report.file != INVALID_HANDLE_VALUE) {
        CloseHandle(Report.file);
    }
    Report.file = INVALID_HANDLE_VALUE;
    Put("\r\nWindows' own libraries: ");
    PutNumber(libraries);
    PutLine("\r\nreport: ", path[0] != 0 && !Report.failed ? path : "not written (is this disk full or write-protected?)");
    if (path[0] == 0 || Report.failed) {
        return 10;
    }
    return best < 0 ? 0 : best;
}

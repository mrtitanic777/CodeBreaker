/* Windows alone, without a C library: a file written, read and measured. */
#include <windows.h>

static void say(LPCSTR text)
{
    DWORD done;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), text, lstrlen(text), &done, NULL);
}

void start(void)
{
    char folder[MAX_PATH], name[MAX_PATH];
    static char line[80];
    WIN32_FIND_DATA found;
    HANDLE file, search;
    DWORD done;

    GetTempPath(sizeof folder, folder);
    GetTempFileName(folder, "cba", 0, name);
    file = CreateFile(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) ExitProcess(1);
    WriteFile(file, "one two three", 13, &done, NULL);
    SetFilePointer(file, 4, NULL, FILE_BEGIN);
    ReadFile(file, line, 3, &done, NULL);
    CloseHandle(file);
    say(line);
    search = FindFirstFile(name, &found);
    FindClose(search);
    wsprintf(line, "\n%lu bytes, %d for the search\n", found.nFileSizeLow, (int)sizeof found);
    say(line);
    say(DeleteFile(name) ? "gone\n" : "still there\n");
    ExitProcess(7);
}

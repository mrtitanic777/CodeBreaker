// Platform on Windows: the program's folder and the files in a folder.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "CbPlatform.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::string Narrow(const wchar_t* text) {
    int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 0) {
        return {};
    }
    std::string narrow(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, narrow.data(), length, nullptr, nullptr);
    narrow.pop_back();
    return narrow;
}

std::wstring Widen(const std::string& text) {
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, wide.data(), length);
    wide.pop_back();
    return wide;
}

CbStatus CopyOut(const std::string& text, char* buffer, size_t capacity, size_t* required) {
    if (required != nullptr) {
        *required = text.size() + 1;
    }
    if (buffer == nullptr || capacity < text.size() + 1) {
        return CB_STATUS_BUFFER_TOO_SMALL;
    }
    std::memcpy(buffer, text.c_str(), text.size() + 1);
    return CB_STATUS_SUCCESS;
}

}  // namespace

extern "C" CbStatus CB_CALL CbPlatform_GetProgramFolder(char* path, size_t capacity, size_t* required) {
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return CB_STATUS_IO_ERROR;
        }
        if (length < buffer.size()) {
            break;
        }
        buffer.resize(buffer.size() * 2);
    }
    std::string program = Narrow(buffer.data());
    return CopyOut(program.substr(0, program.find_last_of("\\/")), path, capacity, required);
}

extern "C" CbStatus CB_CALL CbPlatform_FindFiles(const char* folder, const char* pattern, uint32_t index, char* name,
                                                 size_t capacity, size_t* required) {
    if (folder == nullptr || pattern == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    std::wstring search = Widen(std::string(folder) + "\\" + pattern);
    WIN32_FIND_DATAW found{};
    HANDLE find = FindFirstFileW(search.c_str(), &found);
    if (find == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_FILE_NOT_FOUND ? CB_STATUS_NO_MORE_ENTRIES : CB_STATUS_FILE_NOT_FOUND;
    }
    std::vector<std::string> names;
    do {
        if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            names.push_back(Narrow(found.cFileName));
        }
    } while (FindNextFileW(find, &found));
    FindClose(find);
    std::sort(names.begin(), names.end());
    if (index >= names.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    return CopyOut(names[index], name, capacity, required);
}

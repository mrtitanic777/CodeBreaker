#include "decompiler/csharp/csharp_console.hpp"

#include <cstdint>
#include <cstdio>
#include <string>

#include <windows.h>

#include "core/env.hpp"

namespace cb::dotnet::decompiler::csharp {

namespace {

LONG WINAPI print_crash(EXCEPTION_POINTERS* info) {
    std::fprintf(stderr, "crash %08lx at rva %llx\n", info->ExceptionRecord->ExceptionCode,
                 static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress) -
                                                 reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr))));
    void* frames[64];
    const USHORT count = CaptureStackBackTrace(0, 64, frames, nullptr);
    for (USHORT i = 0; i < count; i++)
        std::fprintf(stderr, "  rva %llx\n", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(frames[i]) -
                                                                              reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr))));
    return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

std::string encode_like_console(const std::string& utf8) {
    int code_page = 65001;
    if (const auto env = env::get("CB_DN_CS_CODEPAGE")) code_page = std::stoi(*env);
    if (code_page == 65001 || utf8.empty()) return utf8;
    const int wide_count = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(wide_count), L' ');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), wide_count);
    const int count = WideCharToMultiByte(static_cast<UINT>(code_page), 0, wide.data(), wide_count, nullptr, 0, nullptr, nullptr);
    std::string bytes(static_cast<std::size_t>(count), ' ');
    WideCharToMultiByte(static_cast<UINT>(code_page), 0, wide.data(), wide_count, bytes.data(), count, nullptr, nullptr);
    return bytes;
}

void install_crash_filter() { SetUnhandledExceptionFilter(&print_crash); }

}  // namespace cb::dotnet::decompiler::csharp

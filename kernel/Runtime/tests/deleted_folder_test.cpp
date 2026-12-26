// A folder deleted while another program still has it open, made again. cb-unity: alone (windows.h has a macro for `far`)
#ifdef _WIN32
#include <chrono>
#include <thread>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/fs.hpp"
#include "core/testing.hpp"

using namespace cb;
namespace stdfs = std::filesystem;

CB_TEST("core.fs.make_dirs_waits_for_a_folder_being_deleted", [] {
    fs::ScopedTempDir dir("cbfs");
    const stdfs::path folder = dir.path() / "again";
    fs::make_dirs(folder);
    const auto open = [&folder](DWORD access, DWORD flags = 0) {
        return CreateFileW(folder.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | flags, nullptr);
    };
    const HANDLE reader = open(GENERIC_READ);   // (as a virus scanner has it)
    const HANDLE deleter = open(DELETE, FILE_FLAG_DELETE_ON_CLOSE);
    CB_CHECK(reader != INVALID_HANDLE_VALUE && deleter != INVALID_HANDLE_VALUE);
    CloseHandle(deleter);
    const bool made_at_once = CreateDirectoryW(folder.c_str(), nullptr) != 0;
    CB_CHECK(!made_at_once);
    std::jthread closes([reader] {
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        CloseHandle(reader);
    });
    fs::make_dirs(folder);
    CB_CHECK(stdfs::is_directory(folder));
});
#endif

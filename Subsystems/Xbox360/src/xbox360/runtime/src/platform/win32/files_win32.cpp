// platform.h's files and volumes on Windows.
#include "platform/platform.h"

#include <windows.h>
#include <winioctl.h>

#include <format>

namespace platform
{
    namespace
    {
        HANDLE H(File file) { return reinterpret_cast<HANDLE>(file); }

        uint64_t U64(const FILETIME& t) { return uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime; }

        // USB when the volume's disk sits on a USB bus (IOCTL_STORAGE_QUERY_PROPERTY: BusType); GetDriveType alone cannot
        // tell, USB hard drives report DRIVE_FIXED.
        bool OnUsbBus(const std::filesystem::path& root)
        {
            const std::wstring device = L"\\\\.\\" + root.wstring().substr(0, 2);
            const HANDLE h = CreateFileW(device.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                return false;
            STORAGE_PROPERTY_QUERY query{};
            query.PropertyId = StorageDeviceProperty;
            query.QueryType = PropertyStandardQuery;
            alignas(8) uint8_t buffer[1024] = {};
            DWORD bytes = 0;
            const bool ok = DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), buffer, sizeof(buffer), &bytes,
                                            nullptr) && bytes >= sizeof(STORAGE_DEVICE_DESCRIPTOR);
            CloseHandle(h);
            return ok && reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buffer)->BusType == BusTypeUsb;
        }
    }

    // ---- files ----

    File OpenFile(const std::filesystem::path& path, bool write, OpenMode mode, bool directory)
    {
        DWORD disposition = OPEN_EXISTING;
        if (!directory)
            switch (mode)
            {
            case OpenMode::kCreateNew: disposition = CREATE_NEW; break;
            case OpenMode::kCreateAlways: disposition = CREATE_ALWAYS; break;
            case OpenMode::kOpenAlways: disposition = OPEN_ALWAYS; break;
            case OpenMode::kTruncateExisting: disposition = TRUNCATE_EXISTING; break;
            default: disposition = OPEN_EXISTING; break;
            }
        const DWORD access = write && !directory ? (GENERIC_READ | GENERIC_WRITE | DELETE) : GENERIC_READ;
        const HANDLE h = CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                     disposition, directory ? FILE_FLAG_BACKUP_SEMANTICS : FILE_ATTRIBUTE_NORMAL, nullptr);
        return h == INVALID_HANDLE_VALUE ? kNoFile : reinterpret_cast<File>(h);
    }

    void CloseFile(File file)
    {
        if (file != kNoFile)
            CloseHandle(H(file));
    }

    int64_t ReadFileAt(File file, uint64_t offset, void* buffer, size_t size)
    {
        OVERLAPPED ov{};
        ov.Offset = DWORD(offset);
        ov.OffsetHigh = DWORD(offset >> 32);
        DWORD read = 0;
        if (!ReadFile(H(file), buffer, DWORD(size), &read, &ov))
            return GetLastError() == ERROR_HANDLE_EOF ? 0 : -1;
        return read;
    }

    int64_t WriteFileAt(File file, uint64_t offset, const void* buffer, size_t size)
    {
        OVERLAPPED ov{};
        ov.Offset = DWORD(offset);
        ov.OffsetHigh = DWORD(offset >> 32);
        DWORD written = 0;
        if (!WriteFile(H(file), buffer, DWORD(size), &written, &ov))
            return -1;
        return written;
    }

    bool SetFileSize(File file, uint64_t size)
    {
        FILE_END_OF_FILE_INFO end{};
        end.EndOfFile.QuadPart = int64_t(size);
        return SetFileInformationByHandle(H(file), FileEndOfFileInfo, &end, sizeof end) != FALSE;
    }

    bool FlushFile(File file)
    {
        return FlushFileBuffers(H(file)) != FALSE;
    }

    bool SetFileBasics(File file, uint64_t created, uint64_t accessed, uint64_t written, uint64_t changed, uint32_t attributes)
    {
        FILE_BASIC_INFO basic{};
        basic.CreationTime.QuadPart = int64_t(created);
        basic.LastAccessTime.QuadPart = int64_t(accessed);
        basic.LastWriteTime.QuadPart = int64_t(written);
        basic.ChangeTime.QuadPart = int64_t(changed);
        basic.FileAttributes = attributes;
        return SetFileInformationByHandle(H(file), FileBasicInfo, &basic, sizeof basic) != FALSE;
    }

    bool SetDeleteOnClose(File file, bool remove)
    {
        FILE_DISPOSITION_INFO disposition{ remove };
        return SetFileInformationByHandle(H(file), FileDispositionInfo, &disposition, sizeof disposition) != FALSE;
    }

    bool RenamePath(const std::filesystem::path& from, const std::filesystem::path& to, bool replace)
    {
        return MoveFileExW(from.c_str(), to.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0) != FALSE;
    }

    FileInfo StatPath(const std::filesystem::path& path)
    {
        FileInfo info;
        WIN32_FILE_ATTRIBUTE_DATA data;
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
            return info;
        info.exists = true;
        info.directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        info.size = uint64_t(data.nFileSizeHigh) << 32 | data.nFileSizeLow;
        info.created = U64(data.ftCreationTime);
        info.accessed = U64(data.ftLastAccessTime);
        info.written = U64(data.ftLastWriteTime);
        info.attributes = data.dwFileAttributes & 0x37;
        return info;
    }

    // ---- volumes ----

    bool DiskSpace(const std::filesystem::path& path, uint64_t& freeBytes, uint64_t& totalBytes)
    {
        ULARGE_INTEGER free{}, total{};
        if (!GetDiskFreeSpaceExW(path.c_str(), &free, &total, nullptr))
            return false;
        freeBytes = free.QuadPart;
        totalBytes = total.QuadPart;
        return true;
    }

    std::filesystem::path VolumeRoot(const std::filesystem::path& path)
    {
        wchar_t volume[MAX_PATH] = {};
        if (!GetVolumePathNameW(path.c_str(), volume, MAX_PATH))
            return {};
        return volume;
    }

    bool VolumeInfo(const std::filesystem::path& root, Volume& volume)
    {
        wchar_t label[MAX_PATH + 1] = {};
        DWORD serial = 0;
        if (!GetVolumeInformationW(root.c_str(), label, MAX_PATH + 1, &serial, nullptr, nullptr, nullptr, 0))
            return false;
        volume.root = root;
        volume.label = reinterpret_cast<const char16_t*>(label);
        volume.serial = serial;
        volume.usb = GetDriveTypeW(root.c_str()) == DRIVE_REMOVABLE || OnUsbBus(root);
        return true;
    }

    std::vector<Volume> Volumes(std::vector<std::string>* skipped)
    {
        std::vector<Volume> out;
        wchar_t drives[512] = {};
        GetLogicalDriveStringsW(511, drives);
        for (const wchar_t* d = drives; *d; d += wcslen(d) + 1)
        {
            const std::filesystem::path root = d;
            const UINT type = GetDriveTypeW(d);
            if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE)
            {
                if (skipped)
                    skipped->push_back(std::format("{} skipped (drive type {}: optical, network and RAM drives are not storage "
                                                   "devices)", root.string(), type));
                continue;
            }
            Volume volume;
            if (!VolumeInfo(root, volume))
            {
                if (skipped)
                    skipped->push_back(std::format("{} skipped (no medium: error {})", root.string(), GetLastError()));
                continue;
            }
            out.push_back(std::move(volume));
        }
        return out;
    }
}

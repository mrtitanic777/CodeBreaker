// The `list` and `extract` commands over Core's volumes.
#include "VolumeCommand.hpp"

#include "CodeBreaker.h"

#include <cstdint>
#include <fstream>
#include <iomanip>
#include <string>
#include <vector>

namespace Shell {
namespace {

// Closes a handle when it goes.
class Handle {
public:
    Handle() = default;
    ~Handle() {
        if (handle_ != CB_INVALID_HANDLE) {
            CbCore_CloseHandle(handle_);
        }
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    CbHandle* operator&() { return &handle_; }
    operator CbHandle() const { return handle_; }

private:
    CbHandle handle_ = CB_INVALID_HANDLE;
};

void PrintVolume(CbHandle volume, std::uint32_t index, std::ostream& out) {
    CbVolumeInfo info{};
    info.size = sizeof info;
    if (CB_FAILED(CbCore_QueryVolume(volume, &info))) {
        return;
    }
    out << "Volume " << index << ": " << info.kind;
    if (info.label[0] != '\0') {
        out << ", label " << info.label;
    }
    if (info.where[0] != '\0') {
        out << ", " << info.where;
    }
    out << " (" << info.entryCount << " entries)\n";
    for (std::uint32_t i = 0;; ++i) {
        CbEntryInfo entry{};
        entry.size = sizeof entry;
        if (CbCore_EnumerateEntries(volume, i, &entry) != CB_STATUS_SUCCESS) {
            break;
        }
        out << "  " << std::left << std::setw(16) << entry.when << ' ' << std::right << std::setw(12);
        if ((entry.flags & CB_ENTRY_DIRECTORY) != 0) {
            out << "<dir>";
        } else {
            out << entry.fileSize;
        }
        out << "  " << entry.path << '\n';
    }
}

}  // namespace

int ListVolumes(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors) {
    if (arguments.size() != 2) {
        errors << "usage: CodeBreaker list <file>\n";
        return 2;
    }
    for (std::uint32_t index = 0;; ++index) {
        Handle volume;
        const CbStatus status = CbCore_OpenVolume(arguments[1].c_str(), index, 0, &volume);
        if (status == CB_STATUS_NO_MORE_ENTRIES && index > 0) {
            return 0;
        }
        if (CB_FAILED(status)) {
            errors << "CodeBreaker: " << arguments[1] << ": " << CbSdk_GetStatusName(status) << '\n';
            return 1;
        }
        if (index > 0) {
            out << '\n';
        }
        PrintVolume(volume, index, out);
    }
}

int ExtractEntry(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors) {
    std::uint32_t volumeIndex = 0;
    std::vector<std::string> plain;
    for (std::size_t i = 1; i < arguments.size(); ++i) {
        if (arguments[i] == "--volume" && i + 1 < arguments.size()) {
            volumeIndex = static_cast<std::uint32_t>(std::stoul(arguments[++i]));
        } else {
            plain.push_back(arguments[i]);
        }
    }
    if (plain.size() != 3) {
        errors << "usage: CodeBreaker extract-file <file> <path in the volume> <output file> [--volume <n>]\n";
        return 2;
    }
    Handle volume;
    CbStatus status = CbCore_OpenVolume(plain[0].c_str(), volumeIndex, 0, &volume);
    if (CB_FAILED(status)) {
        errors << "CodeBreaker: " << plain[0] << ": " << CbSdk_GetStatusName(status) << '\n';
        return 1;
    }
    for (std::uint32_t i = 0;; ++i) {
        CbEntryInfo entry{};
        entry.size = sizeof entry;
        if (CbCore_EnumerateEntries(volume, i, &entry) != CB_STATUS_SUCCESS) {
            break;
        }
        if (plain[1] != entry.path || (entry.flags & CB_ENTRY_DIRECTORY) != 0) {
            continue;
        }
        std::ofstream file(plain[2], std::ios::binary);
        std::vector<char> buffer(1 << 20);
        std::uint64_t offset = 0;
        for (;;) {
            std::size_t read = 0;
            status = CbCore_ReadEntry(volume, i, offset, buffer.data(), buffer.size(), &read);
            if (CB_FAILED(status)) {
                errors << "CodeBreaker: " << plain[1] << ": " << CbSdk_GetStatusName(status) << '\n';
                return 1;
            }
            if (read == 0) {
                break;
            }
            file.write(buffer.data(), static_cast<std::streamsize>(read));
            offset += read;
        }
        if (!file) {
            errors << "CodeBreaker: " << plain[2] << ": cannot write\n";
            return 1;
        }
        out << plain[1] << ": " << offset << " bytes to " << plain[2] << '\n';
        return 0;
    }
    errors << "CodeBreaker: " << plain[0] << ": no file " << plain[1] << " in volume " << volumeIndex << '\n';
    return 1;
}

}  // namespace Shell

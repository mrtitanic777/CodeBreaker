// CbSdk_EnumerateProcessors and CbSdk_Disassemble: the Source subsystem's processor table (source/processors.hpp),
// the one disassembler, behind the SDK's C functions. No exception leaves them.
#include "CodeBreaker.h"

#include "decompile/capstone_provider.hpp"
#include "source/processors.hpp"

#include <cstdio>
#include <exception>
#include <mutex>
#include <string>

namespace {

// The Capstone API the x86 rows read through is answered by CodeBreaker's own disassembler, once it is installed: a
// program of the old tree did that in its main(); the SDK does it before its first read.
void InstallDisassembler() {
    static std::once_flag installed;
    std::call_once(installed, [] { cb::decompile::install_capstone_provider(); });
}

void CopyText(char* target, std::size_t capacity, std::string_view text) {
    std::snprintf(target, capacity, "%.*s", static_cast<int>(text.size()), text.data());
}

}  // namespace

extern "C" CbStatus CbSdk_EnumerateProcessors(uint32_t index, CbProcessorInfo* info) {
    if (info == nullptr || info->size < sizeof(CbProcessorInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    const auto all = cb::source::processors::all();
    if (index >= all.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    const auto& processor = all[index];
    std::string aliases;
    for (std::string_view alias : processor.aliases) {
        aliases += (aliases.empty() ? "" : ", ") + std::string(alias);
    }
    info->flags = processor.big_endian ? CB_PROCESSOR_BIG_ENDIAN : 0u;
    CopyText(info->name, sizeof info->name, processor.name);
    CopyText(info->aliases, sizeof info->aliases, aliases);
    CopyText(info->summary, sizeof info->summary, processor.summary);
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CbSdk_Disassemble(const char* processor, const uint8_t* bytes, size_t size, uint64_t address,
                                      uint32_t count, CbSdkInstructionVisitor visitor, void* context) {
    if (processor == nullptr || (bytes == nullptr && size != 0) || visitor == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    const cb::source::processors::Processor* found = cb::source::processors::lookup(processor);
    if (found == nullptr) {
        return CB_STATUS_OBJECT_NAME_NOT_FOUND;
    }
    try {
        InstallDisassembler();
        for (const auto& line : found->disassemble(cb::ByteView(bytes, size), address, count)) {
            if (visitor(context, line.address, line.bytes.data(), line.bytes.size(), line.text.c_str()) != 0) {
                break;
            }
        }
        return CB_STATUS_SUCCESS;
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    } catch (const std::exception&) {
        return CB_STATUS_IO_ERROR;
    }
}

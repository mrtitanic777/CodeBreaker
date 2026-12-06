// cb-unity: alone
// emulate/a64.cpp -- the AArch64 address space and Horizon kernel calls of the Switch lane (emulate/a64.hpp); the instructions run on the p-code core (cpu/pcode_cpu_a64).
#include "emulate/a64.hpp"

#include <algorithm>
#include <format>

namespace cb::emulate::a64 {

using u64 = std::uint64_t;
using i64 = std::int64_t;
using u32 = std::uint32_t;

// ---- memory ---------------------------------------------------------------------------------------------------------------------------------------------------

Memory::Memory(Regions regions) : shared_(std::move(regions)) {
    if (shared_)
        for (const Region& r : *shared_) ranges_.push_back({r.address, r.address + r.bytes.size(), r.writable});
}

const Memory::Range* Memory::find(u64 address) const {
    for (const Range& r : ranges_)
        if (address >= r.lo && address < r.hi) return &r;
    return nullptr;
}

void Memory::map_writable(u64 address, u64 size) { ranges_.push_back({address, address + size, true}); }
void Memory::map_zero(u64 address, u64 size) { ranges_.push_back({address, address + size, false}); }

std::uint8_t Memory::base_byte(u64 address) const {
    if (shared_) {
        for (const Region& r : *shared_)
            if (address >= r.address && address - r.address < r.bytes.size()) return r.bytes[static_cast<std::size_t>(address - r.address)];
    }
    return 0;
}

std::uint8_t Memory::byte(u64 address) const {
    const auto it = pages_.find(address >> 12);
    if (it != pages_.end()) return (*it->second)[address & 0xFFF];
    return base_byte(address);
}

Memory::Page& Memory::page_for_write(u64 address) {
    std::unique_ptr<Page>& p = pages_[address >> 12];
    if (!p) {
        p = std::make_unique<Page>();
        const u64 base = address & ~0xFFFull;
        for (unsigned i = 0; i < 4096; ++i) (*p)[i] = base_byte(base + i);
    }
    return *p;
}

bool Memory::mapped(u64 address) const { return find(address) != nullptr; }
bool Memory::writable(u64 address) const {
    const Range* r = find(address);
    return r && r->writable;
}

bool Memory::read_bytes(u64 address, std::size_t n, std::uint8_t* out) const {
    for (std::size_t i = 0; i < n; ++i) {
        if (!find(address + i)) return false;
        out[i] = byte(address + i);
    }
    return true;
}

bool Memory::write_bytes(u64 address, const std::uint8_t* data, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i)
        if (!writable(address + i)) return false;
    for (std::size_t i = 0; i < n; ++i) page_for_write(address + i)[(address + i) & 0xFFF] = data[i];
    return true;
}

bool Memory::read(u64 address, unsigned size, u64& value) const {
    std::uint8_t b[8] = {};
    if (!read_bytes(address, size, b)) return false;
    value = 0;
    for (unsigned i = 0; i < size; ++i) value |= static_cast<u64>(b[i]) << (8 * i);
    return true;
}

bool Memory::write(u64 address, unsigned size, u64 value) {
    std::uint8_t b[8];
    for (unsigned i = 0; i < size; ++i) b[i] = static_cast<std::uint8_t>(value >> (8 * i));
    return write_bytes(address, b, size);
}

std::vector<std::pair<u64, std::uint8_t>> Memory::changes(std::size_t limit) const {
    std::vector<std::pair<u64, std::uint8_t>> out;
    for (const auto& [page, data] : pages_) {
        for (unsigned i = 0; i < 4096 && out.size() < limit; ++i) {
            const u64 a = (page << 12) + i;
            if ((*data)[i] != base_byte(a)) out.emplace_back(a, (*data)[i]);
        }
        if (out.size() >= limit) break;
    }
    return out;
}

// ---- the kernel's calls ---------------------------------------------------------------------------------------------------------------------------------------

std::string_view svc_name(std::uint32_t n) {
    static const std::map<std::uint32_t, const char*> names = {
        {0x01, "SetHeapSize"}, {0x02, "SetMemoryPermission"}, {0x03, "SetMemoryAttribute"}, {0x04, "MapMemory"}, {0x05, "UnmapMemory"}, {0x06, "QueryMemory"},
        {0x07, "ExitProcess"}, {0x08, "CreateThread"}, {0x09, "StartThread"}, {0x0A, "ExitThread"}, {0x0B, "SleepThread"}, {0x0C, "GetThreadPriority"},
        {0x0D, "SetThreadPriority"}, {0x0E, "GetThreadCoreMask"}, {0x0F, "SetThreadCoreMask"}, {0x10, "GetCurrentProcessorNumber"}, {0x11, "SignalEvent"},
        {0x12, "ClearEvent"}, {0x13, "MapSharedMemory"}, {0x14, "UnmapSharedMemory"}, {0x15, "CreateTransferMemory"}, {0x16, "CloseHandle"}, {0x17, "ResetSignal"},
        {0x18, "WaitSynchronization"}, {0x19, "CancelSynchronization"}, {0x1A, "ArbitrateLock"}, {0x1B, "ArbitrateUnlock"}, {0x1C, "WaitProcessWideKeyAtomic"},
        {0x1D, "SignalProcessWideKey"}, {0x1E, "GetSystemTick"}, {0x1F, "ConnectToNamedPort"}, {0x20, "SendSyncRequestLight"}, {0x21, "SendSyncRequest"},
        {0x22, "SendSyncRequestWithUserBuffer"}, {0x23, "SendAsyncRequestWithUserBuffer"}, {0x24, "GetProcessId"}, {0x25, "GetThreadId"}, {0x26, "Break"},
        {0x27, "OutputDebugString"}, {0x28, "ReturnFromException"}, {0x29, "GetInfo"}, {0x2A, "FlushEntireDataCache"}, {0x2B, "FlushDataCache"}, {0x2C, "MapPhysicalMemory"},
        {0x2D, "UnmapPhysicalMemory"}, {0x2E, "GetFutureThreadInfo"}, {0x2F, "GetLastThreadInfo"}, {0x30, "GetResourceLimitLimitValue"},
        {0x31, "GetResourceLimitCurrentValue"}, {0x32, "SetThreadActivity"}, {0x33, "GetThreadContext3"}, {0x34, "WaitForAddress"}, {0x35, "SignalToAddress"},
        {0x36, "SynchronizePreemptionState"}, {0x37, "GetResourceLimitPeakValue"}, {0x40, "CreateSession"}, {0x41, "AcceptSession"}, {0x42, "ReplyAndReceiveLight"},
        {0x43, "ReplyAndReceive"}, {0x44, "ReplyAndReceiveWithUserBuffer"}, {0x45, "CreateEvent"}, {0x4B, "CreateCodeMemory"}, {0x4C, "ControlCodeMemory"},
        {0x4D, "SleepSystem"}, {0x4E, "ReadWriteRegister"}, {0x4F, "SetProcessActivity"}, {0x50, "CreateSharedMemory"}, {0x51, "MapTransferMemory"},
        {0x52, "UnmapTransferMemory"}, {0x53, "CreateInterruptEvent"}, {0x54, "QueryPhysicalAddress"}, {0x55, "QueryIoMapping"}, {0x56, "CreateDeviceAddressSpace"},
        {0x57, "AttachDeviceAddressSpace"}, {0x58, "DetachDeviceAddressSpace"}, {0x59, "MapDeviceAddressSpaceByForce"}, {0x5A, "MapDeviceAddressSpaceAligned"},
        {0x5C, "UnmapDeviceAddressSpace"}, {0x5D, "InvalidateProcessDataCache"}, {0x5E, "StoreProcessDataCache"}, {0x5F, "FlushProcessDataCache"},
        {0x60, "DebugActiveProcess"}, {0x61, "BreakDebugProcess"}, {0x62, "TerminateDebugProcess"}, {0x63, "GetDebugEvent"}, {0x64, "ContinueDebugEvent"},
        {0x65, "GetProcessList"}, {0x66, "GetThreadList"}, {0x67, "GetDebugThreadContext"}, {0x68, "SetDebugThreadContext"}, {0x69, "QueryDebugProcessMemory"},
        {0x6A, "ReadDebugProcessMemory"}, {0x6B, "WriteDebugProcessMemory"}, {0x6C, "SetHardwareBreakPoint"}, {0x6D, "GetDebugThreadParam"}, {0x6F, "GetSystemInfo"},
        {0x70, "CreatePort"}, {0x71, "ManageNamedPort"}, {0x72, "ConnectToPort"}, {0x73, "SetProcessMemoryPermission"}, {0x74, "MapProcessMemory"},
        {0x75, "UnmapProcessMemory"}, {0x76, "QueryProcessMemory"}, {0x77, "MapProcessCodeMemory"}, {0x78, "UnmapProcessCodeMemory"}, {0x79, "CreateProcess"},
        {0x7A, "StartProcess"}, {0x7B, "TerminateProcess"}, {0x7C, "GetProcessInfo"}, {0x7D, "CreateResourceLimit"}, {0x7E, "SetResourceLimitLimitValue"},
        {0x7F, "CallSecureMonitor"}};
    const auto it = names.find(n);
    return it == names.end() ? std::string_view() : std::string_view(it->second);
}

std::string describe_ipc(Cpu& cpu) {
    const u64 tls = cpu.regs.tpidrro_el0;
    if (tls == 0) return {};
    u64 h0 = 0, h1 = 0;
    if (!cpu.memory().read(tls, 4, h0) || !cpu.memory().read(tls + 4, 4, h1)) return {};
    const unsigned type = static_cast<unsigned>(h0 & 0xFFFF);
    if (type != 4 && type != 6 && type != 0 && type != 2 && type != 1 && type != 5) return {};
    const unsigned x = (h0 >> 16) & 15, a = (h0 >> 20) & 15, b = (h0 >> 24) & 15, w = (h0 >> 28) & 15;
    std::size_t at = 8;
    if (h1 & 0x80000000u) {
        u64 hd = 0;
        if (!cpu.memory().read(tls + at, 4, hd)) return {};
        at += 4;
        if (hd & 1) at += 8;                    // process id
        at += 4 * ((hd >> 1) & 15);             // copy handles
        at += 4 * ((hd >> 5) & 15);             // move handles
    }
    at += 8 * x + 12 * (a + b + w);
    at = (at + 15) & ~std::size_t{15};
    u64 magic = 0, cmd = 0;
    if (!cpu.memory().read(tls + at, 4, magic) || !cpu.memory().read(tls + at + 8, 4, cmd)) return {};
    if (type == 2) return "ipc close";
    if (magic != 0x49434653u) return std::format("ipc type {}", type);
    std::string out = std::format("ipc request cmd {}", cmd);
    if (cmd == 1 && ((h1 & 0x3FF) >= 6)) {   // sm: GetService takes a name of 8 characters
        std::uint8_t name[8] = {};
        if (cpu.memory().read_bytes(tls + at + 16, 8, name)) {
            std::string n;
            for (const std::uint8_t c : name)
                if (c >= 32 && c < 127) n += static_cast<char>(c);
            if (!n.empty()) out += " '" + n + "'";
        }
    }
    return out;
}

bool horizon_svc(Cpu& cpu, SvcCall& call) {
    Registers& r = cpu.regs;
    r.x[0] = 0;
    switch (call.number) {
        case 0x07:
        case 0x0A:
        case 0x26: return false;
        case 0x01: {
            const u64 size = std::max<u64>(call.args[1], 0x200000);
            cpu.memory().map_writable(kHeapBase, (size + 0x1FFFFF) & ~u64{0x1FFFFF});
            r.x[1] = kHeapBase;
            break;
        }
        case 0x1E: {
            cpu.counter += 1000;
            r.x[0] = cpu.counter;
            break;
        }
        case 0x21: call.note = describe_ipc(cpu); break;
        case 0x1F: {
            std::uint8_t name[12] = {};
            if (cpu.memory().read_bytes(call.args[1], 11, name)) {
                std::string n;
                for (const std::uint8_t c : name)
                    if (c >= 32 && c < 127) n += static_cast<char>(c);
                call.note = "port '" + n + "'";
            }
            r.x[1] = 0xD0000001;
            break;
        }
        case 0x08:
        case 0x15:
        case 0x45:
        case 0x50: r.x[1] = 0xD0000002; break;
        case 0x18: r.x[1] = 0; break;
        case 0x29: r.x[1] = 0; break;
        default: break;
    }
    return true;
}

std::string RunResult::exit() const {
    switch (end) {
        case End::Return: return "return";
        case End::Stopped: return "stopped: " + reason;
        default: return "limit";
    }
}

}  // namespace cb::emulate::a64

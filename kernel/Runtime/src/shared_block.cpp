// The Windows implementation of core/shared_block.hpp (a named section of the page file, and a named mutex for who makes it), and
// each process its own copy elsewhere.

#include "core/shared_block.hpp"

#include <utility>

#ifdef _WIN32
#include <windows.h>

#include <atomic>
#include <cstring>
#include <format>
#include <string_view>

#include "core/win.hpp"
#endif

namespace cb {
namespace {

class OwnBlock final : public SharedBlock {
public:
    explicit OwnBlock(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {
        data_ = bytes_.data();
        size_ = bytes_.size();
    }

private:
    std::vector<std::uint8_t> bytes_;
};

#ifdef _WIN32

struct Header {   // before the bytes
    std::uint64_t size;
    std::atomic<std::uint32_t> ready;   // kReady once the bytes are all there
    std::uint32_t unused;
};
static_assert(sizeof(Header) == 16);
constexpr std::uint32_t kReady = 0x4B4C4243;
constexpr DWORD kLongest = 30'000;   // (longer than any block takes to make: whoever makes it is stopped, and this process helps itself)

class SectionBlock final : public SharedBlock {
public:
    SectionBlock(HANDLE section, const void* view, std::size_t size) : section_(section), view_(view) {
        data_ = static_cast<const std::uint8_t*>(view) + sizeof(Header);
        size_ = size;
        shared_ = true;
    }
    ~SectionBlock() override {
        UnmapViewOfFile(view_);
        CloseHandle(section_);
    }

private:
    HANDLE section_;
    const void* view_;
};

// The name as Windows' objects have it, with which build of the program it is: the linker's stamp of the file this code is in.
std::wstring object_name(std::string_view kind, std::string_view name) {
    static const std::string build = [] {
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&object_name), &module);
        const auto* base = reinterpret_cast<const std::uint8_t*>(module);
        const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
        return std::format("{:x}-{:x}-{:x}", pe->FileHeader.TimeDateStamp, pe->OptionalHeader.SizeOfImage, pe->OptionalHeader.CheckSum);
    }();
    return win::to_wide(std::format("Local\\CodeBreaker-{}-{}-{}", kind, build, name));
}

// The section mapped, if its bytes are all there. Takes the handle.
std::shared_ptr<const SharedBlock> mapped(HANDLE section) {
    if (section == nullptr) return nullptr;
    const void* view = MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0);
    if (view != nullptr) {
        const auto* header = static_cast<const Header*>(view);
        MEMORY_BASIC_INFORMATION region{};
        if (header->ready.load(std::memory_order_acquire) == kReady && VirtualQuery(view, &region, sizeof(region)) != 0 &&
            header->size <= region.RegionSize - sizeof(Header))
            return std::make_shared<SectionBlock>(section, view, static_cast<std::size_t>(header->size));
        UnmapViewOfFile(view);
    }
    CloseHandle(section);
    return nullptr;
}

std::shared_ptr<const SharedBlock> put(const std::wstring& name, const std::vector<std::uint8_t>& bytes) {
    const std::uint64_t whole = sizeof(Header) + bytes.size();
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, static_cast<DWORD>(whole >> 32), static_cast<DWORD>(whole), name.c_str());
    if (section == nullptr) return nullptr;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {   // (somebody was given up on, and is at it still)
        CloseHandle(section);
        return nullptr;
    }
    void* view = MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0);
    if (view == nullptr) {
        CloseHandle(section);
        return nullptr;
    }
    auto* header = static_cast<Header*>(view);
    header->size = bytes.size();
    if (!bytes.empty()) std::memcpy(static_cast<std::uint8_t*>(view) + sizeof(Header), bytes.data(), bytes.size());
    header->ready.store(kReady, std::memory_order_release);
    UnmapViewOfFile(view);
    return mapped(section);   // (read-only from here on)
}

class Turn {   // one process, and one thread of it, at a time
public:
    explicit Turn(const std::wstring& name) : mutex_(CreateMutexW(nullptr, FALSE, name.c_str())) {
        if (mutex_ == nullptr) return;
        const DWORD got = WaitForSingleObject(mutex_, kLongest);
        mine_ = got == WAIT_OBJECT_0 || got == WAIT_ABANDONED;
    }
    ~Turn() {
        if (mine_) ReleaseMutex(mutex_);
        if (mutex_ != nullptr) CloseHandle(mutex_);
    }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
    bool mine() const { return mine_; }

private:
    HANDLE mutex_;
    bool mine_ = false;
};

#endif

}  // namespace

std::shared_ptr<const SharedBlock> SharedBlock::own(std::vector<std::uint8_t> bytes) { return std::make_shared<OwnBlock>(std::move(bytes)); }

#ifdef _WIN32

std::shared_ptr<const SharedBlock> SharedBlock::find(const std::string& name) {
    return mapped(OpenFileMappingW(FILE_MAP_READ, FALSE, object_name("block", name).c_str()));
}

std::shared_ptr<const SharedBlock> SharedBlock::find_or_make(const std::string& name, const std::function<std::vector<std::uint8_t>()>& make) {
    if (auto there = find(name)) return there;
    const Turn turn(object_name("turn", name));
    if (turn.mine())
        if (auto there = find(name)) return there;   // (made while this one waited)
    std::vector<std::uint8_t> bytes = make();
    if (turn.mine())
        if (auto shared = put(object_name("block", name), bytes)) return shared;
    return own(std::move(bytes));
}

#else

std::shared_ptr<const SharedBlock> SharedBlock::find(const std::string&) { return nullptr; }

std::shared_ptr<const SharedBlock> SharedBlock::find_or_make(const std::string&, const std::function<std::vector<std::uint8_t>()>& make) {
    return own(make());
}

#endif

}  // namespace cb

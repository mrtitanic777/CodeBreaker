// core/shared_block.hpp -- bytes that take long to make, made once and read by every CodeBreaker process that runs at the time.
//
// A job is many processes, and each of them needs the same tables (a processor's instructions). A block has a name that says all it was
// made from; the first process that asks for it makes it, the others wait for that and map the same memory, read-only. It is in memory
// alone and is gone when the last process that uses it ends. Where a system has no such thing, or it fails, a process has its own copy.
//
// Read by the decompiler engine too, so this header keeps to C++17.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace cb {

class SharedBlock {
public:
    // The block of this name if another process, or this one, has it now; null if not. Never waits.
    static std::shared_ptr<const SharedBlock> find(const std::string& name);
    // The same, made by `make` if there is none. What is made holds no pointers: it lies at another address in each process.
    // Two builds of the program never share a block, whatever its name.
    static std::shared_ptr<const SharedBlock> find_or_make(const std::string& name, const std::function<std::vector<std::uint8_t>()>& make);
    // Bytes of this process alone, for those who read a block.
    static std::shared_ptr<const SharedBlock> own(std::vector<std::uint8_t> bytes);

    virtual ~SharedBlock() = default;
    SharedBlock(const SharedBlock&) = delete;
    SharedBlock& operator=(const SharedBlock&) = delete;

    const std::uint8_t* data() const { return data_; }   // (aligned to 16 bytes)
    std::size_t size() const { return size_; }
    bool shared() const { return shared_; }              // false: this process's own copy

protected:
    SharedBlock() = default;
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
    bool shared_ = false;
};

}  // namespace cb

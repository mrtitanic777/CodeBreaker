// build/x86masm/base.h -- what every file of the assembler uses: the C library, the names of the integers, and memory that lasts for a run.
#pragma once

#include <cctype>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace cb_wasm {

using uint = unsigned int;
using boolbit = unsigned;
using uint_8 = std::uint8_t;
using uint_16 = std::uint16_t;
using uint_32 = std::uint32_t;
using unsigned_8 = std::uint8_t;
using unsigned_16 = std::uint16_t;
using unsigned_32 = std::uint32_t;

// Texts compared without regard to case, and changed to one.
inline int compare_no_case(const char* a, const char* b, std::size_t length = SIZE_MAX) {
    for (; length != 0; --length, ++a, ++b) {
        const int x = std::tolower(static_cast<unsigned char>(*a)), y = std::tolower(static_cast<unsigned char>(*b));
        if (x != y) return x - y;
        if (x == 0) break;
    }
    return 0;
}
inline char* to_upper(char* text) {
    for (char* p = text; *p != '\0'; ++p) *p = static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
    return text;
}

template <unsigned SIZE, class T>
constexpr T rounded_up(T n) {
    return static_cast<T>((n + (SIZE - 1)) & ~static_cast<T>(SIZE - 1));
}

// Memory without a type yet: it becomes a pointer to what it is assigned to.
class Untyped {
public:
    explicit Untyped(void* memory) : memory_(memory) {}
    template <class T>
    operator T*() const {
        return static_cast<T*>(memory_);
    }

private:
    void* memory_;
};

// The memory of a run: what is not given back is freed when the run ends.
Untyped MemAlloc(std::size_t size);
Untyped MemRealloc(void* memory, std::size_t size);
char* MemStrdup(const char* text);
void MemFree(const void* memory);
inline Untyped MemAllocSafe(std::size_t size) { return MemAlloc(size); }
inline Untyped MemReallocSafe(void* memory, std::size_t size) { return MemRealloc(memory, size); }
inline char* MemStrdupSafe(const char* text) { return MemStrdup(text); }

// Many things of one size.
struct Carver {
    std::size_t size;
    void* free;
};
using carve_t = Carver*;
carve_t CarveCreate(std::size_t size, std::size_t count);
Untyped CarveAlloc(carve_t carver);
void CarveFree(carve_t carver, void* element);
void CarveDestroy(carve_t carver);

// The run cannot go on (its message is out already).
struct Stopped {
    int exit_code = 1;
};

}  // namespace cb_wasm

// build/x86masm/memory.cpp -- see base.h.
#include "build/x86masm/base.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

namespace {

// In front of each piece: the pieces of a run are a ring.
struct alignas(std::max_align_t) Piece {
    Piece* before;
    Piece* after;
};

struct Pieces {
    Piece ring{&ring, &ring};
    Pieces() = default;
    Pieces(const Pieces&) = delete;
    Pieces& operator=(const Pieces&) = delete;
    ~Pieces() {
        while (ring.after != &ring) {
            Piece* const piece = ring.after;
            ring.after = piece->after;
            std::free(piece);
        }
    }
};

void* add(Piece* piece) {
    if (piece == nullptr) throw std::bad_alloc();
    Piece& ring = Run::part<Pieces>().ring;
    piece->before = &ring;
    piece->after = ring.after;
    ring.after->before = piece;
    ring.after = piece;
    return piece + 1;
}

Piece* taken_out(void* memory) {
    Piece* const piece = static_cast<Piece*>(memory) - 1;
    piece->before->after = piece->after;
    piece->after->before = piece->before;
    return piece;
}

}  // namespace

Untyped MemAlloc(std::size_t size) { return Untyped(add(static_cast<Piece*>(std::calloc(1, sizeof(Piece) + size)))); }

Untyped MemRealloc(void* memory, std::size_t size) {
    if (memory == nullptr) return MemAlloc(size);
    return Untyped(add(static_cast<Piece*>(std::realloc(taken_out(memory), sizeof(Piece) + size))));
}

char* MemStrdup(const char* text) {
    if (text == nullptr) return nullptr;
    char* const copy = MemAlloc(std::strlen(text) + 1);
    std::strcpy(copy, text);
    return copy;
}

void MemFree(const void* memory) {
    if (memory != nullptr) std::free(taken_out(const_cast<void*>(memory)));
}

carve_t CarveCreate(std::size_t size, std::size_t) {
    carve_t const carver = MemAlloc(sizeof(Carver));
    carver->size = size;
    return carver;
}

Untyped CarveAlloc(carve_t carver) {
    if (carver->free == nullptr) return MemAlloc(carver->size);
    void* const element = carver->free;
    std::memcpy(&carver->free, element, sizeof(void*));
    return Untyped(element);
}

void CarveFree(carve_t carver, void* element) {
    std::memcpy(element, &carver->free, sizeof(void*));
    carver->free = element;
}

void CarveDestroy(carve_t carver) {
    while (carver->free != nullptr) MemFree(CarveAlloc(carver));
    MemFree(carver);
}

}  // namespace cb_wasm

// cb-unity: alone
// app/Posix/desktop_libraries.cpp -- see desktop_libraries.hpp.
#include "app/Posix/desktop_libraries.hpp"

#include <dlfcn.h>

#include <initializer_list>
#include <optional>

namespace cb::app::window {

namespace {

// Functions of the first library that is here, by name; `whole` once every one asked for was found.
class Source {
public:
    explicit Source(std::initializer_list<const char*> files) {
        for (const char* f : files)
            if (library_ == nullptr) library_ = ::dlopen(f, RTLD_NOW | RTLD_LOCAL);   // (kept until the program ends)
        whole_ = library_ != nullptr;
    }
    template <class Function>
    void take(Function*& to, const char* name) {
        void* address = library_ == nullptr ? nullptr : ::dlsym(library_, name);
        to = reinterpret_cast<Function*>(address);
        whole_ = whole_ && address != nullptr;
    }
    bool whole() const { return whole_; }

private:
    void* library_ = nullptr;
    bool whole_ = false;
};

std::optional<CairoLibrary> load_cairo() {
    CairoLibrary out;
    Source cairo({"libcairo.so.2"});
#define CB_FIND(name) cairo.take(out.name, "cairo_" #name);
    CB_CAIRO_FUNCTIONS(CB_FIND)
#undef CB_FIND
    if (!cairo.whole()) return std::nullopt;
    return out;
}

std::optional<PangoLibrary> load_pango() {
    PangoLibrary out;
    // (pangocairo needs the other two; asked for a name, the loader looks in what a library needs as well)
    Source pango({"libpangocairo-1.0.so.0"}), objects({"libgobject-2.0.so.0"}), memory({"libglib-2.0.so.0"});
#define CB_FIND(name) pango.take(out.name, "pango_" #name);
    CB_PANGO_FUNCTIONS(CB_FIND)
#undef CB_FIND
    objects.take(out.unref, "g_object_unref");
    memory.take(out.free, "g_free");
    if (!pango.whole() || !objects.whole() || !memory.whole()) return std::nullopt;
    return out;
}

std::optional<X11Library> load_x11() {
    X11Library out;
    Source x11({"libX11.so.6"});
#define CB_FIND(name) x11.take(out.name, "X" #name);
    CB_X11_FUNCTIONS(CB_FIND)
#undef CB_FIND
    x11.take(out.utf8_lookup, "Xutf8LookupString");
    x11.take(out.detectable_repeat, "XkbSetDetectableAutoRepeat");
    if (!x11.whole()) return std::nullopt;
    return out;
}

template <class Library>
const Library* pointer(const std::optional<Library>& library) { return library ? &*library : nullptr; }

}  // namespace

const CairoLibrary* cairo_library() {
    static const std::optional<CairoLibrary> library = load_cairo();
    return pointer(library);
}
const PangoLibrary* pango_library() {
    static const std::optional<PangoLibrary> library = load_pango();
    return pointer(library);
}
const X11Library* x11_library() {
    static const std::optional<X11Library> library = load_x11();
    return pointer(library);
}

}  // namespace cb::app::window

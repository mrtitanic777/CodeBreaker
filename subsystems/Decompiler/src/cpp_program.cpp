#include "decompile/cpp_program.hpp"

#include "symbols/cpp_classes.hpp"

namespace cb::decompile::cpp_program {

// The reading is symbols::cpp_classes::x64::written_in_cpp's (type information, the C++ runtime's imports, decorated names); it looks at the image's imports and
// exports whatever the processor, and is given the classes of the program's own processor.
bool written_in_cpp(const formats::pe::Image& image) {
    try {
        if (image.header().machine == formats::pe::kMachineX64)
            return symbols::cpp_classes::x64::written_in_cpp(image, symbols::cpp_classes::x64::find_classes(image));
        if (image.header().machine == 0x14c) {
            symbols::cpp_classes::x86::Classes classes = symbols::cpp_classes::x86::find_classes(image);
            if (classes.classes.empty()) symbols::cpp_classes::x86::add_mfc_classes(image, classes);
            return !classes.classes.empty() || symbols::cpp_classes::x64::written_in_cpp(image, symbols::cpp_classes::x64::Classes{});
        }
    } catch (const std::exception&) {
    }
    return false;
}

}  // namespace cb::decompile::cpp_program

// XexImage: an Xbox 360 XEX file decoded into what Core asks for: the image the console loads (base, entry point, the
// PE sections inside it), its exports, imports by (library, ordinal) and resources. The decoding is CodeBreaker's
// (Formats.Xbox: formats/x360_module_image.hpp). Read once, when the image opens.
#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace FormatsXbox {

// Not an XEX, or one CodeBreaker cannot decode (a patch, a key it does not have): CB_STATUS_INVALID_IMAGE_FORMAT.
struct XexFormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct XexSection {
    std::string name;
    std::uint32_t address = 0;  // a virtual address
    std::uint32_t size = 0;
    std::uint32_t characteristics = 0;
};
struct XexFunction {
    std::uint32_t address = 0;
    std::uint32_t ordinal = 0;  // 0 when not exported
    bool isEntryPoint = false;
};
struct XexImport {
    std::string library;
    std::uint32_t ordinal = 0;
    std::uint32_t address = 0;  // the slot the loader fills, or the function's thunk when there is no slot
};
struct XexResource {
    std::string name;
    std::uint32_t address = 0, size = 0;
};

class XexImage {
public:
    XexImage(const std::uint8_t* bytes, std::size_t size);

    static bool IsXex(const std::uint8_t* bytes, std::size_t size);

    std::uint32_t ImageBase() const { return imageBase_; }
    std::uint32_t EntryPoint() const { return entryPoint_; }
    std::uint32_t TitleId() const { return titleId_; }
    const std::vector<XexSection>& Sections() const { return sections_; }
    const std::vector<XexFunction>& Functions() const { return functions_; }
    const std::vector<XexImport>& Imports() const { return imports_; }
    const std::vector<XexResource>& Resources() const { return resources_; }

    // Copies the decoded image's bytes at a virtual address; returns how many.
    std::size_t Read(std::uint64_t address, void* buffer, std::size_t size) const;

private:
    std::uint32_t imageBase_ = 0, entryPoint_ = 0, titleId_ = 0;
    std::vector<std::uint8_t> image_;
    std::vector<XexSection> sections_;
    std::vector<XexFunction> functions_;
    std::vector<XexImport> imports_;
    std::vector<XexResource> resources_;
};

}  // namespace FormatsXbox

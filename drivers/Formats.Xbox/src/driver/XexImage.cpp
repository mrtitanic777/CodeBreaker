// XexImage over CodeBreaker's XEX decoding (cb::formats::x360image::from_xex_bytes) and its PE reader for the
// section table inside the decoded image (it sits in memory: each section at its virtual address).
#include "XexImage.hpp"

#include "formats/pe.hpp"
#include "formats/x360_module_image.hpp"

#include <algorithm>
#include <cstring>
#include <exception>

namespace FormatsXbox {

bool XexImage::IsXex(const std::uint8_t* bytes, std::size_t size) {
    return size >= 24 && std::memcmp(bytes, "XEX2", 4) == 0;
}

XexImage::XexImage(const std::uint8_t* bytes, std::size_t size) {
    if (!IsXex(bytes, size)) {
        throw XexFormatError("no XEX2 header");
    }
    try {
        auto module = cb::formats::x360image::from_xex_bytes(cb::ByteView(bytes, size));
        imageBase_ = module.image_base;
        entryPoint_ = module.entry_point;
        titleId_ = module.title_id;
        image_ = std::move(module.image);
        // The PE headers at the start of the image name its sections; an image without them is one section.
        if (const auto pe = cb::formats::pe::Image::try_parse(cb::ByteView(image_.data(), image_.size()))) {
            for (const auto& section : pe->sections()) {
                sections_.push_back({section.name, imageBase_ + section.virtual_address, section.virtual_size,
                                     section.characteristics});
            }
        }
        if (sections_.empty()) {
            sections_.push_back({"image", imageBase_, static_cast<std::uint32_t>(image_.size()), 0x60000020});
        }
        for (const auto& [ordinal, address] : module.exports) {
            functions_.push_back({address, ordinal, false});
        }
        for (const auto& import : module.imports) {
            imports_.push_back({import.library, import.ordinal, import.slot != 0 ? import.slot : import.thunk});
        }
        for (const auto& resource : module.resources) {
            resources_.push_back({resource.name, resource.address, resource.size});
        }
    } catch (const XexFormatError&) {
        throw;
    } catch (const std::exception& error) {
        throw XexFormatError(error.what());
    }
    if (entryPoint_ != 0) {
        auto found = std::find_if(functions_.begin(), functions_.end(),
                                  [&](const XexFunction& function) { return function.address == entryPoint_; });
        if (found == functions_.end()) {
            functions_.push_back({entryPoint_, 0, true});
        } else {
            found->isEntryPoint = true;
        }
    }
    std::sort(functions_.begin(), functions_.end(),
              [](const XexFunction& a, const XexFunction& b) { return a.address < b.address; });
}

std::size_t XexImage::Read(std::uint64_t address, void* buffer, std::size_t size) const {
    if (address < imageBase_ || address - imageBase_ >= image_.size()) {
        return 0;
    }
    const std::uint64_t offset = address - imageBase_;
    const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(size, image_.size() - offset));
    std::memcpy(buffer, image_.data() + offset, count);
    return count;
}

}  // namespace FormatsXbox

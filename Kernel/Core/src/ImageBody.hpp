// ImageBody: what a Module object holds: the file's bytes, the driver that opened them, and the driver's image.
// Destroying it closes the image in the driver.
#pragma once

#include "CbDriver.h"
#include "Object.hpp"

#include <cstdint>
#include <vector>

namespace Core {

struct ImageBody final : ObjectBody {
    ImageBody(const CbDriverDispatch* openedBy, std::vector<std::uint8_t> fileBytes)
        : driver(openedBy), bytes(std::move(fileBytes)) {}
    ~ImageBody() override {
        if (image != nullptr) {
            driver->CloseImage(image);
        }
    }
    ImageBody(const ImageBody&) = delete;
    ImageBody& operator=(const ImageBody&) = delete;

    const CbDriverDispatch* driver;
    std::vector<std::uint8_t> bytes;  // valid until the driver closes the image
    CbDriverImage image = nullptr;
};

}  // namespace Core

// VolumeBody: what a Volume object holds: the driver that opened it and the driver's volume. Destroying it closes the
// volume in the driver.
#pragma once

#include "CbDriver.h"
#include "Object.hpp"

namespace Core {

struct VolumeBody final : ObjectBody {
    explicit VolumeBody(const CbDriverDispatch* openedBy) : driver(openedBy) {}
    ~VolumeBody() override {
        if (volume != nullptr) {
            driver->CloseVolume(volume);
        }
    }
    VolumeBody(const VolumeBody&) = delete;
    VolumeBody& operator=(const VolumeBody&) = delete;

    const CbDriverDispatch* driver;
    CbDriverVolume volume = nullptr;
};

}  // namespace Core

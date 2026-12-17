// ObjectManager's drivers and images: registering a driver as \Drivers\<name>, and opening a file's bytes as
// \Modules\<name> through the driver that claims them.
#include "ObjectManager.hpp"

#include "ObjectPath.hpp"

namespace Core {

CbStatus ObjectManager::RegisterDriver(CbDriverEntryRoutine entry, CbPlatformModuleHandle module) {
    if (entry == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    std::lock_guard guard(lock_);
    std::string name;
    CbStatus status = drivers_.Register(entry, module, name);
    if (CB_FAILED(status)) {
        return status;
    }
    Object* created = nullptr;
    return CreateLocked("\\Drivers\\" + name, types_.Find(CB_OBJECT_TYPE_DRIVER), CB_OBJECT_PERMANENT, created);
}

CbStatus ObjectManager::OpenImage(std::string_view name, std::vector<std::uint8_t> bytes, std::uint32_t flags,
                                  CbHandle& handle) {
    if (!IsValidName(name) || (flags & ~CB_OBJECT_PERMANENT) != 0) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    std::lock_guard guard(lock_);
    const CbDriverDispatch* driver = drivers_.Choose(bytes.data(), bytes.size());
    if (driver == nullptr) {
        return CB_STATUS_INVALID_IMAGE_FORMAT;
    }
    auto body = std::make_unique<ImageBody>(driver, std::move(bytes));
    CbStatus status = driver->OpenImage(body->bytes.data(), body->bytes.size(), &body->image);
    if (CB_FAILED(status)) {
        body->image = nullptr;
        return status;
    }
    Object* created = nullptr;
    status = CreateLocked("\\Modules\\" + std::string(name), types_.Find(CB_OBJECT_TYPE_MODULE), flags, created);
    if (CB_FAILED(status)) {
        return status;  // the body closes the image as it goes
    }
    created->body = std::move(body);
    handle = OpenHandle(created);
    if (handle == CB_INVALID_HANDLE) {
        Reference(created);
        Dereference(created);
        return CB_STATUS_NO_MEMORY;
    }
    return CB_STATUS_SUCCESS;
}

}  // namespace Core

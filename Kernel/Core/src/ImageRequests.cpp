// ObjectManager's drivers, images and volumes: registering a driver as \Drivers\<name>, opening a file's bytes as
// \Modules\<name> and a file's volume as \Volumes\<name>, each through the driver that claims it.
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
    return Publish("\\Modules\\" + std::string(name), CB_OBJECT_TYPE_MODULE, flags, std::move(body), handle);
}

CbStatus ObjectManager::OpenVolume(std::string_view name, const char* path, const std::vector<std::uint8_t>& head,
                                   std::uint64_t fileSize, std::uint32_t index, std::uint32_t flags, CbHandle& handle) {
    std::string objectName(name);
    if (index != 0) {
        objectName += ":" + std::to_string(index);
    }
    if (!IsValidName(objectName) || (flags & ~CB_OBJECT_PERMANENT) != 0) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    std::lock_guard guard(lock_);
    const CbDriverDispatch* driver = drivers_.ChooseVolume(path, head.data(), head.size(), fileSize);
    if (driver == nullptr) {
        return CB_STATUS_INVALID_IMAGE_FORMAT;
    }
    auto body = std::make_unique<VolumeBody>(driver);
    CbStatus status = driver->OpenVolume(path, index, &body->volume);
    if (CB_FAILED(status)) {
        body->volume = nullptr;
        return status;
    }
    return Publish("\\Volumes\\" + objectName, CB_OBJECT_TYPE_VOLUME, flags, std::move(body), handle);
}

// Puts what a driver opened in the namespace and opens a handle to it. On failure the body is destroyed, which closes
// it in its driver.
CbStatus ObjectManager::Publish(const std::string& path, const char* typeName, std::uint32_t flags,
                                std::unique_ptr<ObjectBody> body, CbHandle& handle) {
    Object* created = nullptr;
    CbStatus status = CreateLocked(path, types_.Find(typeName), flags, created);
    if (CB_FAILED(status)) {
        return status;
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

// ObjectManager: creating, opening, closing and querying objects, and the reference counts that decide when an
// object leaves the namespace.
#include "ObjectManager.hpp"

#include "CbPlatform.h"
#include "ObjectPath.hpp"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <vector>

namespace Core {

namespace {

// The directories every namespace starts with.
constexpr const char* StandardDirectories[] = {"\\Caches", "\\Drivers", "\\Knowledge", "\\Machines", "\\Modules", "\\ObjectTypes",
                                               "\\Programs", "\\Subsystems", "\\Volumes"};

// The types Core owns (CbObjectTypes.h), registered at start.
constexpr const char* CoreTypes[] = {CB_OBJECT_TYPE_DIRECTORY, CB_OBJECT_TYPE_OBJECT_TYPE, CB_OBJECT_TYPE_DRIVER,
                                     CB_OBJECT_TYPE_SUBSYSTEM, CB_OBJECT_TYPE_MODULE, CB_OBJECT_TYPE_VOLUME, CB_OBJECT_TYPE_PROGRAM,
                                     CB_OBJECT_TYPE_CACHE, CB_OBJECT_TYPE_KNOWLEDGE, CB_OBJECT_TYPE_MACHINE};

constexpr const char* CoreBinary = "Core.dll";

void CopyText(std::string_view text, char* destination, std::size_t capacity) {
    std::size_t length = std::min(text.size(), capacity - 1);
    std::memcpy(destination, text.data(), length);
    destination[length] = '\0';
}

}  // namespace

// The types first (so \ObjectTypes can hold their objects), then the root, the standard directories, and one
// \ObjectTypes object per type.
ObjectManager::ObjectManager() {
    for (const char* name : CoreTypes) {
        const ObjectType* registered = nullptr;
        types_.Register(name, CoreBinary, registered);
    }
    const ObjectType* directory = types_.Find(CB_OBJECT_TYPE_DIRECTORY);
    root_ = std::make_unique<Object>();
    root_->type = directory;
    root_->flags = CB_OBJECT_PERMANENT;
    root_->referenceCount = 1;
    root_->creationTime = CbPlatform_QuerySystemTime();
    Object* created = nullptr;
    for (const char* path : StandardDirectories) {
        CreateLocked(path, directory, CB_OBJECT_PERMANENT, created);
    }
    for (const char* name : CoreTypes) {
        CreateLocked(std::string("\\ObjectTypes\\") + name, types_.Find(CB_OBJECT_TYPE_OBJECT_TYPE),
                     CB_OBJECT_PERMANENT, created);
    }
}

ObjectManager::~ObjectManager() = default;

CbStatus ObjectManager::RegisterTypeLocked(std::string_view name, std::string_view owner) {
    const ObjectType* registered = nullptr;
    CbStatus status = types_.Register(name, owner, registered);
    if (CB_FAILED(status)) {
        return status;
    }
    Object* created = nullptr;
    return CreateLocked("\\ObjectTypes\\" + std::string(name), types_.Find(CB_OBJECT_TYPE_OBJECT_TYPE),
                        CB_OBJECT_PERMANENT, created);
}

CbStatus ObjectManager::RegisterType(std::string_view name, std::string_view owner) {
    std::lock_guard guard(lock_);
    return RegisterTypeLocked(name, owner);
}

CbStatus ObjectManager::Lookup(std::string_view path, Object*& object) {
    std::vector<std::string_view> names;
    CbStatus status = SplitPath(path, names);
    if (CB_FAILED(status)) {
        return status;
    }
    Object* current = root_.get();
    for (std::size_t i = 0; i < names.size(); ++i) {
        auto child = current->children.find(names[i]);
        if (child == current->children.end()) {
            return i + 1 == names.size() ? CB_STATUS_OBJECT_NAME_NOT_FOUND : CB_STATUS_OBJECT_PATH_NOT_FOUND;
        }
        current = child->second.get();
    }
    object = current;
    return CB_STATUS_SUCCESS;
}

CbStatus ObjectManager::CreateLocked(std::string_view path, const ObjectType* type, std::uint32_t flags,
                                     Object*& created) {
    std::size_t split = path.rfind('\\');
    if (path.size() < 2 || split == std::string_view::npos || !IsValidName(path.substr(split + 1))) {
        return CB_STATUS_OBJECT_NAME_INVALID;
    }
    Object* parent = nullptr;
    CbStatus status = Lookup(split == 0 ? std::string_view("\\") : path.substr(0, split), parent);
    if (CB_FAILED(status)) {
        return status == CB_STATUS_OBJECT_NAME_NOT_FOUND ? CB_STATUS_OBJECT_PATH_NOT_FOUND : status;
    }
    std::string_view name = path.substr(split + 1);
    if (parent->children.find(name) != parent->children.end()) {
        return CB_STATUS_OBJECT_NAME_COLLISION;
    }
    auto object = std::make_unique<Object>();
    object->name = std::string(name);
    object->type = type;
    object->parent = parent;
    object->flags = flags & CB_OBJECT_PERMANENT;
    object->referenceCount = (object->flags & CB_OBJECT_PERMANENT) != 0 ? 1 : 0;
    object->creationTime = CbPlatform_QuerySystemTime();
    created = object.get();
    parent->children.emplace(object->name, std::move(object));
    Reference(parent);
    return CB_STATUS_SUCCESS;
}

CbHandle ObjectManager::OpenHandle(Object* object) {
    CbHandle handle = handles_.Insert(object);
    if (handle != CB_INVALID_HANDLE) {
        ++object->handleCount;
        Reference(object);
    }
    return handle;
}

void ObjectManager::Reference(Object* object) {
    ++object->referenceCount;
}

// At zero the object leaves its parent, which loses a reference in turn.
void ObjectManager::Dereference(Object* object) {
    while (object != nullptr && --object->referenceCount == 0 && object->parent != nullptr) {
        Object* parent = object->parent;
        parent->children.erase(object->name);
        object = parent;
    }
}

CbStatus ObjectManager::Create(std::string_view path, std::string_view typeName, std::uint32_t flags,
                               CbHandle& handle) {
    std::lock_guard guard(lock_);
    const ObjectType* type = types_.Find(typeName);
    if (type == nullptr) {
        return CB_STATUS_OBJECT_TYPE_MISMATCH;
    }
    if ((flags & ~CB_OBJECT_PERMANENT) != 0) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    Object* created = nullptr;
    CbStatus status = CreateLocked(path, type, flags, created);
    if (CB_FAILED(status)) {
        return status;
    }
    handle = OpenHandle(created);
    if (handle == CB_INVALID_HANDLE) {
        Reference(created);
        Dereference(created);  // removes it again unless permanent
        return CB_STATUS_NO_MEMORY;
    }
    return CB_STATUS_SUCCESS;
}

CbStatus ObjectManager::Open(std::string_view path, CbHandle& handle) {
    std::lock_guard guard(lock_);
    Object* object = nullptr;
    CbStatus status = Lookup(path, object);
    if (CB_FAILED(status)) {
        return status;
    }
    handle = OpenHandle(object);
    return handle == CB_INVALID_HANDLE ? CB_STATUS_NO_MEMORY : CB_STATUS_SUCCESS;
}

CbStatus ObjectManager::Duplicate(CbHandle handle, CbHandle& duplicate) {
    std::lock_guard guard(lock_);
    Object* object = handles_.Lookup(handle);
    if (object == nullptr) {
        return CB_STATUS_INVALID_HANDLE;
    }
    duplicate = OpenHandle(object);
    return duplicate == CB_INVALID_HANDLE ? CB_STATUS_NO_MEMORY : CB_STATUS_SUCCESS;
}

CbStatus ObjectManager::Close(CbHandle handle) {
    std::lock_guard guard(lock_);
    Object* object = handles_.Remove(handle);
    if (object == nullptr) {
        return CB_STATUS_INVALID_HANDLE;
    }
    --object->handleCount;
    Dereference(object);
    return CB_STATUS_SUCCESS;
}

CbStatus ObjectManager::MakeTemporary(CbHandle handle) {
    std::lock_guard guard(lock_);
    Object* object = handles_.Lookup(handle);
    if (object == nullptr) {
        return CB_STATUS_INVALID_HANDLE;
    }
    if (object == root_.get()) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    if ((object->flags & CB_OBJECT_PERMANENT) != 0) {
        object->flags &= ~CB_OBJECT_PERMANENT;
        Dereference(object);  // the caller's handle keeps it alive
    }
    return CB_STATUS_SUCCESS;
}

void ObjectManager::Fill(const Object& object, CbObjectInfo& info) {
    info.flags = object.flags;
    info.handleCount = object.handleCount;
    info.referenceCount = object.referenceCount;
    info.childCount = static_cast<std::uint32_t>(object.children.size());
    info.reserved = 0;
    info.creationTime = object.creationTime;
    CopyText(object.type != nullptr ? object.type->name : std::string(), info.typeName, sizeof info.typeName);
    CopyText(object.parent == nullptr ? std::string("\\") : object.name, info.name, sizeof info.name);
}

CbStatus ObjectManager::Query(CbHandle handle, CbObjectInfo& info) {
    std::lock_guard guard(lock_);
    Object* object = handles_.Lookup(handle);
    if (object == nullptr) {
        return CB_STATUS_INVALID_HANDLE;
    }
    Fill(*object, info);
    return CB_STATUS_SUCCESS;
}

CbStatus ObjectManager::QueryByPath(std::string_view path, CbObjectInfo& info) {
    std::lock_guard guard(lock_);
    Object* object = nullptr;
    CbStatus status = Lookup(path, object);
    if (CB_SUCCEEDED(status)) {
        Fill(*object, info);
    }
    return status;
}

CbStatus ObjectManager::QueryPath(CbHandle handle, std::string& path) {
    std::lock_guard guard(lock_);
    const Object* object = handles_.Lookup(handle);
    if (object == nullptr) {
        return CB_STATUS_INVALID_HANDLE;
    }
    std::vector<const std::string*> names;
    for (; object->parent != nullptr; object = object->parent) {
        names.push_back(&object->name);
    }
    path.clear();
    for (auto name = names.rbegin(); name != names.rend(); ++name) {
        path += '\\';
        path += **name;
    }
    if (path.empty()) {
        path = "\\";
    }
    return CB_STATUS_SUCCESS;
}

CbStatus ObjectManager::Enumerate(CbHandle handle, std::uint32_t index, std::string& name) {
    std::lock_guard guard(lock_);
    const Object* object = handles_.Lookup(handle);
    if (object == nullptr) {
        return CB_STATUS_INVALID_HANDLE;
    }
    if (index >= object->children.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    name = std::next(object->children.begin(), static_cast<std::ptrdiff_t>(index))->first;
    return CB_STATUS_SUCCESS;
}

}  // namespace Core

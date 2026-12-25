// ObjectManager: the namespace tree, its handles and its types, behind one lock. Every public operation takes the
// lock; the private ones expect it held.
#pragma once

#include "CbCore.h"
#include "CacheBody.hpp"
#include "KnowledgeBody.hpp"
#include "DriverTable.hpp"
#include "HandleTable.hpp"
#include "ImageBody.hpp"
#include "MachineBody.hpp"
#include "ProgramBody.hpp"
#include "VolumeBody.hpp"
#include "Object.hpp"
#include "ObjectTypeTable.hpp"

#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace Core {

class ObjectManager {
public:
    ObjectManager();
    ~ObjectManager();
    ObjectManager(const ObjectManager&) = delete;
    ObjectManager& operator=(const ObjectManager&) = delete;

    CbStatus RegisterType(std::string_view name, std::string_view owner);
    CbStatus Create(std::string_view path, std::string_view typeName, std::uint32_t flags, CbHandle& handle);
    CbStatus Open(std::string_view path, CbHandle& handle);
    CbStatus Duplicate(CbHandle handle, CbHandle& duplicate);
    CbStatus Close(CbHandle handle);
    CbStatus MakeTemporary(CbHandle handle);
    CbStatus Query(CbHandle handle, CbObjectInfo& info);
    CbStatus QueryByPath(std::string_view path, CbObjectInfo& info);
    CbStatus QueryPath(CbHandle handle, std::string& path);
    CbStatus Enumerate(CbHandle handle, std::uint32_t index, std::string& name);

    // Drivers and images (ImageRequests.cpp).
    CbStatus RegisterDriver(CbDriverEntryRoutine entry, CbPlatformModuleHandle module);
    // Creates \Modules\<name> holding `bytes`, opened by the driver that claims them.
    CbStatus OpenImage(std::string_view name, std::vector<std::uint8_t> bytes, std::uint32_t flags, CbHandle& handle);
    // Creates \Volumes\<name> for the index-th volume of the file at `path`, opened by the driver that claims it.
    CbStatus OpenVolume(std::string_view name, const char* path, const std::vector<std::uint8_t>& head,
                        std::uint64_t fileSize, std::uint32_t index, std::uint32_t flags, CbHandle& handle);

    // Creates \Programs\<name> holding a program opened for decompiling.
    CbStatus OpenProgram(std::string_view name, std::shared_ptr<OpenedProgram> program, std::uint32_t flags, CbHandle& handle);
    // The program a Program handle refers to. The caller works on it without the lock: decompiling takes long, and the
    // program lives until its last user lets go, though its handle is closed.
    CbStatus FindProgram(CbHandle handle, std::shared_ptr<OpenedProgram>& program);

    // Creates \Caches\<name> holding an open cache of results.
    CbStatus OpenCache(std::string_view name, std::shared_ptr<cb::cache::ResultCache> cache, std::uint32_t flags, CbHandle& handle);
    // The cache a Cache handle refers to, used without the lock as a program is.
    CbStatus FindCache(CbHandle handle, std::shared_ptr<cb::cache::ResultCache>& cache);

    // Creates \Knowledge\<name> holding an open knowledge base.
    CbStatus OpenKnowledge(std::string_view name, std::shared_ptr<cb::knowledge_base::KnowledgeBase> base, std::uint32_t flags,
                           CbHandle& handle);
    // The base a Knowledge handle refers to, used without the lock as a program is.
    CbStatus FindKnowledge(CbHandle handle, std::shared_ptr<cb::knowledge_base::KnowledgeBase>& base);

    // Creates \Machines\<name> holding a machine that runs a processor's code.
    CbStatus OpenMachine(std::string_view name, std::shared_ptr<OpenedMachine> machine, std::uint32_t flags, CbHandle& handle);
    // The machine a Machine handle refers to, used without the lock as a program is.
    CbStatus FindMachine(CbHandle handle, std::shared_ptr<OpenedMachine>& machine);

    // Runs `request(body)` with the lock held, on the image a Module handle refers to.
    template <typename Request>
    CbStatus WithImage(CbHandle handle, Request request) {
        std::lock_guard guard(lock_);
        Object* object = handles_.Lookup(handle);
        if (object == nullptr) {
            return CB_STATUS_INVALID_HANDLE;
        }
        auto* image = dynamic_cast<ImageBody*>(object->body.get());
        return image == nullptr ? CB_STATUS_OBJECT_TYPE_MISMATCH : request(*image);
    }

    // The same on the volume a Volume handle refers to.
    template <typename Request>
    CbStatus WithVolume(CbHandle handle, Request request) {
        std::lock_guard guard(lock_);
        Object* object = handles_.Lookup(handle);
        if (object == nullptr) {
            return CB_STATUS_INVALID_HANDLE;
        }
        auto* volume = dynamic_cast<VolumeBody*>(object->body.get());
        return volume == nullptr ? CB_STATUS_OBJECT_TYPE_MISMATCH : request(*volume);
    }

private:
    CbStatus RegisterTypeLocked(std::string_view name, std::string_view owner);
    // `path`, or with CB_OBJECT_UNIQUE_NAME the first of it, "<path>~2", "<path>~3" ... that is not taken.
    std::string FreePath(const std::string& path, std::uint32_t flags);
    CbStatus Publish(const std::string& path, const char* typeName, std::uint32_t flags,
                     std::unique_ptr<ObjectBody> body, CbHandle& handle);
    CbStatus CreateLocked(std::string_view path, const ObjectType* type, std::uint32_t flags, Object*& created);
    CbStatus Lookup(std::string_view path, Object*& object);
    CbHandle OpenHandle(Object* object);
    void Reference(Object* object);
    void Dereference(Object* object);
    static void Fill(const Object& object, CbObjectInfo& info);

    std::mutex lock_;
    ObjectTypeTable types_;
    HandleTable handles_;
    DriverTable drivers_;            // before root_: images close in their drivers before the drivers unload
    std::unique_ptr<Object> root_;
};

}  // namespace Core

// ObjectManager: the namespace tree, its handles and its types, behind one lock. Every public operation takes the
// lock; the private ones expect it held.
#pragma once

#include "CbCore.h"
#include "HandleTable.hpp"
#include "Object.hpp"
#include "ObjectTypeTable.hpp"

#include <mutex>
#include <string>
#include <string_view>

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

private:
    CbStatus RegisterTypeLocked(std::string_view name, std::string_view owner);
    CbStatus CreateLocked(std::string_view path, const ObjectType* type, std::uint32_t flags, Object*& created);
    CbStatus Lookup(std::string_view path, Object*& object);
    CbHandle OpenHandle(Object* object);
    void Reference(Object* object);
    void Dereference(Object* object);
    static void Fill(const Object& object, CbObjectInfo& info);

    std::mutex lock_;
    ObjectTypeTable types_;
    HandleTable handles_;
    std::unique_ptr<Object> root_;
};

}  // namespace Core

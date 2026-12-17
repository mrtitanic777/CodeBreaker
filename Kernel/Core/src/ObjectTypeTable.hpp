// ObjectTypeTable: the registered object types, each with its owner (rule 8).
#pragma once

#include "CbStatus.h"
#include "Object.hpp"

#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace Core {

class ObjectTypeTable {
public:
    // CB_STATUS_OBJECT_NAME_COLLISION when the type is already registered.
    CbStatus Register(std::string_view name, std::string_view owner, const ObjectType*& registered);
    const ObjectType* Find(std::string_view name) const;
    void Clear() { types_.clear(); }

private:
    std::map<std::string, std::unique_ptr<ObjectType>, std::less<>> types_;
};

}  // namespace Core

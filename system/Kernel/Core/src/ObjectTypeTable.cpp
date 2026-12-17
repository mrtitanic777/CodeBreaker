// ObjectTypeTable: registering and finding object types.
#include "ObjectTypeTable.hpp"

#include "CbCore.h"

namespace Core {

CbStatus ObjectTypeTable::Register(std::string_view name, std::string_view owner, const ObjectType*& registered) {
    registered = nullptr;
    if (name.empty() || name.size() > CB_TYPE_NAME_LIMIT || owner.empty()) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    if (types_.find(name) != types_.end()) {
        return CB_STATUS_OBJECT_NAME_COLLISION;
    }
    auto type = std::make_unique<ObjectType>(ObjectType{std::string(name), std::string(owner)});
    registered = type.get();
    types_.emplace(std::string(name), std::move(type));
    return CB_STATUS_SUCCESS;
}

const ObjectType* ObjectTypeTable::Find(std::string_view name) const {
    auto found = types_.find(name);
    return found == types_.end() ? nullptr : found->second.get();
}

}  // namespace Core

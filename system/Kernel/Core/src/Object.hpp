// Object: one node of the namespace. The ObjectManager owns every object and guards them with its lock; nothing
// outside Core ever sees one, only a handle.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace Core {

struct ObjectType {
    std::string name;
    std::string owner;  // the binary that owns the type: Core.dll
};

// What an object holds beyond its name and counts (a module's image, ...); destroyed with the object.
struct ObjectBody {
    virtual ~ObjectBody() = default;
};

struct Object {
    std::string name;
    const ObjectType* type = nullptr;
    Object* parent = nullptr;
    std::map<std::string, std::unique_ptr<Object>, std::less<>> children;  // in name order
    std::uint32_t flags = 0;
    std::uint32_t handleCount = 0;
    std::uint32_t referenceCount = 0;  // handles + children + 1 when permanent
    std::uint64_t creationTime = 0;
    std::unique_ptr<ObjectBody> body;
};

}  // namespace Core

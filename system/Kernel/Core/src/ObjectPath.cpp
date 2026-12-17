// ObjectPath: parsing and checking namespace paths.
#include "ObjectPath.hpp"

#include "CbCore.h"

namespace Core {

bool IsValidName(std::string_view name) {
    if (name.empty() || name.size() > CB_OBJECT_NAME_LIMIT) {
        return false;
    }
    for (char c : name) {
        if (c == '\\' || static_cast<unsigned char>(c) < 0x20) {
            return false;
        }
    }
    return true;
}

CbStatus SplitPath(std::string_view path, std::vector<std::string_view>& names) {
    names.clear();
    if (path.empty() || path.front() != '\\' || path.size() > MaximumPathLength) {
        return CB_STATUS_OBJECT_NAME_INVALID;
    }
    std::size_t start = 1;
    while (start < path.size()) {
        std::size_t end = path.find('\\', start);
        if (end == std::string_view::npos) {
            end = path.size();
        }
        std::string_view name = path.substr(start, end - start);
        if (!IsValidName(name)) {
            return CB_STATUS_OBJECT_NAME_INVALID;
        }
        names.push_back(name);
        if (end == path.size() - 1) {
            return CB_STATUS_OBJECT_NAME_INVALID;  // a trailing '\'
        }
        start = end + 1;
    }
    return CB_STATUS_SUCCESS;
}

}  // namespace Core

// CbSdk_WalkNamespace: a depth-first walk of the namespace through Core's handles. Every handle the walk opens it
// closes before it returns.
#include "CodeBreaker.h"

#include <string>
#include <vector>

namespace {

struct Walk {
    CbSdkVisitor visitor;
    void* context;
    uint32_t maximumDepth;
    bool stopped = false;
};

std::string ChildPath(const std::string& parent, const std::string& name) {
    return parent == "\\" ? "\\" + name : parent + "\\" + name;
}

// The names of an open object's children, in name order.
CbStatus ChildNames(CbHandle handle, std::vector<std::string>& names) {
    std::vector<char> buffer(64);
    for (uint32_t index = 0;; ++index) {
        size_t required = 0;
        CbStatus status = CbCore_EnumerateDirectory(handle, index, buffer.data(), buffer.size(), &required);
        if (status == CB_STATUS_BUFFER_TOO_SMALL) {
            buffer.resize(required);
            status = CbCore_EnumerateDirectory(handle, index, buffer.data(), buffer.size(), &required);
        }
        if (status == CB_STATUS_NO_MORE_ENTRIES) {
            return CB_STATUS_SUCCESS;
        }
        if (CB_FAILED(status)) {
            return status;
        }
        names.emplace_back(buffer.data());
    }
}

CbStatus Visit(Walk& walk, const std::string& path, uint32_t depth) {
    CbHandle handle = CB_INVALID_HANDLE;
    CbStatus status = CbCore_OpenObject(path.c_str(), &handle);
    if (CB_FAILED(status)) {
        return status;
    }
    CbObjectInfo info{};
    info.size = sizeof info;
    std::vector<std::string> names;
    status = CbCore_QueryObject(handle, &info);
    if (CB_SUCCEEDED(status)) {
        walk.stopped = walk.visitor(walk.context, path.c_str(), &info, depth) != 0;
    }
    if (CB_SUCCEEDED(status) && !walk.stopped && depth < walk.maximumDepth) {
        status = ChildNames(handle, names);
    }
    CbCore_CloseHandle(handle);
    for (const std::string& name : names) {
        if (CB_FAILED(status) || walk.stopped) {
            break;
        }
        status = Visit(walk, ChildPath(path, name), depth + 1);
    }
    return status;
}

}  // namespace

extern "C" CbStatus CbSdk_WalkNamespace(const char* path, uint32_t maximumDepth, CbSdkVisitor visitor, void* context) {
    if (path == nullptr || visitor == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    try {
        Walk walk{visitor, context, maximumDepth};
        return Visit(walk, path, 0);
    } catch (...) {
        return CB_STATUS_NO_MEMORY;
    }
}

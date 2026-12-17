// The gate every Core export goes through: find the object manager (CB_STATUS_NOT_INITIALIZED before
// CbCore_Initialize) and keep exceptions inside the DLL (rule 4): running out of memory becomes CB_STATUS_NO_MEMORY.
#pragma once

#include "ObjectManager.hpp"

#include <new>

namespace Core {

// The object manager between CbCore_Initialize and the last CbCore_Shutdown; null otherwise (CoreExports.cpp).
ObjectManager* CurrentManager();

template <typename Operation>
CbStatus WithManager(Operation operation) {
    try {
        ObjectManager* current = CurrentManager();
        return current == nullptr ? CB_STATUS_NOT_INITIALIZED : operation(*current);
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    } catch (...) {
        return CB_STATUS_IO_ERROR;
    }
}

}  // namespace Core

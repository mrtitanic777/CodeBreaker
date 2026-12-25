// The gate every Core export goes through: find the object manager (CB_STATUS_NOT_INITIALIZED before
// KeInitialize) and keep exceptions inside the DLL (rule 4): running out of memory becomes CB_STATUS_NO_MEMORY,
// a function that crashed its analysis CB_STATUS_UNHANDLED_EXCEPTION.
#pragma once

#include "CrashGuard.hpp"
#include "ObjectManager.hpp"

#include <new>

namespace Core {

// The object manager between KeInitialize and the last KeShutdown; null otherwise (CoreExports.cpp).
ObjectManager* CurrentManager();

template <typename Operation>
CbStatus WithManager(Operation operation) {
    try {
        ObjectManager* current = CurrentManager();
        return current == nullptr ? CB_STATUS_NOT_INITIALIZED : operation(*current);
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    } catch (const AnalysisCrash&) {
        return CB_STATUS_UNHANDLED_EXCEPTION;
    } catch (...) {
        return CB_STATUS_IO_ERROR;
    }
}

}  // namespace Core

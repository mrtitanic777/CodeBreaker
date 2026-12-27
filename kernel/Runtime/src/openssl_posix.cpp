// cb-unity: alone
#ifndef _WIN32

#include <dlfcn.h>

#include <initializer_list>
#include <string>

#include "core/error.hpp"
#include "openssl_posix.hpp"

namespace cb::openssl {

namespace {

struct Loaded {
    void* crypto = nullptr;
    void* ssl = nullptr;
};

// Both of one version: a libssl works with its own libcrypto only.
const Loaded& loaded() {
    static const Loaded libraries = [] {
        for (const char* version : {"3", "4"}) {
            void* crypto = ::dlopen((std::string("libcrypto.so.") + version).c_str(), RTLD_NOW | RTLD_LOCAL);
            void* ssl = ::dlopen((std::string("libssl.so.") + version).c_str(), RTLD_NOW | RTLD_LOCAL);
            if (crypto != nullptr && ssl != nullptr) return Loaded{crypto, ssl};
        }
        return Loaded{};
    }();
    return libraries;
}

}  // namespace

void* function(Library library, const char* name) {
    void* module = library == Library::Ssl ? loaded().ssl : loaded().crypto;
    if (module == nullptr) throw NotFoundError("libssl.so.3", 0, "CodeBreaker needs OpenSSL 3 or 4 here, and it is not installed (the package openssl; libssl3 on Ubuntu and Debian)");
    void* found = ::dlsym(module, name);
    if (found == nullptr) throw NotFoundError(name, 0, "this computer's OpenSSL does not have it");
    return found;
}

}  // namespace cb::openssl

#endif  // !_WIN32

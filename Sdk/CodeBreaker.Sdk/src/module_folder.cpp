// sdk/module_folder.cpp -- the folder the SDK's library is loaded from (cbsdk.dll; the test program when it is linked in).
#include "sdk/module_folder.hpp"

#include "core/fs.hpp"
#include "core/sys.hpp"

namespace cb::sdk_impl {

std::filesystem::path module_folder() {
    const std::filesystem::path file = sys::module_file(reinterpret_cast<const void*>(&module_folder));
    return (file.empty() ? fs::executable_path() : file).parent_path();
}

}  // namespace cb::sdk_impl

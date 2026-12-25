// base/kernel.hpp -- the kernel (Core.dll) as the program's libraries call it: loaded when first needed, started once, kept until the
// program ends.
//
//     if (const DynLib* core = kernel::core()) read = core->function<decltype(&CcReadResult)>("CcReadResult");
#pragma once

#include "core/dynlib.hpp"

namespace cb::base::kernel {

// The kernel beside this code (the program's folder, or cbsdk.dll's), started; nullptr when there is none or it does not start.
const DynLib* core();

}  // namespace cb::base::kernel

// The Windows family driver (Formats.Windows.dll): its formats each fill a dispatch table of their own, and the
// family's entry point (WindowsDriver.cpp) routes Core's requests to the one that opened the image.
#pragma once

#include "CbDriver.h"

namespace FormatsPe {
CbStatus FillDispatch(CbDriverDispatch* dispatch);
}
namespace FormatsNe {
CbStatus FillDispatch(CbDriverDispatch* dispatch);
}

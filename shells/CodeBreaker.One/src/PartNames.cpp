// CbProgram_GetPartName: the parts inside this program, by which Runtime and Platform find them here instead of beside it.
#include "CbProgram.h"
#include "PartNames.inc"  // (written by the build from component.json's "parts")

#include <cstddef>

extern "C" const char* CB_CALL CbProgram_GetPartName(uint32_t index) {
    return index < sizeof PartNames / sizeof *PartNames ? PartNames[index] : nullptr;
}

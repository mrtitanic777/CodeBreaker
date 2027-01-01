/* What the one-file CodeBreaker.exe says of itself. */
#ifndef CB_PROGRAM_H
#define CB_PROGRAM_H

#include "CbAbi.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The file names of the parts inside it ("Core.dll", "Judge.exe"), by number; null after the last. */
CB_API const char* CB_CALL CbProgram_GetPartName(uint32_t index);

#ifdef __cplusplus
}
#endif

#endif

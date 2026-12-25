/* The rule that chooses the mode. */
#include "RunMode.h"

/* Measured on 2026-12-25 with the 32-bit program: looking inside a file takes 15 MB, decompiling all of version.dll (110 functions) 173 MB,
   and it fails with 128. Windows itself needs the rest. */
#define MEGABYTES_TO_START 48UL
#define MEGABYTES_TO_DECOMPILE 240UL /* (a computer with 256 says a little less) */

CbRunMode CbChooseRunMode(const CbComputerFacts* facts, unsigned* lacks) {
    CbRunMode mode = CB_RUN_FULLY;
    *lacks = 0;
    if (facts->memoryMegabytes < MEGABYTES_TO_DECOMPILE) {
        *lacks |= CB_LACKS_MEMORY;
        mode = facts->memoryMegabytes < MEGABYTES_TO_START ? CB_RUN_REMOTE : CB_RUN_LIMITED;
    }
    if (facts->systemMajor < facts->neededMajor ||
        (facts->systemMajor == facts->neededMajor && facts->systemMinor < facts->neededMinor)) {
        *lacks |= CB_LACKS_SYSTEM;
        mode = CB_RUN_REMOTE;
    }
    if (facts->missingFunctions != 0) {
        *lacks |= CB_LACKS_FUNCTIONS;
        mode = CB_RUN_REMOTE;
    }
    if (!facts->hasSse2) {
        *lacks |= CB_LACKS_PROCESSOR;
        mode = CB_RUN_REMOTE;
    }
    return mode;
}

/* How CodeBreaker can run on a computer, from what the probe found. */
#ifndef CB_RUN_MODE_H
#define CB_RUN_MODE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum CbRunMode {
    CB_RUN_FULLY = 0,   /* everything on this computer */
    CB_RUN_LIMITED = 1, /* it starts, but its larger jobs do not fit */
    CB_RUN_REMOTE = 2   /* it does not start here: a kernel on another computer has to do the work */
} CbRunMode;

/* Why not better than the mode says; several can hold. */
#define CB_LACKS_SYSTEM 1u    /* Windows is older than the program asks for */
#define CB_LACKS_FUNCTIONS 2u /* functions or DLLs it needs are not there */
#define CB_LACKS_PROCESSOR 4u /* no SSE2 */
#define CB_LACKS_MEMORY 8u    /* too little to start, or for the larger jobs */

typedef struct CbComputerFacts {
    unsigned systemMajor, systemMinor; /* this Windows */
    unsigned neededMajor, neededMinor; /* the oldest the program starts on */
    unsigned long missingFunctions;
    int hasSse2;
    unsigned long memoryMegabytes;
} CbComputerFacts;

CbRunMode CbChooseRunMode(const CbComputerFacts* facts, unsigned* lacks);

#ifdef __cplusplus
}
#endif

#endif

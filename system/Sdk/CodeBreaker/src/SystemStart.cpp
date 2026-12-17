// CbSdk_Start, CbSdk_Stop and CbSdk_GetStatusName: the system's lifetime and its status names.
#include "CbPlatform.h"
#include "CodeBreaker.h"

extern "C" CbStatus CbSdk_Start(void) {
    return CbCore_Initialize();
}

extern "C" CbStatus CbSdk_Stop(void) {
    return CbCore_Shutdown();
}

extern "C" const char* CbSdk_GetStatusName(CbStatus status) {
    return CbPlatform_GetStatusName(status);
}

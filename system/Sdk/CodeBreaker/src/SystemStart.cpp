// CbSdk_Start, CbSdk_Stop and CbSdk_GetStatusName: the system's lifetime (with the drivers beside the program) and
// its status names.
#include "CbPlatform.h"
#include "CodeBreaker.h"

extern "C" CbStatus CbSdk_Start(void) {
    CbStatus status = CbCore_Initialize();
    if (CB_FAILED(status)) {
        return status;
    }
    char folder[4096];
    size_t required = 0;
    uint32_t loaded = 0;
    if (CB_SUCCEEDED(CbPlatform_GetProgramFolder(folder, sizeof folder, &required))) {
        CbSdk_LoadDrivers(folder, &loaded);
    }
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CbSdk_Stop(void) {
    return CbCore_Shutdown();
}

extern "C" const char* CbSdk_GetStatusName(CbStatus status) {
    return CbPlatform_GetStatusName(status);
}

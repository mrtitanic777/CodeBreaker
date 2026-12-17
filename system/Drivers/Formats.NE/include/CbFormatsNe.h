/* CbFormatsNe.h: Formats.NE.dll, the New Executable driver. Its one export is its entry point; everything else
   goes through Core (CbCore_OpenImage and the requests of CbDriver.h). */
#ifndef CB_FORMATS_NE_H
#define CB_FORMATS_NE_H

#include "CbDriver.h"

CB_EXTERN_C_BEGIN

/* Fills `dispatch` (CbDriverDispatch.size set by the caller) with the NE driver's requests. */
CB_API CbStatus CB_CALL CbFormatsNe_DriverEntry(CbDriverDispatch* dispatch);

CB_EXTERN_C_END

#endif /* CB_FORMATS_NE_H */

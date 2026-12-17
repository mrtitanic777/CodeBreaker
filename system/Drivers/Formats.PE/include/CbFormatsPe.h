/* CbFormatsPe.h: Formats.PE.dll, the Portable Executable driver. Its one export is its entry point; everything else
   goes through Core (CbCore_OpenImage and the requests of CbDriver.h). */
#ifndef CB_FORMATS_PE_H
#define CB_FORMATS_PE_H

#include "CbDriver.h"

CB_EXTERN_C_BEGIN

/* Fills `dispatch` (CbDriverDispatch.size set by the caller) with the PE driver's requests. */
CB_API CbStatus CB_CALL CbFormatsPe_DriverEntry(CbDriverDispatch* dispatch);

CB_EXTERN_C_END

#endif /* CB_FORMATS_PE_H */

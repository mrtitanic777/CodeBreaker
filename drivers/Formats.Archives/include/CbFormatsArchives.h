/* CbFormatsArchives.h: Formats.Archives.dll, the driver of archives: Microsoft cabinets (.cab, every compression,
   folders continued across a set) and zip files (.zip, .jar, .apk, stored or deflated). It serves volumes: everything
   goes through Core (CbCore_OpenVolume and the requests of CbDriver.h). Its one export is its entry point. */
#ifndef CB_FORMATS_ARCHIVES_H
#define CB_FORMATS_ARCHIVES_H

#include "CbDriver.h"

CB_EXTERN_C_BEGIN

/* Fills `dispatch` (CbDriverDispatch.size set by the caller) with the archives driver's requests. */
CB_API CbStatus CB_CALL CbFormatsArchives_DriverEntry(CbDriverDispatch* dispatch);

CB_EXTERN_C_END

#endif /* CB_FORMATS_ARCHIVES_H */

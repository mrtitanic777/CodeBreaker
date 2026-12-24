/* CbFormatsMedia.h: Formats.Media.dll, the driver of install media and the containers they are: CD and DVD images
   (ISO 9660, cooked or raw), floppy and hard disk images (FAT12/16/32, partitioned or not), module bundles, and the
   Xbox and Xbox 360 containers (STFS, XDVDFS, Games on Demand, FATX ...). It serves volumes: everything goes through
   Core (CbCore_OpenVolume and the requests of CbDriver.h). Its one export is its entry point. */
#ifndef CB_FORMATS_MEDIA_H
#define CB_FORMATS_MEDIA_H

#include "CbDriver.h"

CB_EXTERN_C_BEGIN

/* Fills `dispatch` (CbDriverDispatch.size set by the caller) with the media driver's requests. */
CB_API CbStatus CB_CALL CbFormatsMedia_DriverEntry(CbDriverDispatch* dispatch);

CB_EXTERN_C_END

#endif /* CB_FORMATS_MEDIA_H */

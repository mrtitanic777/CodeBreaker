/* The probe itself: looks, compares and writes the report. */
#ifndef CB_DISCOVERY_H
#define CB_DISCOVERY_H

#ifdef __cplusplus
extern "C" {
#endif

/* The program's exit code: a CbRunMode, or 10 when the report could not be written. */
int CbDiscover(void);

#ifdef __cplusplus
}
#endif

#endif

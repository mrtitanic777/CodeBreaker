/* What a Windows program or DLL needs and offers, read from its bytes. Nothing of it is run, and no byte outside it is read. */
#ifndef CB_PROGRAM_FILE_H
#define CB_PROGRAM_FILE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CbProgramFile {
    const unsigned char* bytes;
    unsigned long size;
    /* read by CbOpenProgramFile */
    unsigned long headers;     /* where "PE" stands */
    unsigned long sections;    /* where the section table stands */
    unsigned sectionCount;
    int is64Bit;
    unsigned systemMajor, systemMinor; /* the oldest Windows that starts it */
    unsigned long exportTable, exportTableSize;
    unsigned long importTable, delayImportTable, resourceTable, resourceTableSize;
} CbProgramFile;

/* One function a program needs: by name, or by ordinal when name is 0. Returns 0 to stop. */
typedef int (*CbNeededFunction)(void* context, const char* library, const char* name, unsigned ordinal);

typedef void (*CbOfferedFunction)(void* context, const char* name);

/* 0 when the bytes are no 32 or 64-bit Windows program. */
int CbOpenProgramFile(CbProgramFile* file, const unsigned char* bytes, unsigned long size);

/* What must be there for the program to start. */
void CbListNeededFunctions(const CbProgramFile* file, CbNeededFunction found, void* context);

unsigned long CbCountOfferedFunctions(const CbProgramFile* file);
void CbListOfferedFunctions(const CbProgramFile* file, CbOfferedFunction found, void* context);
int CbOffersFunction(const CbProgramFile* file, const char* name, unsigned ordinal);

/* The four numbers of its version information; 0 when it has none. */
int CbReadFileVersion(const CbProgramFile* file, unsigned version[4]);

#ifdef __cplusplus
}
#endif

#endif

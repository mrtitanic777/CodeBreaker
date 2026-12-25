/* The import, export and version tables of a PE file. Every read is checked against the file's size: a damaged DLL says less, no more. */
#include "ProgramFile.h"

static unsigned Read16(const CbProgramFile* file, unsigned long at) {
    if (at >= file->size || file->size - at < 2) {
        return 0;
    }
    return file->bytes[at] | ((unsigned)file->bytes[at + 1] << 8);
}

static unsigned long Read32(const CbProgramFile* file, unsigned long at) {
    if (at >= file->size || file->size - at < 4) {
        return 0;
    }
    return (unsigned long)Read16(file, at) | ((unsigned long)Read16(file, at + 2) << 16);
}

/* Where an address of the loaded program stands in the file; 0 when it does not. */
static unsigned long FindInFile(const CbProgramFile* file, unsigned long address) {
    unsigned i;
    for (i = 0; i < file->sectionCount; ++i) {
        const unsigned long section = file->sections + 40UL * i;
        const unsigned long start = Read32(file, section + 12);
        const unsigned long size = Read32(file, section + 16);
        if (address >= start && address - start < size) {
            const unsigned long at = Read32(file, section + 20) + (address - start);
            return at < file->size ? at : 0;
        }
    }
    return 0;
}

/* The text at an address; 0 when it is not there or has no end. */
static const char* ReadName(const CbProgramFile* file, unsigned long address) {
    const unsigned long start = address == 0 ? 0 : FindInFile(file, address);
    unsigned long at;
    if (start == 0) {
        return 0;
    }
    for (at = start; at < file->size; ++at) {
        if (file->bytes[at] == 0) {
            return (const char*)file->bytes + start;
        }
    }
    return 0;
}

int CbOpenProgramFile(CbProgramFile* file, const unsigned char* bytes, unsigned long size) {
    unsigned long optional, directories, count;
    unsigned magic;
    file->bytes = bytes;
    file->size = size;
    if (Read16(file, 0) != 0x5A4D) {
        return 0;
    }
    file->headers = Read32(file, 0x3C);
    if (file->headers >= size || Read32(file, file->headers) != 0x00004550UL) {
        return 0;
    }
    optional = file->headers + 24;
    magic = Read16(file, optional);
    if (magic != 0x10B && magic != 0x20B) {
        return 0;
    }
    file->is64Bit = magic == 0x20B;
    file->sectionCount = Read16(file, file->headers + 6);
    file->sections = optional + Read16(file, file->headers + 20);
    file->systemMajor = Read16(file, optional + 48);
    file->systemMinor = Read16(file, optional + 50);
    count = Read32(file, optional + (file->is64Bit ? 108 : 92));
    directories = optional + (file->is64Bit ? 112 : 96);
    file->exportTable = count > 0 ? Read32(file, directories) : 0;
    file->exportTableSize = count > 0 ? Read32(file, directories + 4) : 0;
    file->importTable = count > 1 ? Read32(file, directories + 8) : 0;
    file->resourceTable = count > 2 ? Read32(file, directories + 16) : 0;
    file->resourceTableSize = count > 2 ? Read32(file, directories + 20) : 0;
    file->delayImportTable = count > 13 ? Read32(file, directories + 104) : 0;
    return 1;
}

void CbListNeededFunctions(const CbProgramFile* file, CbNeededFunction found, void* context) {
    const unsigned long step = file->is64Bit ? 8 : 4;
    unsigned long entry = file->importTable == 0 ? 0 : FindInFile(file, file->importTable);
    if (entry == 0) {
        return;
    }
    for (;; entry += 20) {
        const char* library = ReadName(file, Read32(file, entry + 12));
        unsigned long names = Read32(file, entry);
        unsigned long at;
        if (library == 0) {
            return;
        }
        if (names == 0) {
            names = Read32(file, entry + 16);
        }
        for (at = FindInFile(file, names); at != 0; at += step) {
            const unsigned long low = Read32(file, at);
            const unsigned long high = file->is64Bit ? Read32(file, at + 4) : 0;
            const int byOrdinal = file->is64Bit ? (high >> 31) != 0 : (low >> 31) != 0;
            const char* name;
            if (low == 0 && high == 0) {
                break;
            }
            name = byOrdinal ? 0 : ReadName(file, low + 2);
            if (!byOrdinal && name == 0) {
                break;
            }
            if (!found(context, library, name, byOrdinal ? (unsigned)(low & 0xFFFF) : 0)) {
                return;
            }
        }
    }
}

unsigned long CbCountOfferedFunctions(const CbProgramFile* file) {
    const unsigned long table = file->exportTable == 0 ? 0 : FindInFile(file, file->exportTable);
    const unsigned long count = table == 0 ? 0 : Read32(file, table + 24);
    return count < file->size / 4 ? count : 0;
}

static const char* OfferedName(const CbProgramFile* file, unsigned long names, unsigned long index) {
    return ReadName(file, Read32(file, names + 4 * index));
}

void CbListOfferedFunctions(const CbProgramFile* file, CbOfferedFunction found, void* context) {
    const unsigned long count = CbCountOfferedFunctions(file);
    unsigned long names, i;
    if (count == 0) {
        return;
    }
    names = FindInFile(file, Read32(file, FindInFile(file, file->exportTable) + 32));
    for (i = 0; names != 0 && i < count; ++i) {
        const char* name = OfferedName(file, names, i);
        if (name != 0) {
            found(context, name);
        }
    }
}

static int CompareNames(const char* a, const char* b) {
    while (*a != 0 && *a == *b) {
        ++a;
        ++b;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int CbOffersFunction(const CbProgramFile* file, const char* name, unsigned ordinal) {
    const unsigned long table = file->exportTable == 0 ? 0 : FindInFile(file, file->exportTable);
    unsigned long names, low, high;
    if (table == 0) {
        return 0;
    }
    if (name == 0) {
        const unsigned long first = Read32(file, table + 16);
        const unsigned long functions = FindInFile(file, Read32(file, table + 28));
        return functions != 0 && ordinal >= first && ordinal - first < Read32(file, table + 20) &&
               Read32(file, functions + 4 * (ordinal - first)) != 0;
    }
    /* the names are in order: Windows looks them up the same way */
    names = FindInFile(file, Read32(file, table + 32));
    low = 0;
    high = names == 0 ? 0 : CbCountOfferedFunctions(file);
    while (low < high) {
        const unsigned long middle = low + (high - low) / 2;
        const char* offered = OfferedName(file, names, middle);
        const int order = offered == 0 ? -1 : CompareNames(name, offered);
        if (order == 0) {
            return 1;
        }
        if (order < 0) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }
    return 0;
}

int CbReadFileVersion(const CbProgramFile* file, unsigned version[4]) {
    unsigned long at = file->resourceTable == 0 ? 0 : FindInFile(file, file->resourceTable);
    unsigned long end;
    if (at == 0) {
        return 0;
    }
    end = file->size - at < file->resourceTableSize ? file->size : at + file->resourceTableSize;
    for (; at < end && end - at >= 16; at += 4) { /* its fixed part begins with this number, on a multiple of 4 */
        if (Read32(file, at) == 0xFEEF04BDUL) {
            version[0] = Read16(file, at + 10);
            version[1] = Read16(file, at + 8);
            version[2] = Read16(file, at + 14);
            version[3] = Read16(file, at + 12);
            return 1;
        }
    }
    return 0;
}

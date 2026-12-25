// CbPlatform_GetStatusName: the name of every code in CbStatus.h. The values come from the header; only the
// names are written here, by the preprocessor, so the two cannot disagree.
#include "CbPlatform.h"

#include <array>
#include <utility>

namespace {

#define STATUS_NAME_ENTRY(code) std::pair<CbStatus, const char*>{code, #code}

constexpr std::array StatusNames = {
    STATUS_NAME_ENTRY(CB_STATUS_SUCCESS),
    STATUS_NAME_ENTRY(CB_STATUS_NO_MORE_ENTRIES),
    STATUS_NAME_ENTRY(CB_STATUS_NOT_IMPLEMENTED),
    STATUS_NAME_ENTRY(CB_STATUS_INVALID_HANDLE),
    STATUS_NAME_ENTRY(CB_STATUS_INVALID_PARAMETER),
    STATUS_NAME_ENTRY(CB_STATUS_FILE_NOT_FOUND),
    STATUS_NAME_ENTRY(CB_STATUS_END_OF_FILE),
    STATUS_NAME_ENTRY(CB_STATUS_NO_MEMORY),
    STATUS_NAME_ENTRY(CB_STATUS_BUFFER_TOO_SMALL),
    STATUS_NAME_ENTRY(CB_STATUS_OBJECT_TYPE_MISMATCH),
    STATUS_NAME_ENTRY(CB_STATUS_OBJECT_NAME_INVALID),
    STATUS_NAME_ENTRY(CB_STATUS_OBJECT_NAME_NOT_FOUND),
    STATUS_NAME_ENTRY(CB_STATUS_OBJECT_NAME_COLLISION),
    STATUS_NAME_ENTRY(CB_STATUS_OBJECT_PATH_NOT_FOUND),
    STATUS_NAME_ENTRY(CB_STATUS_SYMBOL_NOT_FOUND),
    STATUS_NAME_ENTRY(CB_STATUS_UNHANDLED_EXCEPTION),
    STATUS_NAME_ENTRY(CB_STATUS_REVISION_MISMATCH),
    STATUS_NAME_ENTRY(CB_STATUS_INVALID_IMAGE_FORMAT),
    STATUS_NAME_ENTRY(CB_STATUS_FILE_TOO_LARGE),
    STATUS_NAME_ENTRY(CB_STATUS_IO_ERROR),
    STATUS_NAME_ENTRY(CB_STATUS_NOT_INITIALIZED),
};

#undef STATUS_NAME_ENTRY

}  // namespace

extern "C" const char* CB_CALL CbPlatform_GetStatusName(CbStatus status) {
    for (const auto& [code, name] : StatusNames) {
        if (code == status) {
            return name;
        }
    }
    return "CB_STATUS_UNKNOWN";
}

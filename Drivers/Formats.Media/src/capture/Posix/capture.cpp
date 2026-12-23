#include "formats/capture/capture.hpp"

#include "core/error.hpp"

namespace cb::formats::capture {

CaptureResult capture(const CaptureOptions&) {
    throw UnsupportedError("capture", 0, "runtime image capture needs Windows (it launches and reads the target process)");
}

}  // namespace cb::formats::capture

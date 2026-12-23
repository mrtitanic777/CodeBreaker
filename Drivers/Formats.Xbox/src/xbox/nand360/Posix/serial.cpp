#include "formats/xbox/nand360/serial.hpp"

namespace cb::formats::xbox::nand360 {

std::vector<std::string> find_pico_ports() { return {}; }
std::unique_ptr<Transport> open_serial(const std::string&) { throw PicoError("serial ports are supported on Windows only for now"); }

}  // namespace cb::formats::xbox::nand360

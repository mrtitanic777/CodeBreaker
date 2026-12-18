// formats/xbox/nand360/serial.hpp -- the real wire: a PicoFlasher's USB serial port (VID 600D, PID 7001) as a Transport. Windows only for
// now (other systems get a PicoError). Nothing in the tests opens a real port; they use pico.hpp's in-memory pipe.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "formats/xbox/nand360/pico.hpp"

namespace cb::formats::xbox::nand360 {

// The COM port names of attached PicoFlashers, the first interface's port first. Empty when none (or off Windows).
std::vector<std::string> find_pico_ports();
// Opens a port ("COM7") at 115200 8N1 with short read timeouts.
std::unique_ptr<Transport> open_serial(const std::string& port);

}  // namespace cb::formats::xbox::nand360

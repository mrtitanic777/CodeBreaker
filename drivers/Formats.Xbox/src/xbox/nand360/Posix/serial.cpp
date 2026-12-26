#include "formats/xbox/nand360/serial.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <map>

#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::formats::xbox::nand360 {

namespace stdfs = std::filesystem;

namespace {

class SerialPort final : public Transport {
public:
    explicit SerialPort(const std::string& port) {
        const std::string path = port.find('/') == std::string::npos ? "/dev/" + port : port;
        file_ = ::open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
        if (file_ < 0)
            throw PicoError("cannot open " + port + (errno == EACCES ? " (no permission: your user must be in the group that owns it, often dialout)"
                                                                     : " (in use, or not there)"));
        termios how{};
        if (::tcgetattr(file_, &how) != 0 || ::ioctl(file_, TIOCEXCL) != 0) {
            close();
            throw PicoError(port + " is no serial port");
        }
        ::cfmakeraw(&how);   // (8 data bits, no parity, every byte as it is)
        how.c_cflag &= ~static_cast<tcflag_t>(CSTOPB | CRTSCTS);
        how.c_cflag |= CREAD | CLOCAL;
        how.c_cc[VMIN] = 0;   // (a read gives at once what is there; read() below waits until its own deadline)
        how.c_cc[VTIME] = 0;
        ::cfsetspeed(&how, B115200);
        ::tcsetattr(file_, TCSANOW, &how);
        int lines = TIOCM_DTR | TIOCM_RTS;
        (void)::ioctl(file_, TIOCMBIS, &lines);   // (a pseudo-terminal has none)
    }
    ~SerialPort() override { close(); }
    void write(ByteView data) override {
        std::size_t done = 0;
        while (done < data.size()) {
            const ssize_t n = ::write(file_, data.data() + done, data.size() - done);
            if (n > 0) {
                done += static_cast<std::size_t>(n);
            } else if (n < 0 && errno != EAGAIN && errno != EINTR) {
                throw PicoError("serial write failed");
            } else if (!wait(POLLOUT, std::chrono::milliseconds(5000))) {
                throw PicoError("serial write failed");
            }
        }
    }
    bool read(ByteSpan out, std::chrono::milliseconds timeout) override {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        std::size_t done = 0;
        while (done < out.size()) {
            const ssize_t n = ::read(file_, out.data() + done, out.size() - done);
            if (n > 0) {
                done += static_cast<std::size_t>(n);
                continue;
            }
            if (n < 0 && errno != EAGAIN && errno != EINTR) throw PicoError("serial read failed");
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
            if (left.count() <= 0 || !wait(POLLIN, left)) return false;
        }
        return true;
    }
    void discard_input() override { ::tcflush(file_, TCIOFLUSH); }
    void close() override {
        if (file_ >= 0) ::close(std::exchange(file_, -1));
    }

private:
    // Whether the port is ready for `events` before `most` has passed.
    bool wait(short events, std::chrono::milliseconds most) {
        pollfd p{file_, events, 0};
        const int ready = ::poll(&p, 1, static_cast<int>(std::min<std::chrono::milliseconds::rep>(most.count(), 1 << 30)));
        if (ready > 0 && (p.revents & events) == 0) throw PicoError("the serial port is gone");
        return ready > 0 || (ready < 0 && errno == EINTR);
    }

    int file_ = -1;
};

// The number a file under /sys holds, or -1.
int sys_number(const stdfs::path& file) {
    try {
        return std::stoi(std::string(text::trim(fs::read_text(file))), nullptr, 16);
    } catch (const std::exception&) {   // (another kind of device has no such file)
        return -1;
    }
}

}  // namespace

std::vector<std::string> find_pico_ports() {
    // /sys/class/tty/ttyACM0/device is the USB interface (bInterfaceNumber), and its parent the device (idVendor, idProduct)
    std::map<std::pair<int, std::string>, std::string> found;
    std::error_code ec;
    for (stdfs::directory_iterator it("/sys/class/tty", ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (!name.starts_with("ttyACM") && !name.starts_with("ttyUSB")) continue;
        std::error_code none;
        const stdfs::path interface = stdfs::canonical(it->path() / "device", none);
        if (none || sys_number(interface.parent_path() / "idVendor") != 0x600D || sys_number(interface.parent_path() / "idProduct") != 0x7001) continue;
        found.emplace(std::pair{sys_number(interface / "bInterfaceNumber"), name}, "/dev/" + name);
    }
    std::vector<std::string> out;
    for (const auto& [key, port] : found) out.push_back(port);
    return out;
}

std::unique_ptr<Transport> open_serial(const std::string& port) { return std::make_unique<SerialPort>(port); }

}  // namespace cb::formats::xbox::nand360

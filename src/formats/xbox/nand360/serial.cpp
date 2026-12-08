#include "formats/xbox/nand360/serial.hpp"

#include <algorithm>
#include <map>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace cb::formats::xbox::nand360 {

#ifdef _WIN32

namespace {

class SerialPort final : public Transport {
public:
    explicit SerialPort(const std::string& port) {
        const std::string path = "\\\\.\\" + port;
        h_ = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h_ == INVALID_HANDLE_VALUE) throw PicoError("cannot open " + port + " (in use, or not there)");
        DCB dcb{};
        dcb.DCBlength = sizeof dcb;
        if (GetCommState(h_, &dcb)) {
            dcb.BaudRate = CBR_115200; dcb.ByteSize = 8; dcb.Parity = NOPARITY; dcb.StopBits = ONESTOPBIT;
            dcb.fOutxCtsFlow = FALSE; dcb.fRtsControl = RTS_CONTROL_ENABLE; dcb.fDtrControl = DTR_CONTROL_ENABLE;
            SetCommState(h_, &dcb);
        }
        COMMTIMEOUTS to{};
        to.ReadIntervalTimeout = MAXDWORD;   // return at once with what is there; read() loops until its own deadline
        to.WriteTotalTimeoutConstant = 5000;
        SetCommTimeouts(h_, &to);
        SetupComm(h_, 1 << 16, 1 << 16);
    }
    ~SerialPort() override { close(); }
    void write(ByteView data) override {
        std::size_t done = 0;
        while (done < data.size()) {
            DWORD n = 0;
            if (!WriteFile(h_, data.data() + done, static_cast<DWORD>(data.size() - done), &n, nullptr) || n == 0) throw PicoError("serial write failed");
            done += n;
        }
    }
    bool read(ByteSpan out, std::chrono::milliseconds timeout) override {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        std::size_t done = 0;
        while (done < out.size()) {
            DWORD n = 0;
            if (!ReadFile(h_, out.data() + done, static_cast<DWORD>(out.size() - done), &n, nullptr)) throw PicoError("serial read failed");
            done += n;
            if (n == 0) {
                if (std::chrono::steady_clock::now() >= deadline) return false;
                Sleep(1);
            }
        }
        return true;
    }
    void discard_input() override { PurgeComm(h_, PURGE_RXCLEAR | PURGE_TXCLEAR); }
    void close() override {
        if (h_ != INVALID_HANDLE_VALUE) { CloseHandle(h_); h_ = INVALID_HANDLE_VALUE; }
    }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

}  // namespace

std::vector<std::string> find_pico_ports() {
    // HKLM\SYSTEM\CurrentControlSet\Enum\USB\VID_600D&PID_7001[&MI_xx]\<instance>\Device Parameters : PortName
    std::map<int, std::string> by_interface;
    const auto open = [](HKEY parent, const std::string& name, HKEY& out) { return RegOpenKeyExA(parent, name.c_str(), 0, KEY_READ, &out) == ERROR_SUCCESS; };
    const auto names = [](HKEY key) {
        std::vector<std::string> v;
        char buf[256];
        for (DWORD i = 0;; ++i) {
            DWORD len = sizeof buf;
            if (RegEnumKeyExA(key, i, buf, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            v.emplace_back(buf, len);
        }
        return v;
    };
    HKEY usb{};
    if (!open(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Enum\\USB", usb)) return {};
    for (const std::string& device : names(usb)) {
        if (device.rfind("VID_600D&PID_7001", 0) != 0) continue;
        const std::size_t mi = device.find("MI_");
        const int iface = mi == std::string::npos ? 0 : std::stoi(device.substr(mi + 3), nullptr, 16);
        HKEY dev{};
        if (!open(usb, device, dev)) continue;
        for (const std::string& instance : names(dev)) {
            HKEY params{};
            if (!open(dev, instance + "\\Device Parameters", params)) continue;
            char port[64];
            DWORD len = sizeof port;
            if (RegQueryValueExA(params, "PortName", nullptr, nullptr, reinterpret_cast<LPBYTE>(port), &len) == ERROR_SUCCESS && len > 1)
                by_interface.emplace(iface, std::string(port, strnlen(port, len)));
            RegCloseKey(params);
        }
        RegCloseKey(dev);
    }
    RegCloseKey(usb);
    std::vector<std::string> out;
    for (auto& [i, p] : by_interface) out.push_back(p);
    return out;
}

std::unique_ptr<Transport> open_serial(const std::string& port) { return std::make_unique<SerialPort>(port); }

#else

std::vector<std::string> find_pico_ports() { return {}; }
std::unique_ptr<Transport> open_serial(const std::string&) { throw PicoError("serial ports are supported on Windows only for now"); }

#endif

}  // namespace cb::formats::xbox::nand360

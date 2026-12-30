#pragma once

// What the runtime needs from the system it runs on (docs/xbox360/runtime.md, 2.7): the runtime's code asks the system
// through here, so another host (NexiaOS, Linux) implements this file's functions and the kernel, XAM and the rest do not
// change. Windows is the first implementation (platform/win32/). Plain C++ only: no system types. Modelled on the Native
// dashboard's core/platform/platform.h.
//
// Moved so far: the program, time, files and volumes, controllers, sound out, the network, the window with its keyboard and
// mouse, guest memory, faults, threads, random bytes; hashes and ciphers need no system at all (crypto/crypto.h). Still
// Windows in their own files: the GPU (gpu/: Direct3D 12 is the Windows backend; a software Xenos renderer is to come),
// the system UI's host dialogs and image decoding (WIC), and the debugging tools (kernel/profiler.cpp,
// kernel/watchpoint.cpp: debug registers and thread sampling).

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace platform
{
    // ---- the program ----

    // The file the runtime is linked into (the title's program, or the title DLL Native Dashboard loads), and where its code
    // starts (host addresses in reports are offsets from it).
    std::filesystem::path ProgramPath();
    void SetProgram(const void* address);   // something in it: the runtime is a DLL of its own beside it
    uintptr_t ProgramBase();
    // The error box of a fatal error (the program ends after it).
    void ShowFatalError(const std::string& text);
    // The program writes to a console window (started from one, or given one).
    bool HasConsole();
    // When the console window is the program's own (it opened with the program and closes with it): asks for a key first,
    // so its text can be read.
    void PauseIfOwnConsole();
    // Ends the process at once with `code` (no static destructors: the runtime's threads keep running until then).
    [[noreturn]] void EndProcess(int code);
    // Debugger output (nothing where there is none).
    void DebugOutput(const std::string& line);
    // An environment variable (nullopt: not set), and setting one for this process and the processes it starts.
    std::optional<std::string> GetEnv(const std::string& name);
    void SetEnv(const std::string& name, const std::string& value);
    // The emulated console is the foreground workload: the process runs above normal priority.
    void RaiseProcessPriority();
    // With two threads to a core and six cores or more: one of each core's two for the program's threads, which Windows
    // otherwise packs in pairs onto few cores (the command processor beside the title's render thread). A thread that is
    // given processors of its own is not held to it. False when nothing was changed.
    bool SpreadOverCores();
    // A host code address as "<module>+<offset>" (the module's file name; "?" outside every module).
    std::string CodeAddressName(const void* address);
    // Bytes from the system's cryptographic random source.
    void RandomBytes(void* out, size_t size);

    // ---- time ----

    // Milliseconds since some fixed start (does not wrap).
    uint64_t TickCount();
    // A high-resolution counter and its ticks per second.
    uint64_t PerformanceCounter();
    uint64_t PerformanceFrequency();
    // FILETIME: 100 ns intervals since 1601-01-01 UTC.
    uint64_t FileTimeNow();
    // Sleeps and timed waits wake within about a millisecond (the system's default can be 15.6 ms).
    void RequestFineTimer();
    void SleepMs(uint32_t ms);
    // Gives the rest of the time slice to another ready thread.
    void YieldThread();

    // A calendar date and time (SYSTEMTIME): month 1-12, day of week 0 = Sunday.
    struct DateTime
    {
        uint16_t year = 1601, month = 1, dayOfWeek = 1, day = 1, hour = 0, minute = 0, second = 0, milliseconds = 0;
    };
    // The machine's time zone (TIME_ZONE_INFORMATION): biases in minutes (UTC = local + bias), `standardDate` /
    // `daylightDate` the changes (month 0: none).
    struct TimeZone
    {
        int32_t bias = 0, standardBias = 0, daylightBias = 0;
        std::u16string standardName, daylightName;
        DateTime standardDate{ 0, 0, 0, 0 }, daylightDate{ 0, 0, 0, 0 };
        bool daylightAdjustmentOff = false; // the user turned daylight saving's adjustment off
    };
    TimeZone CurrentTimeZone();
    // The user's clock is 24-hour.
    bool Uses24HourClock();

    // ---- files ----
    //
    // A file stays open while other handles read, write, rename or delete it (the console's file system lets a title do
    // all of these to a file it has open).

    using File = intptr_t;
    constexpr File kNoFile = -1;

    enum class OpenMode
    {
        kExisting,         // it must exist
        kCreateNew,        // it must not exist
        kCreateAlways,     // made, or emptied
        kOpenAlways,       // opened, or made
        kTruncateExisting, // it must exist; emptied
    };

    // Opens a file for reading (and writing when `write`), or a directory (`directory`: for its handle, reading only).
    File OpenFile(const std::filesystem::path& path, bool write, OpenMode mode, bool directory = false);
    void CloseFile(File file);
    // Bytes read at `offset` (fewer at the end of the file, 0 at or past it), or -1 on an error (LastError says which).
    int64_t ReadFileAt(File file, uint64_t offset, void* buffer, size_t size);
    // Bytes written at `offset`, or -1 on an error.
    int64_t WriteFileAt(File file, uint64_t offset, const void* buffer, size_t size);
    // The file's length: shortened or lengthened (zero-filled).
    bool SetFileSize(File file, uint64_t size);
    bool FlushFile(File file);
    // FILETIMEs (0: left as it is) and FAT attributes (read-only 0x01, hidden 0x02, system 0x04, archive 0x20, normal 0x80;
    // 0: left as they are).
    bool SetFileBasics(File file, uint64_t created, uint64_t accessed, uint64_t written, uint64_t changed, uint32_t attributes);
    // The file is deleted when its last handle closes (or not, `remove` false).
    bool SetDeleteOnClose(File file, bool remove);
    // Moves a file or directory to `to` (replacing a file there when `replace`).
    bool RenamePath(const std::filesystem::path& from, const std::filesystem::path& to, bool replace);

    struct FileInfo
    {
        bool exists = false;
        bool directory = false;
        uint64_t size = 0;
        uint64_t created = 0, accessed = 0, written = 0; // FILETIME
        uint32_t attributes = 0; // FAT attributes (read-only 0x01, hidden 0x02, system 0x04, directory 0x10, archive 0x20)
    };
    FileInfo StatPath(const std::filesystem::path& path);

    // ---- volumes ----

    // Free and total bytes of the volume holding `path`.
    bool DiskSpace(const std::filesystem::path& path, uint64_t& freeBytes, uint64_t& totalBytes);
    // The root of the volume holding `path` ("C:\"); empty when unknown.
    std::filesystem::path VolumeRoot(const std::filesystem::path& path);
    // A mounted volume: its root, label, serial number, and whether it is removable or on a USB bus.
    struct Volume
    {
        std::filesystem::path root;
        std::u16string label;
        uint32_t serial = 0;
        bool usb = false;
    };
    bool VolumeInfo(const std::filesystem::path& root, Volume& volume);
    // The machine's fixed and removable volumes that have a medium (optical, network and RAM drives are not storage).
    // `skipped` gets a line for each other one.
    std::vector<Volume> Volumes(std::vector<std::string>* skipped = nullptr);

    // ---- controllers ----

    // XINPUT_GAMEPAD: buttons (0x0400 the Guide button, where the system reports it), triggers 0-255, sticks.
    struct Pad
    {
        uint16_t buttons = 0;
        uint8_t leftTrigger = 0, rightTrigger = 0;
        int16_t leftX = 0, leftY = 0, rightX = 0, rightY = 0;
    };
    // Controller `index` (0-3); false when none is connected there. Cheap to call every frame for every index (an
    // empty slot is asked again only now and then).
    bool ReadPad(int index, Pad& pad);
    // Rumble, 0-65535 per motor (left: the low-frequency one). False when no controller is connected there.
    bool SetRumble(int index, uint16_t left, uint16_t right);

    // ---- sound ----

    // Speaker positions (the bits of WAVEFORMATEXTENSIBLE's channel mask): a device's channels are its positions in
    // ascending bit order.
    namespace speaker
    {
        constexpr uint32_t kFrontLeft = 0x1, kFrontRight = 0x2, kFrontCenter = 0x4, kLowFrequency = 0x8;
        constexpr uint32_t kBackLeft = 0x10, kBackRight = 0x20, kBackCenter = 0x100, kSideLeft = 0x200,
                           kSideRight = 0x400;
    }

    // The output device as opened: its channels and their positions, its own mix rate (the stream's rate is converted
    // to it by the system), the frames it buffers.
    struct AudioDevice
    {
        uint32_t channels = 0, positions = 0, deviceRate = 0, bufferFrames = 0;
    };
    // Opens the default output device for a float stream at `rate` in the device's own channel layout, and starts it:
    // `fill` is called on the platform's own high-priority thread for `frames` frames of interleaved samples (silence
    // until it writes them) whenever the device needs more; it may be called before StartAudio returns. `mute`: the stream runs with the device's timing, silenced in the system's mixer. False
    // with `error` set when there is no device.
    bool StartAudio(uint32_t rate, bool mute, AudioDevice& device, std::function<void(float* out, uint32_t frames)> fill,
                    std::string& error);

    // ---- the window ----
    //
    // One window: the game's picture, its keys and its mouse. It is opened on one thread, whose Pump delivers its
    // events to the handler; the GPU backend draws into it through NativeHandle (Direct3D 12's swap chain on Windows),
    // a host without one shows CPU frames with PresentPixels.
    namespace window
    {
        // Key numbers are Windows' virtual-key numbers ('A'-'Z', '0'-'9', and these), which a host with other numbers
        // translates; left and right Shift and Ctrl are told apart, Alt is kAlt.
        namespace key
        {
            constexpr int kBack = 0x08, kTab = 0x09, kReturn = 0x0D, kAlt = 0x12, kPause = 0x13, kEscape = 0x1B,
                          kSpace = 0x20, kPageUp = 0x21, kPageDown = 0x22, kHome = 0x24, kLeft = 0x25, kUp = 0x26,
                          kRight = 0x27, kDown = 0x28, kF1 = 0x70, kF2 = 0x71, kF3 = 0x72, kF4 = 0x73, kF9 = 0x78, kF11 = 0x7A,
                          kLeftShift = 0xA0, kRightShift = 0xA1, kLeftControl = 0xA2, kRightControl = 0xA3;
        }

        enum class EventType
        {
            kFocus,       // the window has the keyboard
            kBlur,        // it lost it
            kKey,         // key, down, repeat, alt, system
            kCharacter,   // character: typed text (after the keyboard layout)
            kMouseButton, // button (0 left, 1 right), down
            kWheel,       // notches (+ away from the player)
            kMouseMotion, // dx, dy: raw relative motion (only while the mouse is captured)
            kResized,     // the client area changed size (not minimized)
            kPaint,       // the picture must be drawn again
            kClose,       // the player closes the window
        };
        struct Event
        {
            EventType type;
            int key = 0;
            bool down = false, repeat = false;
            bool alt = false;    // Alt was held
            bool leftOfOne = false; // the key left of 1, whatever the keyboard layout calls it
            bool system = false; // a key the system sees with Alt (Windows' WM_SYSKEY*): unhandled ones reach it
            char16_t character = 0;
            int button = 0;
            int notches = 0;
            int32_t dx = 0, dy = 0;
        };
        // Returns true when the event was handled (the system does nothing more with it).
        using Handler = std::function<bool(const Event&)>;

        struct Options
        {
            std::string title;
            uint32_t width = 0, height = 0; // the client area
            uint64_t parent = 0;            // a host's window to fill as its child (a native handle's number), or 0
        };
        // Opens the window (hidden until Show) on the calling thread; false with `error` when it cannot.
        bool Open(const Options& options, Handler handler, std::string& error);
        void Show();
        // The calling (window) thread: delivers the waiting events; Wait sleeps until an event comes, Wake is called
        // (from any thread), or `timeoutMs` passes (-1: no limit).
        void Pump();
        void Wait(int timeoutMs);
        void Wake();
        bool Hosted(); // a child of the parent given to Open
        bool Focused();
        void ClientSize(uint32_t& width, uint32_t& height);
        // Borderless full screen on the window's monitor; windowed again restores its size and place.
        void SetFullscreen(bool fullscreen);
        bool Fullscreen();
        // Refreshes a second of the monitor the window is on (the main one without a window); 60 when the system can't say.
        double DisplayRefreshRate();
        // The mouse kept inside the window and hidden, its motion coming as kMouseMotion; released on kBlur.
        void CaptureMouse(bool capture);
        bool MouseCaptured();
        // The window's native handle (an HWND on Windows) for the GPU backend.
        void* NativeHandle();
        // A CPU frame (32-bit B8G8R8X8 rows `stride` bytes apart) scaled into the window keeping its aspect ratio,
        // black around it.
        void PresentPixels(const uint32_t* pixels, uint32_t width, uint32_t height, uint32_t stride);
    }

    // ---- the network (IPv4, as the console's) ----
    //
    // The console's sockets are sockets of the machine. Addresses and ports are in host byte order (0x7F000001 =
    // 127.0.0.1). Errors, option levels and option names are Winsock's numbers, which the console's Winsock shares (a
    // host with other numbers translates): WSAEWOULDBLOCK 10035, SOL_SOCKET 0xFFFF, SO_BROADCAST 0x20 ...
    namespace net
    {
        // The adapter the internet is routed through (its route to a public address; nothing is sent), else the first
        // that is up and has a gateway: its address, mask, gateways and DNS servers (up to 4, 0 after the last),
        // whether DHCP set it, its name. False: no connected adapter.
        struct Adapter
        {
            uint32_t address = 0, mask = 0;
            uint32_t gateways[4] = {}, dnsServers[4] = {};
            bool dhcp = false, hasDns = false;
            std::string name;
        };
        bool PrimaryAdapter(Adapter& adapter);
        // A host name's IPv4 addresses (a dotted address is its own); false when it has none.
        bool Resolve(const std::string& host, std::vector<uint32_t>& addresses);

        using Socket = intptr_t;
        constexpr Socket kNoSocket = -1;
        constexpr int kWouldBlock = 10035, kInvalidArgument = 10022, kNotSocket = 10038;
        constexpr int kSolSocket = 0xFFFF, kIpProtoTcp = 6;
        // The calling thread's last socket error (Winsock numbering).
        int LastError();

        Socket OpenTcp();
        Socket OpenUdp();
        void Close(Socket s);
        bool Bind(Socket s, uint32_t address, uint16_t port); // address 0: any; port 0: the system picks
        bool Connect(Socket s, uint32_t address, uint16_t port);
        bool Listen(Socket s, int backlog);
        Socket Accept(Socket s, uint32_t* address, uint16_t* port);
        bool Shutdown(Socket s, int how); // 0 receives, 1 sends, 2 both
        // Bytes sent / received (0 received: the peer closed), -1 on an error. `flags` are Winsock's (MSG_PEEK 2 ...).
        int Send(Socket s, const void* data, size_t size, int flags = 0);
        int Receive(Socket s, void* data, size_t size, int flags = 0);
        int SendTo(Socket s, const void* data, size_t size, int flags, uint32_t address, uint16_t port);
        int ReceiveFrom(Socket s, void* data, size_t size, int flags, uint32_t* address, uint16_t* port);
        // A whole-number option (BOOLs, sizes, timeouts in ms), and SO_LINGER's pair.
        bool SetOption(Socket s, int level, int option, uint32_t value);
        bool GetOption(Socket s, int level, int option, uint32_t& value);
        bool SetLinger(Socket s, bool on, uint16_t seconds);
        bool SetBlocking(Socket s, bool blocking);
        // Bytes waiting to be received (FIONREAD).
        bool Pending(Socket s, uint32_t& bytes);
        // The socket's own address (after Bind or Connect) and its peer's.
        bool LocalAddress(Socket s, uint32_t& address, uint16_t& port);
        bool PeerAddress(Socket s, uint32_t& address, uint16_t& port);
        // Waits until a socket of `read` can be read (or the peer closed), one of `write` written, or one of `error` has
        // failed, or `timeoutUs` passed (-1: no limit); each set is left with its ready sockets. The number ready, -1 on
        // an error.
        int Select(std::vector<Socket>* read, std::vector<Socket>* write, std::vector<Socket>* error, int64_t timeoutUs);
        // Data waiting (or the peer closed) within `timeoutMs` (0: now).
        bool Readable(Socket s, int timeoutMs);
        // An ICMP echo to `address` carrying `data`: true when it answered within `timeoutMs` (blocks until then).
        bool Ping(uint32_t address, const void* data, size_t size, int timeoutMs);
    }

    // ---- guest memory ----
    //
    // The guest's 4 GiB, its physical memory seen through three windows, and the indirect-call table after them
    // (memory.h) are one reservation of host address space, laid out as consecutive regions.

    enum class Protection
    {
        kNoAccess,
        kReadOnly,
        kReadWrite,
    };

    struct GuestRegion
    {
        uint64_t size = 0;
        // false: address space with nothing behind it, committed later (Commit); true: a view of physical memory, the whole
        // of it (every view shows the same pages), read-write.
        bool physicalView = false;
    };

    // Reserves the regions one after the other; the physical memory every view shows is `physicalSize` bytes, zero-filled,
    // backed only where touched. The start of the first region, or nullptr with `error` set.
    uint8_t* ReserveGuestSpace(const std::vector<GuestRegion>& regions, uint64_t physicalSize, std::string& error);
    // A view of the physical memory outside the guest space (the GPU's heap opens it). Null when it cannot be made.
    void* PhysicalMemoryView();
    // Commits pages of a reserved region (zero-filled the first time), changes their protection (`guard`: the first touch
    // faults once, as PAGE_GUARD), or gives them back. False on failure.
    bool Commit(void* address, size_t size, Protection protection, bool guard = false);
    bool Protect(void* address, size_t size, Protection protection, bool guard = false);
    void Decommit(void* address, size_t size);
    // Whether the page holding `address` is committed, and its protection.
    bool QueryPage(const void* address, bool& committed, Protection& protection);
    // The last call's system error, as text.
    std::string LastError();

    // ---- faults ----

    enum class FaultKind
    {
        kAccessViolation,
        kGuardPage,
        kSingleStep,     // the trap flag or a debug register
        kStackOverflow,
        kIllegalInstruction,
        kOther,
    };

    struct Fault
    {
        FaultKind kind = FaultKind::kOther;
        uint32_t code = 0;            // the system's own code for it (for the log)
        const void* pc = nullptr;     // the faulting instruction
        bool write = false;           // an access violation: a write
        bool execute = false;         // an access violation: running code there
        const void* address = nullptr; // an access violation: the address touched
        uint64_t debugStatus = 0;     // a single step: DR6
        bool singleStep = false;      // in and out: the trap flag (set: one more instruction, then kSingleStep)
        void* system = nullptr;       // the system's own record (HostStack walks it)
    };

    enum class FaultAction
    {
        kContinue,   // handled: run on (with `singleStep` applied)
        kPass,       // not this handler's: the next one, then the system's
    };

    using FaultHandler = FaultAction (*)(Fault& fault);
    // Handlers run in the faulting thread, the last added first when `first`.
    void AddFaultHandler(FaultHandler handler, bool first = true);
    // The faulting thread's host stack as " +<offset>" frames in the program (for a fatal error's report).
    std::string HostStack(const Fault& fault);

    // ---- threads ----

    using Thread = void*;

    enum class ThreadPriority
    {
        kBelowNormal,
        kNormal,
        kAboveNormal,
        kHighest,
        kTimeCritical,
    };

    // Starts `entry(parameter)` on a new thread with `stackSize` bytes of stack (reserved, committed as it grows),
    // suspended when `suspended` (Resume starts it). Null on failure. The handle is the caller's until Release.
    Thread StartThread(void (*entry)(void*), void* parameter, size_t stackSize, bool suspended = false);
    // A handle to the calling thread that other threads can use (Suspend, Resume, SetPriority, Join); Release it.
    Thread CurrentThread();
    void Release(Thread thread);
    // Waits for the thread to end: true when it has, false when `timeoutMs` passed first (kForever: no limit).
    constexpr uint32_t kForever = 0xFFFFFFFF;
    bool Join(Thread thread, uint32_t timeoutMs = kForever);
    // Suspend counts, as the system keeps them: the previous count, or -1 on failure.
    int Suspend(Thread thread);
    int Resume(Thread thread);
    bool SetPriority(Thread thread, ThreadPriority priority);
}

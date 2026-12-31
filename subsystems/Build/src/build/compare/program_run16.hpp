// build/compare/program_run16.hpp -- a whole 16-bit program run in the emulator: a DOS program (MZ) or one for Windows (NE), with the part of DOS and of
// Windows that a C library and small programs ask for. It is how a program linked here is compared with the one Microsoft's linker makes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace cb::build::compare {

struct ProgramRun16 {
    std::string out;      // what it wrote; of a Windows program also what it asked Windows for that a user would see, a line each
    int exit_code = 0;
    std::string failed;   // why it did not come to its end: a call nothing here answers, a crash
};
inline constexpr std::size_t kMostSteps16 = 400'000'000;

// Without a coprocessor each of its instructions is interrupt 7, as on a 486SX. A Windows program that computes with floating point then needs WIN87EM.DLL
// in its folder.
enum class Coprocessor : std::uint8_t { Present, Absent };

// `program` is run with `command_line`; its files are those of `folder`. Libraries (NAME.DLL) are taken from there too, and the programs that a DOS program starts.
// `keys` are struck on the keyboard; when a program waits for one more, it fails.
ProgramRun16 run_program16(const std::filesystem::path& program, std::string_view command_line, const std::filesystem::path& folder, std::size_t most = kMostSteps16, Coprocessor coprocessor = Coprocessor::Present,
                           std::string_view keys = {});

}  // namespace cb::build::compare

// build/compare/machine16.hpp -- an 8086 with 1 MB, and DOS for one program: what program_run16.cpp and program_run16_windows.cpp share.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "build/compare/program_run16.hpp"
#include "core/bytes.hpp"
#include "core/unicorn_api.hpp"

namespace cb::build::compare {

struct Far {
    std::uint16_t segment = 0, offset = 0;
    std::uint32_t linear() const { return segment * 16u + offset; }
    bool operator==(const Far&) const = default;
};

// The program is over, by itself or not.
struct ProgramEnd {
    int exit_code = 0;
};
struct ProgramFault : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct NoRoom : ProgramFault {
    NoRoom() : ProgramFault("it does not fit into memory") {}
};
struct NoProgram : ProgramFault {
    using ProgramFault::ProgramFault;
};

class Machine16 {
public:
    enum Register : std::uint8_t { AX, BX, CX, DX, SI, DI, BP, SP, CS, DS, ES, SS, IP, Flags };

    Machine16(std::filesystem::path folder, std::size_t most, Coprocessor coprocessor);
    const bool has_coprocessor;

    std::uint16_t get(Register r) const;
    void set(Register r, std::uint16_t v);
    std::uint16_t coprocessor_control() const;
    void set_coprocessor_control(std::uint16_t v);
    std::uint8_t byte(std::uint32_t at) const;
    std::uint16_t word(std::uint32_t at) const;
    void set_byte(std::uint32_t at, std::uint8_t v);
    void set_word(std::uint32_t at, std::uint16_t v);
    void write(std::uint32_t at, const Bytes& data);
    std::string text(Far at, char end = '\0') const;
    void set_text(Far at, std::string_view s);
    void push(std::uint16_t v);
    std::uint16_t pop();

    // Free memory, in paragraphs, from below; 0 when there is none.
    std::uint16_t take(std::uint32_t paragraphs);
    void give_back(std::uint16_t segment);
    bool resize(std::uint16_t segment, std::uint32_t paragraphs);
    std::uint32_t most_free() const;
    std::uint32_t size_of(std::uint16_t segment) const;   // in paragraphs

    // Runs until the program ends (ProgramEnd is thrown) or a gate that is a way back is reached.
    // A gate is a far address outside the program; reaching it calls `at_gate` with its number.
    static constexpr std::uint16_t kGates = 0xF000;
    static constexpr unsigned kReturn = 0;                // the gate a call from here returns to
    static Far gate(unsigned number) { return {kGates, static_cast<std::uint16_t>(number * 4)}; }
    std::function<void(unsigned)> at_gate;
    void run();
    // Calls the program: `arguments` pushed in their order. CS:IP and the stack are as before afterwards.
    void call(Far function, const std::vector<std::uint16_t>& arguments);
    // DOS's service in the registers (INT 21h).
    void dos();
    // A DOS program (MZ, or the bytes of a .com file) into free memory, ready to run.
    void load(const Bytes& program, std::string_view tail, std::string_view path, std::string_view variables = kVariables);
    static constexpr std::string_view kVariables{"PATH=C:\\", 9};
    // A program's segment prefix and that much memory from it on (0: all there is). `tail`: what was typed behind its name. `variables`: NAME=VALUE, each with its 0.
    std::uint16_t make_prefix(std::string_view tail, std::string_view path, std::string_view variables = kVariables, std::uint32_t paragraphs = 16);

    std::string out;
    std::string keys;                                     // what is struck on the keyboard, the next one first
    const std::filesystem::path folder;

private:
    struct File {
        std::filesystem::path path;
        Bytes bytes;
        std::size_t at = 0;
        bool changed = false;
        bool is_screen = false;
    };
    void interrupt(unsigned number);
    bool access_rights();
    void done(std::uint16_t ax);
    void refused(std::uint16_t error);
    std::filesystem::path path_of(std::string_view name) const;
    std::uint16_t open(const std::filesystem::path& path, bool make_new);
    void close(File& file) const;
    void find();
    void write_chain();
    void load_program(const Bytes& exe, std::string_view tail, std::string_view path, std::string_view variables);
    void load_plain_program(const Bytes& program, std::string_view tail, std::string_view path, std::string_view variables);
    void place_image(const Bytes& exe, std::uint16_t segment, std::uint16_t base);
    void run_another(std::string_view name, Far given);
    void read_name(std::uint8_t how);
    int key();
    void show_key(int key);
    void end(int exit_code);

    emu::unicorn::Handle handle_;
    std::size_t left_;
    std::optional<unsigned> stopped_by_;                  // the interrupt that stopped the processor
    bool returned_ = false;
    struct Block {
        std::uint32_t size = 0;
        std::uint16_t owner = 0;                          // the program's prefix
    };
    std::map<std::uint16_t, Block> taken_;                // memory: by the first paragraph
    bool from_above_ = false;                             // new blocks are the last that fit
    bool is_chained_ = false;                             // the program may look at DOS's chain of it
    std::map<std::uint16_t, std::shared_ptr<File>> files_;     // (two numbers may be one file)
    std::set<std::filesystem::path> kept_;                // files that are only to be read
    std::map<std::filesystem::path, std::pair<std::uint16_t, std::uint16_t>> times_;      // the time and date that the program gave a file
    std::string folder_now_;                              // below `folder`, with /
    Far transfer_;                                        // the area of FindFirst
    std::vector<std::filesystem::path> found_;
    std::uint16_t prefix_ = 0;
    std::uint32_t ticks_ = 0x10000;
    std::uint16_t last_exit_ = 0;                         // of the one that ended last
};

// A Windows program (program_run16_windows.cpp), to its end.
void run_windows_program(Machine16& machine, const Bytes& exe, const std::filesystem::path& path, std::string_view command_line);

}  // namespace cb::build::compare

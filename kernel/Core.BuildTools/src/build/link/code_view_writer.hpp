// The CodeView records of a program as LINK hands them to CVPACK (NB05): each module's own, one behind the other, and a directory. What the places in a
// program are called is another matter for each kind of program, and so is what a table of its segments says.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build/link/program.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

class CodeViewWriter {
public:
    virtual ~CodeViewWriter() = default;
    Bytes run();

protected:
    enum class Kind : std::uint16_t {
        Module = 0x120, Types = 0x121, Publics = 0x123, Symbols = 0x124, Lines = 0x127, Libraries = 0x128, Segments = 0x12D, SegmentNames = 0x12E, PrecompiledTypes = 0x12F,
    };
    // Where something is, as a debugger is told.
    struct Place {
        std::uint16_t segment = 0;                                      // from 1 on
        std::uint32_t offset = 0;
    };
    struct Stretch {
        Place begin;
        std::uint32_t size = 0;
        std::size_t first = 0;                                          // the first of the module's segments that is in it
    };
    // What the linker made itself and numbers in front of the modules from files.
    struct Made {
        std::string file, name;
        Place place;                                                    // of the name, when there is one
    };

    CodeViewWriter(const Program& program, std::vector<std::string> libraries) : p_(program), libraries_(std::move(libraries)) {}

    virtual Place place(std::size_t module, std::size_t segment, std::uint32_t offset) const = 0;
    virtual Place number_of_its_own(std::uint32_t value) const = 0;
    virtual std::uint32_t from_base(std::size_t module, std::size_t segment, std::uint32_t offset) const = 0;
    // The modules, as they are numbered.
    virtual std::vector<std::size_t> in_order() const = 0;
    virtual std::vector<Made> made() const { return {}; }
    virtual std::uint16_t library_number(std::size_t module) const = 0;                     // of the library that it is from
    virtual std::vector<std::vector<Stretch>> code() const = 0;                             // by module
    // Whether lines go on in one list where another stretch of the file's ends.
    virtual bool joins_lines() const = 0;
    // Whether names of numbers are among the names.
    virtual bool lists_numbers() const = 0;
    virtual void segments() = 0;

    // (one whose name is a blank is of the command that called the linker)
    bool is_from_a_file(std::size_t m) const { return !p_.is_imports(m) && m != p_.debug_directory() && !p_.modules()[m].file.empty() && p_.modules()[m].name != " "; }
    void begin(Kind kind, std::optional<std::uint16_t> module = std::nullopt);
    void end() { entries_.back().size = static_cast<std::uint32_t>(out_.size()) - entries_.back().at; }

    const Program& p_;
    Bytes out_;

private:
    struct Entry {
        Kind kind = Kind::Module;
        std::uint16_t module = 0;
        std::uint32_t at = 0, size = 0;
    };
    // Lines of one file, by the places of the program.
    struct Lines {
        Place begin;
        std::uint32_t last = 0;
        std::vector<LineRun::Line> all;
    };

    std::uint16_t number(std::size_t i) const { return static_cast<std::uint16_t>(made_.size() + i + 1); }
    Bytes finished(std::size_t module, const DebugPart& part) const;
    void find_publics();
    void records(std::size_t i, DebugPart::Kind wanted, Kind kind);
    void module(std::uint16_t number, std::uint16_t library, const std::vector<Stretch>& code, std::string_view name);
    void name(std::string_view name, const Place& at, bool is_32, bool is_number = false);
    void publics();
    void libraries();
    void lines(std::size_t i);
    void directory();

    std::vector<std::string> libraries_;
    std::vector<std::size_t> order_;
    std::vector<Made> made_;
    std::vector<std::vector<const Symbol*>> publics_;                   // by module
    std::vector<Entry> entries_;
};

// Whether these records count: what they speak of is in the program.
bool is_in_program(const Program& program, std::size_t module, const DebugPart& part);
// The records with the places in them filled in; `place` says where a module's segment and an offset in it are, `own` what a number of its own is.
Bytes finished_records(const Program& program, std::size_t module, const DebugPart& part, const std::function<std::uint32_t(DebugPart::Place::What, std::size_t module, std::size_t segment, std::uint32_t offset)>& place,
                       const std::function<std::uint32_t(DebugPart::Place::What, std::uint32_t)>& own);

}  // namespace cb::build::linking

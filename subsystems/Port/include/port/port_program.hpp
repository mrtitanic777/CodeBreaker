// port/port_program.hpp -- a whole program on its way from the C of 1982-1990 to a compiler of today: every pass of the
// port, joined in the order they need, and what they learn kept from one round to the next.
//
//     PortedProgram program({.files = tree.c, .profile = profile, .bss = read_bss(folder), .ds = read_symbols(folder)});
//     Files texts = program.write();              // every file as the rules have it now, the made ones (port.h, proto.h, data.c) too
//     while (program.mend(texts, check(texts)))   // what the compiler said of them, mended: rules for the next writing
//         texts = program.write();
//
// The sources are never changed twice in place: `write` makes the texts again each time from the program's files and the rules
// (declarations retyped, lines mended, names renamed) the rounds have left, so a rule made late holds for every file.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/cache.hpp"
#include "port/bss.hpp"
#include "port/c_source.hpp"
#include "port/headers.hpp"
#include "port/mend.hpp"
#include "port/old_c_data.hpp"
#include "port/original_program.hpp"
#include "port/program_prep.hpp"
#include "port/rewrite.hpp"
#include "port/sanitize.hpp"
#include "port/tool_asm.hpp"
#include "port/tool_compilers.hpp"
#include "port/views.hpp"

namespace cb::port::pre_ansi {

class PortedProgram {
public:
    struct Input {
        Files files;                                   // the program's C, by name
        Profile profile;                               // the old runtime's ways
        OrderedMap<std::string, std::string> members;  // {"struct.member": type}: corrections given by a person
        BssSizes bss;                                  // the variables the old build defined without a value: their bytes
        OrderedMap<std::string, std::uint64_t> ds;     // the variables' places in the old data segment
    };
    explicit PortedProgram(Input input);
    PortedProgram(const PortedProgram&) = delete;
    PortedProgram& operator=(const PortedProgram&) = delete;

    // Every file of the port as the rules have it now, the made headers and data files among them.
    Files write();
    // The rules from what a compiler said of `texts` (the last writing); whether any was made.
    bool mend(Files& texts, const std::vector<tool::Diagnostic>& said);
    // The rules from what AddressSanitizer printed of the program's runs (the last writing's).
    std::vector<sanitize::Mended> mend_faults(const std::vector<sanitize::Report>& reports);

    // The 8086's 16-bit arithmetic where today's C has another answer, as casts (clang reads the files in `out`); the casts added.
    std::size_t keep_arithmetic(base::cache::Cache& cache, const std::optional<std::filesystem::path>& clang, const std::filesystem::path& out);
    // The records the program takes as bytes in their old layout, their pointers two-byte handles; the lines changed. The next
    // writing is checked against them: `lost_old_layout` is what did not reach it.
    std::size_t keep_old_layouts(base::cache::Cache& cache, const std::filesystem::path& clang, const std::filesystem::path& out);
    std::size_t lost_old_layout(const Files& texts);

    // The program's own assembly, ported by tool::port_assembler_modules, taken in: its data, its names, its routines.
    void take_assembly(tool::AsmSink sink, std::map<std::string, std::string> prototypes);
    tool::AsmSink assembly_sink() const;                // to begin from: the names and rules there are now

    const Files& original_files() const { return state_.originals; }
    const OrderedMap<std::string, std::string>& left_out() const { return prepared_.left_out; }
    const Notes& notes() const { return notes_; }       // why -> places, as the last writing left them
    bool int16() const { return prepared_.int16; }

private:
    ViewContext views();
    FinishRules finish_rules() const;
    void run_first_passes();
    std::vector<std::string> note_functions();          // every function defined, into fns_; their names
    void name_what_callers_know();
    std::set<std::string, std::less<>> known_names() const;
    std::map<std::string, std::string> first_texts(Files& out);   // includes, old declarations, headers; {tag: its header}
    void rewrite_texts(Files& out);
    void give_to_mending(MendState& state) const;
    void take_from_mending(MendState& state);
    std::size_t take_lines(const Files& before, const std::map<std::string, std::string>& after, bool remember);

    Profile profile_;
    PreparedProgram prepared_;
    OriginalProgram original_;
    ProgramState state_;                                // the files, aliases, declaration rules, places
    BssPlan bss_;
    BssSizes bss_sizes_;
    OrderedMap<std::string, Fn> fns_;
    ParamTypes param_types_;
    ViewCaches view_caches_;
    std::vector<std::string> view_wide_, view_puns_refused_;
    std::map<std::string, std::set<std::string>> need_headers_;
    AllocatorSizes pools_;                              // the program's allocators given a structure's whole old size
    Notes notes_, mended_;                              // this writing's; the rounds'
    MendState mending_;                                 // what the mending alone keeps (retyped, function pointers ...)
    LineFixes line_fixes_;
    std::map<std::string, std::map<std::size_t, LineOrigin>> line_origin_;
    std::vector<NullRead> null_reads_;
    std::map<std::string, std::uint64_t> array_sizes_, grown_;
    std::vector<std::pair<std::string, std::string>> data_, asm_data_;
    std::map<std::string, std::string> asm_protos_;
    OrderedMap<std::string, std::uint64_t> asm_sizes_;
    std::set<std::pair<std::string, std::string>> old_layout_lines_;   // (file, line) keep_old_layouts wrote
    Files out_;                                         // the last writing
    bool first_passes_done_ = false;
    std::optional<std::size_t> merged_at_;              // how many tables' reaches merge_tables has seen
};

}  // namespace cb::port::pre_ansi

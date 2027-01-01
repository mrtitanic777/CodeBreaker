// WinCompiler's own assembler, of the language of Microsoft's MASM 6: a source is read again and again, until no name moves any more; what the last
// time made is the object file (OMF). The instructions' bytes come from kernel/Core.Assembler's encoder (instructions.cpp).
//
//     reader.cpp        the lines: files, macros, loops, conditions, texts
//     expressions.cpp   what an operand or a number says (values.hpp)
//     directives.cpp    segments, names, the processor, options
//     data.cpp          data, structures, records, types
//     procedures.cpp    PROC, LOCAL, INVOKE, .IF and the like, written out as plain lines
//     instructions.cpp  instructions and jumps
//     object_file.cpp   the object file
//     object_coff.cpp   ... for Windows NT's linkers (/coff)
//     listing.cpp       the listing (/Fl)
//     listing_names.cpp what it is told, and its table of names
//     run.cpp           the command line
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "build/masm/debug_records.hpp"
#include "build/masm/listing.hpp"
#include "build/masm/program.hpp"
#include "build/masm/values.hpp"
#include "build/masm/words.hpp"

namespace cb::build::own_masm {

struct Settings {
    enum class Case : std::uint8_t { Capitals, KeepOutside, Keep };     // /Cu, /Cx, /Cp
    std::string source_name;
    std::vector<std::pair<std::string, std::string>> definitions;       // /D
    std::vector<std::string> include_folders;
    Case letters = Case::KeepOutside;
    unsigned packing = 1;                   // /Zp
    int warning_level = 1;
    Convention language = Convention::None;  // /Gc, /Gd, /Gz
    bool are_letters_said = false;          // /Cu, /Cx or /Cp was given: OPTION M510 leaves it then
    bool is_510 = false;                    // /Zm
    bool is_scoped = true;                  // a label with one colon is known only within its procedure
    bool has_lines = false, has_types = false;     // /Zd, /Zi
    bool makes_all_public = false;          // /Zf
    bool is_emulated = false;               // /FPi
    bool is_coff = false;                   // /coff
    ListingSettings listing;
    bool is_for_builds = false;             // our builds' way: a procedure is public only when it is said, and so on
};

struct Message {
    std::string file;
    std::uint32_t line = 0;
    int number = 0;                         // as MASM's: 2008 is A2008; from 4000 on it is a warning
    std::string text;
    bool is_error() const { return number < 4000; }
};

class InstructionEncoder;

// The words of a statement with the place reached.
struct Cursor {
    std::vector<Word> words;
    std::size_t at = 0;

    const Word& peek(std::size_t ahead = 0) const { return words[std::min(at + ahead, words.size() - 1)]; }
    const Word& take() { return at + 1 < words.size() ? words[at++] : words.back(); }
    bool is_end() const { return peek().kind == Word::Kind::End; }
    bool is_mark(std::string_view mark, std::size_t ahead = 0) const { return peek(ahead).kind == Word::Kind::Mark && peek(ahead).text == mark; }
    bool is_name(std::string_view small, std::size_t ahead = 0) const { return peek(ahead).kind == Word::Kind::Name && peek(ahead).small == small; }
    bool take_mark(std::string_view mark) { return is_mark(mark) && (++at, true); }
    bool take_name(std::string_view small) { return is_name(small) && (++at, true); }
};

class Assembler {
public:
    using FileReader = std::function<std::optional<std::string>(const std::string& name)>;

    Assembler(Settings settings, FileReader read_file);
    ~Assembler();
    Assembler(const Assembler&) = delete;
    Assembler& operator=(const Assembler&) = delete;

    // False: there are errors among the messages.
    bool assemble(const std::string& text);

    const std::vector<Message>& messages() const { return messages_; }
    const std::string& output() const { return output_; }       // of ECHO
    // The object file of what was assembled. `module_name` is its first record; `sources` adds the files' names and times.
    struct SourceFile {
        std::string name;
        std::uint32_t time = 0;             // as DOS writes it, the date in the upper half
    };
    std::vector<std::uint8_t> object_file(const std::string& module_name, std::span<const SourceFile> sources) const;
    std::vector<std::uint8_t> coff_file(const std::string& module_name, const std::string& object_name) const;          // (object_coff.cpp)
    void add_debug_segments(const std::string& object_name);        // /Zi in OMF, before object_file
    // The listing of what was assembled; `text_of` writes a message out.
    std::string listing(const Listing::Heading& heading, const std::function<std::string(const Message&)>& text_of);
    const std::vector<std::string>& included() const { return included_; }

private:
    friend class InstructionEncoder;

    // ---- The lines (reader.cpp)
    struct Source {
        const std::vector<std::string>* lines = nullptr;
        std::size_t next = 0;
        const std::string* file = nullptr;  // null: those of the source that called it
        std::uint32_t line = 0;             // of the statement worked on
        Source* caller = nullptr;
        bool is_macro = false, is_left = false;
        std::string result;                 // of a macro that gives a text
        bool has_result = false;
    };
    struct Condition {
        bool is_active, was_true, is_outer_active, had_else = false;
    };
    void one_pass(const std::vector<std::string>& lines);
    void play(Source& source);
    void play_lines(const std::vector<std::string>& lines);     // of a loop, or written out here
    void statement(std::string_view line);
    void active_statement(std::string line, int depth);
    bool condition_statement(std::string_view line);
    bool is_active() const { return conditions_.empty() || conditions_.back().is_active; }
    bool text_statement(std::string_view line);
    void loop_statement(std::string_view line);
    std::vector<std::string> take_body();
    void define_macro(const std::string& name, std::string_view parameters);
    std::string call_macro(const Symbol& macro, std::string_view arguments);
    std::vector<std::string> arguments_of(std::string_view text, std::size_t limit, bool are_blanks_ends);
    std::string filled_in(const std::string& line, const std::vector<std::pair<std::string, std::string>>& values) const;
    // Texts and macros that give one, put in place of their names.
    std::string expanded(std::string_view line, bool in_quotes = false, int depth = 0);
    std::optional<std::string> known_text(std::string_view name);
    std::optional<std::string> function_text(const std::string& small, std::string_view name, std::string_view arguments, bool& is_known);
    std::vector<std::string> text_items(std::string_view list);
    std::string text_item(std::string_view item);
    void include_file(std::string_view name);

    // ---- Numbers and operands (expressions.cpp)
    Value expression(Cursor& c, int level = 0);
    Value operand(Cursor& c);
    Value primary(Cursor& c);
    Value named(const Word& w, Cursor& c);
    Value operator_value(const std::string& name, Cursor& c);
    Value field_of(Value left, Cursor& c);
    Value combined(const std::string& how, Value a, Value b);
    Value joined(const std::string& how, Value a, Value b);
    Value sum(Value a, const Value& b) const;
    Value with_segment(const Value& frame, Value v);
    std::int64_t number(Cursor& c);
    std::int64_t number_in(std::string_view text);
    const Type* type_named(std::string_view name, bool late_too = false) const;    // ... one that this pass has not come to yet, too
    const Type* take_type(Cursor& c);                   // null: none stands here
    const Type* pointer_to(const Type* target, Distance distance);
    void add_register(Value& v, int reg, int scale, bool has_scale) const;

    // ---- Names
    std::string key(std::string_view name) const;
    Symbol* find(std::string_view name);                // in the procedure, then outside; null when there is none
    Symbol* find_defined(std::string_view name);        // ... and it was defined in this pass
    Symbol& symbol(std::string_view name, bool is_local = false);
    void refuse_known(std::string_view name) const;     // a local name that the file has for something else
    void spell(Symbol& s, std::string_view name, Symbol::Spelling by);
    void change_letters(Settings::Case to);
    bool is_same(std::string_view a, std::string_view b) const { return letters_ == Settings::Case::Keep ? a == b : same_name(a, b); }
    void define_label(std::string_view name, const Type* type, std::uint32_t count, bool is_local);
    void define_number(std::string_view name, std::int64_t value, bool is_changeable);
    void define_value(const std::string& name, const Value& v, bool is_changeable);     // a number, or another name of a place
    void define_text(std::string_view name, std::string text);
    void use_external(Symbol& s);
    std::string written_name(const Symbol& s) const;    // as the linker sees it
    // A segment's or a group's: in capitals unless names are kept as they are.
    std::string shown(const std::string& name) const { return letters_ == Settings::Case::Keep ? name : in_capitals(name); }

    // ---- Directives (directives.cpp)
    bool directive(const std::string& line, Cursor& c);
    bool named_directive(const std::string& line, Cursor& c);
    void segment_statement(const std::string& name, Cursor& c);
    void open_segment(Segment& s);
    void close_segment();
    Segment& segment_named(const std::string& name);
    Group& group_named(const std::string& name);
    void simple_segment(std::string_view directive, Cursor& c);
    void model(Cursor& c);
    void processor(std::string_view name);
    void assume(Cursor& c);
    void option(Cursor& c, const std::string& line);
    void externals(Cursor& c, std::string_view directive);
    void publics(Cursor& c);
    void align(std::uint32_t to);
    void origin(Cursor& c);
    // More than a segment of 16 bits holds. (In our builds it may have more, with places of 32 bits in the object, as wasm's have; 16 MB are the most.)
    bool is_beyond(const Segment& s, std::size_t end) const { return !s.is_32 && end > (settings_.is_for_builds ? 0x1000000u : 0x10000u); }
    void libraries_seen(std::string_view name);
    const Type* data_type(std::string_view name) const;
    bool takes_language(Cursor& c, Convention& to) const;
    bool takes_distance(Cursor& c, Distance& to) const;
    Distance usual_distance() const;
    bool is_wide() const;                               // the segment worked on, or the processor when there is none
    bool is_usually_wide() const;                       // a segment that does not say its width
    bool is_number_wide_in(int reg) const;              // the address of a place that is a number alone, behind this segment register

    // ---- Data (data.cpp)
    struct Item {                           // one value, or a repetition of several
        std::uint32_t count = 1;
        std::vector<Item> repeated;
        std::string text;                   // of a value; empty: `?`
        bool is_repetition = false;
    };
    std::vector<Item> items_of(std::string_view list) const;
    std::uint32_t put_items(const Type& type, const std::vector<Item>& items);      // how many of the type
    void put_item(const Type& type, std::string_view text);
    void put_structure(const Type& type, std::string_view inside);
    void put_field(const Field& f, std::string_view given);      // (nothing given: its first value)
    void put_value(const Value& v, std::uint32_t size);
    void put_number(std::int64_t value, std::uint32_t size);
    void put_real(std::string_view text, bool is_negative, std::uint32_t size);
    void put_bytes(std::span<const std::uint8_t> bytes, bool is_number = false);
    void put_nothing(std::uint32_t size);
    void fill_up_to(std::uint32_t at);
    void data(const std::string& label, const Type& type, std::string_view list, bool is_new_label);
    void structure_statement(const std::string& name, bool is_union, Cursor& c);
    bool in_structure(const std::string& line, Cursor& c);
    void add_field(const std::string& name, const Type& type, std::string_view list, bool is_whole_structure = false);
    void end_structure();
    void record_statement(const std::string& name, std::string_view list);
    std::uint32_t length_of(const Type& type, const std::vector<Item>& items) const;

    static constexpr std::uint32_t kLongestPiece = 1012;
    static constexpr std::size_t kMostBytes = 0x10000000;        // of a segment: 256 MB, more than anything real

    // ---- Procedures (procedures.cpp)
    struct Local {
        std::string name;
        const Type* type = nullptr;
        std::uint32_t count = 1;
    };
    struct Procedure {
        std::string name, key;
        Distance distance = Distance::Near16;
        Convention convention = Convention::None;
        std::vector<std::string> saved;
        std::vector<Prototype::Parameter> parameters;
        std::uint32_t parameter_bytes = 0, local_bytes = 0;
        bool is_begun = true;               // its first instructions are written
        bool has_frame = false, loads_ds = false, wants_frame = false;
        std::uint32_t line = 0;             // of PROC
        const std::string* file = nullptr;
        bool has_inner = false;             // another one stood in it
        bool has_code = false;              // an instruction or a label did: no LOCAL may follow
        // Nothing but its name: only such a one may stand in another, and have others in it.
        bool is_plain() const { return parameters.empty() && saved.empty() && local_bytes == 0 && !loads_ds && !wants_frame; }
    };
    struct Block {                          // .IF, .WHILE, .REPEAT
        enum class Kind : std::uint8_t { If, While, Repeat } kind;
        int number;
        bool had_else = false;
        int branches = 0;
        bool has_end = false;               // something jumps behind it
        std::string condition{};
    };
    void procedure_statement(const std::string& name, Cursor& c);
    void end_procedure(const std::string& name);
    void leave_procedures();                            // all that are open
    void prototype_statement(const std::string& name, Cursor& c);
    Prototype read_prototype(Cursor& c, bool has_names, Symbol* of);
    void local_statement(Cursor& c);
    void begin_procedure();
    void code_begins();                                 // an instruction or a label comes: what PROC asks for stands before it
    bool return_statement(const std::string& small, Cursor& c);
    void invoke(std::string_view rest);
    bool block_statement(const std::string& small, std::string_view rest);
    void jump_if(std::string_view condition, bool when, const std::string& target);
    void write(const std::string& line);
    void write_of_frame(const std::string& line);
    std::string new_label() { return "@@C" + std::to_string(++labels_); }

    // ---- Instructions (instructions.cpp)
    bool instruction(const std::string& line, Cursor& c);
    bool jump_to_name(const std::string& name, const Value& to);
    int override_of(const Value& v);                    // the segment register to be written before it; 0: none
    void refer(const Value& v, std::uint32_t at, Fixup::Kind kind, bool is_relative);
    void mark_for_emulator(std::string_view name, std::uint32_t from);
    Fixup fixup_of(const Value& v, std::uint32_t at, Fixup::Kind kind, bool is_relative);

    // ---- The listing (listing_names.cpp)
    class Listed {                          // a line that is worked on
    public:
        Listed(Assembler& of, std::string text, bool is_written = false);
        ~Listed();
        Listed(const Listed&) = delete;
        Listed& operator=(const Listed&) = delete;
    private:
        Listing* listing_;
        Listing::Entry* before_ = nullptr;
    };
    Listing::Origin origin_now(bool is_written) const;
    void list_place();                      // where the line stands
    void list_value(std::string_view name, bool is_worth_showing);
    void list_reference(const Fixup& f);
    void list_field(const Field& f);
    void list_nothing(std::uint32_t size);
    void listing_directive(std::string_view name, std::string_view rest);
    std::vector<std::string> listed_names();
    bool are_places_wide() const { return segment_ != nullptr ? segment_->is_32 : model_ == Model::Flat; }
    Listing* told() { return listing_ ? &*listing_ : nullptr; }

    void warn(int number, const std::string& about = {});
    void report(const Fault& f);
    Segment& here();                                    // the segment worked on; a fault when there is none

    const Settings settings_;
    const FileReader read_file_;

    std::unordered_map<std::string, std::unique_ptr<Symbol>> symbols_;
    std::vector<std::pair<std::string, std::unique_ptr<Symbol>>> hidden_symbols_;       // others have their names, as case is not looked at now; with what stands before the name
    std::vector<std::unique_ptr<Segment>> segments_;
    std::vector<std::unique_ptr<Group>> groups_;
    std::map<std::string, const Type*, std::less<>> basic_types_;
    std::vector<std::unique_ptr<Type>> basics_;
    std::vector<std::unique_ptr<Type>> types_, earlier_types_;  // of this pass, and of the one before (names still speak of them)
    std::map<std::pair<const Type*, Distance>, const Type*> pointers_;
    std::vector<std::pair<Type*, std::string>> later_targets_;  // pointers to types that come further down: at the end of a pass they get this pass's
    std::map<std::string, std::vector<std::string>> files_;     // those included, as lines
    std::vector<std::string> included_;
    std::vector<Message> messages_;
    std::string output_;
    std::unique_ptr<InstructionEncoder> encoder_;
    std::optional<Listing> listing_;

    // What a pass starts anew.
    int pass_ = 0;
    bool has_moved_ = false, has_ended_ = false;
    Source* source_ = nullptr;
    std::vector<Condition> conditions_;
    char comment_until_ = 0;
    Segment* segment_ = nullptr;
    std::vector<Segment*> open_;
    std::vector<Symbol*> externals_, publics_, exports_;
    struct Assumed {
        enum class Kind : std::uint8_t { Nothing, Segment, Group, Flat, External } kind = Kind::Nothing;
        const Segment* segment = nullptr;
        const Group* group = nullptr;
        const Symbol* external = nullptr;
    };
    std::array<Assumed, 6> assumed_{};                  // ES, CS, SS, DS, FS, GS
    std::map<int, const Type*> assumed_types_;          // of registers that point to something
    int radix_ = 10;
    int cpu_ = 0;                                       // 0: 8086, 1: 80186 ... 6
    bool is_privileged_ = false, has_coprocessor_ = true;
    enum class Model : std::uint8_t { None, Tiny, Small, Compact, Medium, Large, Huge, Flat } model_ = Model::None;
    Convention language_ = Convention::None;
    bool is_stack_far_ = false, is_wide_model_ = false;
    int model_cpu_ = 0;                                 // the processor that .MODEL was read for
    int segment_count_ = 0, group_count_ = 0;
    std::vector<std::string> libraries_;                // INCLUDELIB
    std::optional<Procedure> procedure_;                // the innermost
    std::vector<Procedure> outer_procedures_;
    std::vector<Block> blocks_;
    int labels_ = 0, macro_labels_ = 0, unnamed_ = 0;
    struct OpenType {
        Type* type;
        std::string field;                              // its name in the one around it
        unsigned alignment;
        Listing::Entry* listed = nullptr;               // the line it begins in
    };
    std::vector<OpenType> open_types_;
    std::size_t jumps_ = 0;
    // What was written, in its order: that is the order of the object's records.
    struct Piece {
        const Segment* segment = nullptr;
        std::uint32_t start = 0, end = 0;
        bool is_data_place = false;                     // only says that no instructions are there
    };
    std::vector<Piece> pieces_;
    std::vector<Piece> pieces_to_write() const;         // ... in which nothing stands twice
    std::optional<Piece> open_piece_, open_data_;       // not at their end yet
    void end_piece();
    void keep_whole(std::uint32_t from, std::uint32_t end);     // a place to be filled in stands in one piece: the piece it begins in is made longer
    void end_data();
    // The procedures and the runs of instructions outside of them, in their order. (debug_records.cpp)
    std::vector<CodeRange> code_ranges_;
    bool is_run_open_ = false, is_before_first_ = false;    // ...; what stands before a procedure's first instruction is written
    void code_goes_on(std::uint32_t from);
    void end_run();
    const Source& file_source() const;
    DebugRecords debug_records(const std::string& object_name) const;
    bool in_instruction_ = false;
    std::vector<std::uint8_t> jump_sizes_;              // of each jump that may be short, in their order: they only grow
    std::optional<Value> entry_;
    bool is_dosseg_ = false, has_ljmp_ = true, is_scoped_ = true, is_510_ = false, has_dotted_names_ = false, has_old_structures_ = false, has_old_macros_ = false, has_no_prologue_ = false, has_no_epilogue_ = false;
    bool is_emulated_ = false;                          // OPTION EMULATOR
    bool offsets_of_segment_ = false, are_offsets_flat_ = false, are_procedures_private_ = false;
    std::optional<bool> usual_width_;                   // OPTION SEGMENT
    bool is_processor_wide_ = false;                    // the processor named outside of every segment has 32 bits: what segments go by
    std::set<std::string> no_keywords_;
    Settings::Case letters_ = Settings::Case::KeepOutside;
    int if_depth_ = 0;
};

}  // namespace cb::build::own_masm

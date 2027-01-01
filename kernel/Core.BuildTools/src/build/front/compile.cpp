#include "build/front/compile.hpp"

#include <ctime>
#include <exception>
#include <utility>

#include "build/front/assembly_call.hpp"
#include "build/front/code_view_packing.hpp"
#include "build/front/exe_packing.hpp"
#include "build/front/inline_expansion.hpp"
#include "build/front/unreachable.hpp"
#include "build/front/link_command.hpp"
#include "build/front/link_exports.hpp"
#include "build/front/link_words.hpp"
#include "build/front/listing.hpp"
#include "build/front/returns_twice.hpp"
#include "build/front/never_set.hpp"
#include "build/front/source_listing.hpp"
#include "build/front/uninitialized.hpp"
#include "core/sys.hpp"

namespace cb::build::front {
namespace {

class Compile {
public:
    Compile(const CommandLine& command, const Host& host) : command_(command), host_(host) {}

    Compiled run() {
        for (const std::string& s : command_.said) {
            say(s);
            if (s.starts_with("Command line error") || (s.starts_with("LINK : ") && s.find("error L") != std::string::npos)) result_.exit_code = 2;
        }
        if (result_.exit_code != 0) return std::move(result_);
        if (command_.has_nothing_to_do) return std::move(result_);
        if (command_.sources.empty() && !command_.link.is_called_itself && (command_.link.pieces.empty() || command_.only_compiles)) {
            say("Command line error D2003 : missing source filename");
            result_.exit_code = 2;
        }
        for (const CommandLine::Source& s : command_.sources) {
            if (s.is_assembly) assemble(s);
            else one(s);
        }
        if (result_.exit_code == 0 && !command_.only_compiles && command_.action == CommandLine::Action::Compile) link();
        if (result_.exit_code != 0 && command_.link.is_called_itself && !command_.target.is_16()) result_.exit_code = exit_code_of_link(result_.out);
        return std::move(result_);
    }

private:
    void say(const std::string& line) { result_.out += line + "\n"; }

    void link() {
        const auto failed = [&](const std::string& why) {
            say(why);
            result_.exit_code = 2;
        };
        if (!host_.link) return failed("LINK : fatal error LNK1000: the linker is not built into this compiler");
        std::vector<std::string> objects;
        for (const CommandLine::Piece& p : command_.link.pieces) objects.push_back(p.source ? command_.object_of(command_.sources[*p.source]) : p.path);
        const LinkPlan plan = (command_.target.is_16() ? plan_link16 : plan_link)(command_, objects, host_.library_folders, host_.read);
        for (const std::string& s : plan.warnings) say(s);
        for (const std::string& s : plan.said) failed(s);
        if (result_.exit_code != 0) return;
        const auto [exit_code, said] = host_.link(plan.directives, plan.files);
        const std::string words = in_words_of_link(said, {.program = plan.program, .library = plan.import_library, .exports = plan.used_exports, .order = plan.order_file, .is_one_segment = plan.is_one_segment, .is_for_windows = plan.is_for_windows, .has_stack_size = plan.has_stack_size}, command_.target.is_16());
        // (LINK makes nothing without a library that an object asks for)
        const bool has_failed = exit_code != 0 || words.starts_with("LINK : error LNK1104") || words.find("LINK : fatal error L4") != std::string::npos;
        if (has_failed) result_.exit_code = 2;
        if (has_failed || plan.import_list.empty()) result_.out += words;
        if (has_failed && exit_code == 0 && host_.remove) host_.remove(plan.program);
        if (!has_failed && plan.has_debug_information) {
            pack_debug_information(plan.program);
            // (a .com file has it beside itself)
            if (plan.is_one_segment) pack_debug_information(std::filesystem::path(plan.program).replace_extension(".dbg").string());
        }
        if (!has_failed && plan.is_packed && !pack(plan)) {
            if (host_.remove) host_.remove(plan.program);
            failed("LINK : fatal error L4050: file not suitable for /EXEPACK; relink without");
        }
        if (plan.is_one_segment && said.find("Warning 1019") != std::string::npos) failed("LINK : fatal error L1127: far segment references not allowed with /TINY");
        if (plan.import_list.empty()) return;
        const std::string list = host_.read(plan.import_list).value_or("");
        if (host_.remove) host_.remove(plan.import_list);
        if (has_failed) return;
        write_exports(plan, list);
        result_.out += words;
    }

    // What others need to use a DLL, and the .exp file, for a link that is to make it again.
    void write_exports(const LinkPlan& plan, std::string_view list) {
        DllExports dll = plan.exports;
        dll.all = listed_exports(list);
        if (dll.all.empty() && !plan.has_definitions) return;
        constexpr int kSecond = 1000;       // (Visual C++ 4.0)
        say("   Creating library " + plan.import_library + " and object " + plan.exports_file + " ...");
        write(plan.import_library, command_.target.version < kSecond ? import_library_of(dll, plan.has_debug_information) : import_library_of_4(dll));
        write(plan.exports_file, exports_object_of(dll));
        if (!plan.differs.empty()) say(plan.differs);
    }

    void pack_debug_information(const std::string& program) {
        const auto text = host_.read(program);
        if (!text) return;
        std::vector<std::uint8_t> bytes(text->begin(), text->end());
        const std::string why = pack_code_view(bytes);
        if (why.empty()) write(program, bytes);
        else say("LINK : warning: " + program + " : debug information not packed: " + why);
    }

    // /EXEPACK
    bool pack(const LinkPlan& plan) {
        const auto text = host_.read(plan.program);
        if (!text || plan.is_one_segment) return false;
        std::vector<std::uint8_t> bytes(text->begin(), text->end());
        if (pack_program(bytes) != Packing::Done) return false;
        write(plan.program, bytes);
        return true;
    }

    void assemble(const CommandLine::Source& source) {
        const auto done = host_.assemble ? host_.assemble(masm_arguments(command_, source, host_.standard_folders)) : std::nullopt;
        if (!done) say("Command line error D2027 : cannot execute 'masm.exe'");
        else result_.out += done->second;
        if (!done || done->first != 0) result_.exit_code = 2;
    }

    void one(const CommandLine::Source& source) {
        say(source.path);
        const auto text = host_.read(source.path);
        if (!text) {
            say(source.path + " : fatal error C1083: Cannot open source file: '" + source.path + "': No such file or directory");
            result_.exit_code = 2;
            return;
        }
        Target target = command_.target;
        target.language = source.language;
        Unit unit(target);
        unit.diagnostics.set_warning_level(command_.warning_level);
        unit.diagnostics.set_warnings_are_errors(command_.warnings_are_errors);
        made_.reset();
        notes_ = {};
        try {
            read_and_make(unit, source, *text);
        } catch (const FatalError&) {
            // (it is among what was said)
        } catch (const std::exception& e) {
            say(source.path + " : fatal error C1001: internal compiler error: " + e.what());
            result_.exit_code = 2;
        }
        // (/E writes the pragmas of messages and says none)
        const bool is_compiled = command_.action != CommandLine::Action::Preprocess && command_.action != CommandLine::Action::PreprocessToFile;
        for (const Diagnostic& d : unit.diagnostics.all())
            if (is_compiled || d.severity != Severity::Message) say(unit.diagnostics.text_of(d));
        if (unit.diagnostics.errors() != 0) result_.exit_code = 2;
        if (is_listed() && command_.assembly.listing) list_source(unit, source, *text);
    }

    // ---- listings
    bool is_listed() const { return command_.action == CommandLine::Action::Compile; }
    void write_text(const std::string& path, const std::string& text) {
        std::vector<std::uint8_t> bytes;
        bytes.reserve(text.size());
        for (const char c : text) {
            if (c == '\n') bytes.push_back('\r');
            bytes.push_back(static_cast<std::uint8_t>(c));
        }
        write(path, bytes);
    }
    void list_code(const Unit& unit, const CommandLine::Source& source) {
        const bool is_32 = !unit.target.is_16();
        const ListedModule module(*made_, notes_, is_32);
        const ListingText text{source.path, command_.code_listing->form, unit.target.processor, made_->libraries, host_.read};
        write_text(command_.code_listing_of(source), is_32 ? listing_of_32(module, text) : listing_of_16(module, text));
    }
    void list_source(const Unit& unit, const CommandLine::Source& source, const std::string& text) {
        SourceListing l;
        l.text = text;
        for (const Diagnostic& d : unit.diagnostics.all()) l.said.push_back({unit.files.name(d.at.file) == source.path ? d.at.line : 0, unit.diagnostics.text_of(d)});
        l.errors = unit.diagnostics.errors();
        const std::time_t now = std::time(nullptr);
        l.when = sys::local_tm(now);
        l.object = made_ ? &*made_ : nullptr;
        l.notes = &notes_;
        write_text(command_.source_listing_of(source), source_listing(l));
    }

    void read_and_make(Unit& unit, const CommandLine::Source& source, const std::string& text) {
        std::vector<std::string> folders = command_.include_folders;
        if (!command_.no_standard_folders) folders.insert(folders.end(), host_.standard_folders.begin(), host_.standard_folders.end());
        Preprocessor preprocessor(unit, host_.read, std::move(folders));
        preprocessor.ask_for_times(host_.changed);
        if (command_.no_predefined) preprocessor.undefine_predefined();
        for (const std::string& d : command_.definitions) {
            if (d.starts_with('!')) preprocessor.undefine(d.substr(1));
            else preprocessor.define(d);
        }
        std::string all;
        for (const std::string& f : command_.forced_includes) all += "#include \"" + f + "\"\n";
        if (!all.empty()) all += "#line 1\n";
        all += text;
        TokenList tokens = preprocessor.run(all, source.path);
        using Action = CommandLine::Action;
        if (command_.action == Action::Preprocess) {
            result_.out += text_of(unit, tokens, command_.with_lines);
            return;
        }
        if (command_.action == Action::PreprocessToFile) {
            const std::string made = text_of(unit, tokens, command_.with_lines);
            std::string to = command_.preprocessed;
            if (to.empty()) {
                to = command_.object_of(source);
                to.replace(to.size() - 4, 4, ".i");
            }
            write(to, {made.begin(), made.end()});
            return;
        }
        std::unique_ptr<CppParts> cpp;
        if (source.language == Language::Cpp) {
            if (!host_.cpp) unit.diagnostics.fatal({}, 1001, "C++ is not built into this compiler");
            cpp = host_.cpp(unit, source.path);
        }
        Parser(unit, std::move(tokens), cpp.get()).parse_unit();
        if (command_.names_never_set) {
            if (unit.diagnostics.errors() == 0)
                for (const std::string& name : never_set(unit)) say(source.path + " : never set: " + name);
            return;
        }
        if (unit.diagnostics.errors() != 0) return;
        // What BSCMAKE leaves behind when it has read one: a makefile that asks for the file finds it, and there is nothing in it.
        if (command_.browser_file) write(command_.browser_file_of(source), {});
        if (command_.action == Action::CheckOnly) return;
        warn_of_uninitialized(unit);
        expand_inline(unit);
        leave_out_unreachable(unit);
        mark_what_returns_twice(unit);
        const Generators& generators = unit.target.is_16() ? host_.generators_16 : host_.generators_32;
        if (!generators.optimizing && !generators.whole) unit.diagnostics.fatal({}, 1001, "code for this processor is not built into this compiler");
        ModuleOptions options = command_.module;
        options.source = source.path;
        options.line_numbers = command_.line_numbers;
        options.symbols = command_.symbols;
        options.object = command_.object_of(source);
        if (command_.code_listing || command_.assembly.listing) options.notes = &notes_;
        made_ = make_module(unit, options, generators);
        if (unit.diagnostics.errors() != 0) return;
        const ObjectFile& made = *made_;
        write(command_.object_of(source), unit.target.is_16() || unit.target.in_omf ? made.as_omf() : made.as_coff());
        if (command_.code_listing) list_code(unit, source);
    }

    void write(const std::string& path, const std::vector<std::uint8_t>& bytes) {
        if (host_.write(path, bytes)) return;
        say(path + " : fatal error C1083: Cannot open compiler generated file: '" + path + "'");
        result_.exit_code = 2;
    }

    const CommandLine& command_;
    const Host& host_;
    Compiled result_;
    std::optional<ObjectFile> made_;    // of the source that is compiled now
    ListingNotes notes_;                // ... for its listings
};

}  // namespace

Compiled compile(const CommandLine& command, const Host& host) { return Compile(command, host).run(); }

}  // namespace cb::build::front

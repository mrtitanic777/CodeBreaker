// What cl hands the linker of 16-bit programs: DOS's (.exe, .com) and those and the libraries of Windows.
#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <iterator>
#include <optional>
#include <set>
#include <system_error>
#include <utility>

#include "build/front/link_command.hpp"
#include "build/switch_word.hpp"

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;

// What an object file (OMF) tells about the program: walked record by record, a library too.
struct ObjectFacts {
    std::vector<std::string> libraries;     // that it asks for
    bool has_text = false;                  // something in _TEXT
    bool has_exports = false, has_imports = false;      // (what a DLL has): a program for Windows
};
ObjectFacts facts_of(std::string_view object) {
    ObjectFacts out;
    std::vector<std::string> names(1);
    std::size_t at = 0;
    const auto byte = [&](std::size_t i) -> unsigned { return i < object.size() ? static_cast<unsigned char>(object[i]) : 0; };
    const auto word = [&](std::size_t i) { return byte(i) | byte(i + 1) << 8; };
    std::size_t page = 1;
    if (byte(0) == 0xF0) {
        page = at = word(1) + 3;
    }
    while (at + 4 <= object.size()) {
        const unsigned kind = byte(at);
        const std::size_t length = word(at + 1), body = at + 3, end = body + length - 1;
        if (kind < 0x80 || length == 0 || end >= object.size() || kind == 0xF1) break;
        if (kind == 0x88 && byte(body + 1) == 0x9F) {
            out.libraries.emplace_back(object.substr(body + 2, end - body - 2));
        } else if (kind == 0x88 && byte(body + 1) == 0xA0) {
            out.has_imports |= byte(body + 2) == 1;
            out.has_exports |= byte(body + 2) == 2;
        } else if (kind == 0x96) {
            for (std::size_t i = body; i < end; i += byte(i) + 1) names.emplace_back(object.substr(i + 1, byte(i)));
        } else if (kind == 0x98) {
            std::size_t i = body + 1;
            if (byte(body) >> 5 == 0) i += 3;
            const bool is_empty = word(i) == 0 && (byte(body) & 2) == 0;
            i += 2;
            const std::size_t name = (byte(i) & 0x80) != 0 ? (byte(i) & 0x7F) << 8 | byte(i + 1) : byte(i);
            if (!is_empty && name < names.size() && names[name] == "_TEXT") out.has_text = true;
        }
        at = end + 1;
        if ((kind & 0xFE) == 0x8A) {
            if (page == 1) break;
            at = (at + page - 1) / page * page;
            names.resize(1);
        }
    }
    return out;
}

void put_record(Bytes& to, std::uint8_t kind, std::string_view body) {
    const std::size_t start = to.size(), length = body.size() + 1;
    to.insert(to.end(), {kind, static_cast<std::uint8_t>(length), static_cast<std::uint8_t>(length >> 8)});
    to.insert(to.end(), body.begin(), body.end());
    unsigned sum = 0;
    for (std::size_t i = start; i < to.size(); ++i) sum += to[i];
    to.push_back(static_cast<std::uint8_t>(0u - sum));
}
// 16 zeros in _TEXT, which LINK puts before a program's code: no function is at the offset 0, which is a null pointer.
Bytes zeros_before_code() {
    using namespace std::string_view_literals;
    Bytes out;
    put_record(out, 0x80, "\1 "sv);                      // (a blank for a name: a debugger is not told of it)
    put_record(out, 0x96, "\0\5_TEXT\4CODE"sv);
    put_record(out, 0x98, "\x48\x10\0\2\3\1"sv);        // (of whole words, public)
    put_record(out, 0xA0, std::string("\1\0\0", 3) + std::string(16, '\0'));
    put_record(out, 0x8A, "\0"sv);
    return out;
}

// 100, 0x100, 0100
std::optional<std::uint32_t> number_of(std::string_view s) {
    int base = 10;
    if (s.starts_with("0x") || s.starts_with("0X")) {
        base = 16;
        s.remove_prefix(2);
    } else if (s.size() > 1 && s[0] == '0') {
        base = 8;
    }
    std::uint32_t v = 0;
    const auto [end, fault] = std::from_chars(s.data(), s.data() + s.size(), v, base);
    if (s.empty() || fault != std::errc() || end != s.data() + s.size()) return std::nullopt;
    return v;
}
std::string in_marks(std::string_view name) { return "'" + std::string(name) + "'"; }
std::string upper_case(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return out;
}
std::string without_ending(std::string_view path) { return std::string(path.substr(0, path.size() - extension(path).size())); }

class Planning16 {
public:
    Planning16(const CommandLine& command, const ReadFile& read) : command_(command), read_(read) {}

    LinkPlan run(const std::vector<std::string>& objects, const std::vector<std::string>& folders) {
        const CommandLine::Link& link = command_.link;
        objects_ = objects;
        libraries_ = link.libraries;
        stack_ = link.stack;
        map_ = link.map;
        is_exact_ = !link.is_called_itself;     // (cl gives it /NOIGNORECASE)
        out_.has_debug_information = command_.symbols || command_.line_numbers;      // (and /CODEVIEW)
        for (const std::string& a : link.arguments) argument(a);
        definitions_ = !link.definitions.empty() ? link.definitions : definitions_;
        std::ranges::copy(link.system_libraries, std::back_inserter(libraries_));
        if (!link.without_library.empty()) without_.insert(library_name(link.without_library));

        bool is_windows = !link.system_libraries.empty() || !definitions_.empty();
        std::vector<std::string> asked_for;
        std::optional<std::size_t> first_code;
        for (std::size_t i = 0; i < objects_.size(); ++i) {
            if (extension(objects_[i]).empty()) objects_[i] += ".obj";
            if (lower_case(extension(objects_[i])) == ".lib") objects_[i] = place_of(objects_[i], folders);
            const auto bytes = read_(objects_[i]);
            if (!bytes) {
                error(1093, objects_[i] + " : object file not found");
                continue;
            }
            // (OMF, a library of it, or what a compiler of 32 bits made: anything else is not for the linker)
            if (bytes->empty() || (*bytes)[0] == '\0' || std::string_view("\x80\xF0\x4C").find((*bytes)[0]) == std::string_view::npos) {
                out_.said.push_back(objects_[i] + " : fatal error L1101: invalid object module");
                continue;
            }
            const ObjectFacts facts = facts_of(*bytes);
            is_windows |= facts.has_exports || facts.has_imports;
            if (facts.has_text && !first_code) first_code = i;
            std::ranges::copy(facts.libraries, std::back_inserter(asked_for));
        }
        if (objects_.empty()) error(1093, "no object file");
        for (std::string& l : libraries_) {
            if (extension(l).empty()) l += ".lib";
            const auto bytes = find(l, folders);
            if (!bytes) error(4051, l + " : cannot find library");
            is_windows |= bytes && facts_of(*bytes).has_imports;        // (a function in it that is exported is perhaps not even used)
        }
        for (const std::string& l : asked_for) {
            const std::string name = library_name(l);
            if (without_all_ || without_.contains(name)) continue;
            const auto is_it = [&](const std::string& other) { return library_name(other) == name; };
            if (std::ranges::none_of(libraries_, is_it)) libraries_.push_back(extension(l).empty() ? l + ".lib" : l);
        }
        if (!definitions_.empty()) read_definitions(folders);
        is_windows |= is_library_;
        const bool is_tiny = is_tiny_ || (command_.target.model == Model::Tiny && !is_windows);
        name_program(is_tiny);
        out_.is_one_segment = is_tiny;
        out_.is_for_windows = is_windows;
        out_.has_stack_size = stack_ != 0;
        if (is_windows && std::exchange(out_.is_packed, false)) warning(4056, "/EXEPACK valid only for real-mode MS-DOS programs; ignored");

        std::vector<std::string> d;
        d.push_back(std::string("option quiet, nodefaultlibs, noredefsok, likelink") + (packs_functions_ ? ", unusedcomdats" : "") + (is_exact_ ? ", caseexact" : ", nocaseexact") + (translates_ || is_tiny ? "" : ", nofarcalls"));
        d.push_back(!is_windows ? is_tiny ? "format dos com" : "format dos" : is_library_ ? "format windows dll" + starts_ : "format windows");
        d.push_back("name " + in_marks(out_.program));
        if (is_windows) {
            d.push_back("disable 3, 10");              // (a stack is made without a segment of its own; SEGMENTS may name some that are not there)
            d.push_back("option version=3.10, protmode, upperexports, selectorfixups");
            if (is_library_) d.push_back("option noapptype");
            d.push_back("option alignment=" + std::to_string(alignment_));
            if (stack_ == 0 && !is_library_) stack_ = kStack;
            // (wlink gives what is said of `type data` to the code, and what is said of `type code` to the rest)
            const std::string_view shared = is_library_ && auto_data_ != "manyautodata" ? "shared" : "nonshared";
            d.push_back("segment type data " + in_full(code_, "", "nonshared"));
            d.push_back("segment type code " + in_full(data_, "", shared));
            // (LINK takes no notice of what SEGMENTS says of _DATA: only DATA counts)
            for (const auto& s : segments_)
                if (upper_case(s.name) != "_DATA") d.push_back("segment " + in_marks(s.name) + " " + (s.is_code ? in_full(s.attributes, code_, "nonshared") : in_full(s.attributes, data_, shared)));
        }
        if (out_.has_debug_information) d.push_back("debug codeview all");
        if (is_windows && !has_description_) d.push_back("option description " + in_marks(base_name(out_.program) + ".exe"));
        if (!order_.empty()) {
            d.push_back("order clname CODE" + order_);
        }
        if (!says_packing_ && (!is_windows || !order_.empty())) d.push_back("option packcode=0");      // (LINK packs a program for DOS only when it was told to)
        if (stack_ != 0) d.push_back("option stack=" + std::to_string(stack_));
        if (map_) d.push_back("option map=" + in_marks(map_name()));
        d.insert(d.end(), more_.begin(), more_.end());
        const bool has_zeros = zeros_ && !is_tiny && has_c_library(asked_for);
        for (std::size_t i = 0; i < objects_.size(); ++i) {
            if (has_zeros && i == first_code.value_or(objects_.size())) d.push_back(zeros());
            d.push_back("file " + in_marks(objects_[i]));
        }
        if (has_zeros && !first_code) d.push_back(zeros());
        // (the C library's start of a .com file, all of it and before everything else: the program begins at its first byte)
        const auto is_start = [](const std::string& file) { return upper_case(std::filesystem::path(file).filename().string()) == "CRTCOM.LIB"; };
        if (is_tiny && has_c_library(asked_for) && std::ranges::none_of(objects_, is_start)) d.insert(std::ranges::find_if(d, [](const std::string& l) { return l.starts_with("file "); }), "file " + in_marks(place_of("crtcom.lib", folders)));
        for (const std::string& f : folders) d.push_back("libpath " + in_marks(f));
        for (const std::string& l : libraries_) d.push_back("library " + in_marks(l));
        out_.directives = std::move(d);
        return std::move(out_);
    }

private:
    static constexpr std::uint32_t kStack = 2048;           // LINK's
    void error(int number, const std::string& text) { out_.said.push_back("LINK : fatal error L" + std::to_string(number) + ": " + text); }
    void warning(int number, const std::string& text) { out_.warnings.push_back("LINK : warning L" + std::to_string(number) + ": " + text); }
    static std::string library_name(std::string_view l) { return upper_case(base_name(l)); }
    std::optional<std::string> find(const std::string& name, const std::vector<std::string>& folders) const {
        if (auto bytes = read_(name)) return bytes;
        for (const std::string& f : folders)
            if (auto bytes = read_(f + "/" + name)) return bytes;
        return std::nullopt;
    }
    std::string place_of(const std::string& name, const std::vector<std::string>& folders) const {
        if (!read_(name))
            for (const std::string& f : folders)
                if (std::string there = f + "/" + name; read_(there)) return there;
        return name;
    }
    static bool has_c_library(const std::vector<std::string>& asked_for) {
        return std::ranges::any_of(asked_for, [](const std::string& l) { return library_name(l).find("LIBC") != std::string::npos; });
    }
    std::string zeros() {
        const std::string name = "cl.zeros.obj";
        out_.files.emplace_back(name, zeros_before_code());
        return "file " + in_marks(name);
    }

    // One option of LINK, or a library. An option may be cut short as long as one alone begins so.
    void argument(const std::string& given) {
        std::string_view a = given;
        if (a.empty() || a == ";") return;
        if (!is_switch_word(a)) {
            const std::string e = lower_case(extension(a));
            if (e == ".def") definitions_ = given;
            else if (e == ".obj") objects_.push_back(given);
            else libraries_.push_back(given);
            return;
        }
        a.remove_prefix(1);
        const std::size_t colon = std::min(a.find(':'), a.size());
        const std::string word = upper_case(a.substr(0, colon));
        const std::string_view value = colon < a.size() ? a.substr(colon + 1) : std::string_view();
        static constexpr std::array<std::string_view, 41> kOptions = {
            "ALIGNMENT", "BATCH", "CODEVIEW", "CPARMAXALLOC", "DOSSEG", "DOSEXTEND", "DSALLOCATE", "EXEPACK", "FARCALLTRANSLATION", "HELP", "HIGH", "INCREMENTAL", "INFORMATION", "LINENUMBERS",
            "MAP", "NODEFAULTLIBRARYSEARCH", "NOEXTDICTIONARY", "NOFARCALLTRANSLATION", "NOGROUPASSOCIATION", "NOIGNORECASE", "NOLOGO", "NONULLSDOSSEG", "NOPACKCODE", "NOPACKFUNCTIONS",
            "OLDOVERLAY", "ONERROR", "OVERLAYINTERRUPT", "PACKCODE", "PACKDATA", "PACKFUNCTIONS", "PAUSE", "PCODE", "PMTYPE", "QUICKLIBRARY", "REORDERSEGMENTS", "SEGMENTS", "STACK", "TINY", "WARNFIXUP", "W", "CO"};
        std::string_view option;
        for (const std::string_view o : kOptions) {
            if (!o.starts_with(word)) continue;
            if (o == word) {
                option = o;
                break;
            }
            if (!option.empty()) return error(1001, word + " : option name ambiguous");
            option = o;
        }
        if (word.empty() || option.empty()) return warning(4017, given + " : unrecognized option name; option ignored");
        const auto number = [&] {
            const auto n = number_of(value);
            if (!n) error(1004, given.substr(1) + " : invalid numeric value");
            return n.value_or(0);
        };
        if (option == "STACK") {
            constexpr std::uint32_t kMost = 0xFFFE;
            stack_ = value.empty() ? kMost + 1 : number();
            if (stack_ > kMost) error(1006, given.substr(1) + " : stack size exceeds 64K-2");
        }
        else if (option == "ALIGNMENT") alignment_ = number();
        else if (option == "MAP") map_ = map_ ? map_ : std::string();
        else if (option == "TINY") is_tiny_ = true;
        else if (option == "NODEFAULTLIBRARYSEARCH" && value.empty()) without_all_ = true;
        else if (option == "NODEFAULTLIBRARYSEARCH") without_.insert(library_name(value));
        else if (option == "NOIGNORECASE") is_exact_ = true;
        else if (option == "FARCALLTRANSLATION") translates_ = true;
        else if (option == "PACKCODE") {
            says_packing_ = true;
            if (!value.empty()) more_.push_back("option packcode=" + std::to_string(number()));
        } else if (option == "NOPACKCODE") {
            says_packing_ = true;
            more_.emplace_back("option packcode=0");
        }
        else if (option == "NOPACKFUNCTIONS") packs_functions_ = false;        // (functions that stand apart stay, called or not)
        else if (option == "PACKFUNCTIONS") packs_functions_ = true;
        else if (option == "PACKDATA" && !value.empty()) more_.push_back("option packdata=" + std::to_string(number()));
        else if (option == "CODEVIEW" || option == "CO") out_.has_debug_information = true;
        else if (option == "EXEPACK") out_.is_packed = true;
        else if (option == "DOSSEG") more_.emplace_back("option dosseg");
        else if (option == "NONULLSDOSSEG") zeros_ = false;
        else if (option == "NOEXTDICTIONARY") more_.emplace_back("option noextdictionary");
        else if (option == "CPARMAXALLOC") {
            constexpr std::uint32_t kMost = 0xFFFF;
            const std::uint32_t most = value.empty() ? kMost + 1 : number();
            if (most > kMost) error(1009, given.substr(1) + " : /CPARM : illegal value");
            else if (most != 0) more_.push_back("option maxalloc=" + std::to_string(most));
        }
        else if (is_beyond(option)) error(1002, given + " : not done by this linker");
        else if (const std::string_view why = what_is_missing(option); !why.empty()) out_.warnings.push_back("LINK : warning: " + given + " : not done by this linker: " + std::string(why));
    }
    // Options the program runs without, but whose work is not there afterwards.
    static std::string_view what_is_missing(std::string_view option) {
        if (option == "LINENUMBERS") return "the map has no line numbers";
        if (option == "PMTYPE") return "the program is marked as one for windows";
        return {};
    }
    static bool is_beyond(std::string_view option) {
        for (const std::string_view o : {"CPARMAXALLOC", "DOSEXTEND", "DSALLOCATE", "HELP", "HIGH", "NOGROUPASSOCIATION", "OLDOVERLAY", "OVERLAYINTERRUPT", "PCODE", "QUICKLIBRARY"})
            if (option == o) return true;
        return false;
    }

    // The attributes of CODE, DATA and SEGMENTS in the linker's words.
    std::string attributes(const std::vector<std::string>& words, std::size_t from) {
        std::string out;
        for (std::size_t i = from; i < words.size(); ++i) {
            const std::string w = upper_case(words[i]);
            const auto put = [&](std::string_view s) { out += (out.empty() ? "" : " ") + std::string(s); };
            if (w == "PRELOAD" || w == "LOADONCALL" || w == "FIXED" || w == "DISCARDABLE" || w == "SHARED" || w == "NONSHARED" || w == "EXECUTEONLY" || w == "EXECUTEREAD" || w == "NONDISCARDABLE" || w == "READONLY" || w == "READWRITE") put(lower_case(w));
            else if (w == "MOVEABLE" || w == "MOVABLE") put("moveable");
            else if (w == "PURE") put("shared");
            else if (w == "IMPURE") put("nonshared");
            else if (w == "EXECUTE-ONLY") put("executeonly");
            else if (w == "SINGLE") auto_data_ = "oneautodata";
            else if (w == "MULTIPLE") auto_data_ = "manyautodata";
            else if (w == "NONE") auto_data_ = "noautodata";
            else if (w != "CONFORMING" && w != "NONCONFORMING" && w != "IOPL" && w != "NOIOPL" && w != "EXPANDDOWN" && w != "NOEXPANDDOWN")   // (OS/2's alone)
                error(1108, "module-definition file: '" + words[i] + "' is not known");
        }
        return out;
    }

    // ... all of them: what they do not say is as in `others`; when that does not say it either, a segment is fixed.
    static std::string in_full(const std::string& attributes, const std::string& others, std::string_view shared) {
        const auto says = [](const std::string& in, std::string_view s) { return (" " + in + " ").find(" " + std::string(s) + " ") != std::string::npos; };
        const auto one_of = [&](std::initializer_list<std::string_view> known, std::string_view otherwise) {
            for (const std::string* in : {&attributes, &others})
                for (const std::string_view s : known)
                    if (says(*in, s)) return " " + std::string(s);
            return otherwise.empty() ? std::string() : " " + std::string(otherwise);
        };
        const bool is_fixed = says(attributes, "fixed") || (!says(attributes, "moveable") && !says(attributes, "discardable") && !says(others, "moveable") && !says(others, "discardable"));
        std::string out = one_of({"preload", "loadoncall"}, "loadoncall").substr(1) + (is_fixed ? " fixed" : " moveable") + one_of({"shared", "nonshared"}, shared);
        if (!is_fixed && !says(attributes, "nondiscardable") && (says(attributes, "discardable") || says(others, "discardable"))) out += " discardable";
        return out + one_of({"executeonly", "executeread"}, "") + one_of({"readonly", "readwrite"}, "");
    }

    // name[=internal] [@ordinal] [RESIDENTNAME] [NODATA] [PRIVATE] [n]
    void put_export(const std::vector<std::string>& words) {
        const std::size_t equals = std::min(words[0].find('='), words[0].size());
        const std::string name = words[0].substr(0, equals), internal = equals < words[0].size() ? words[0].substr(equals + 1) : name;
        std::string ordinal, rest;
        for (std::size_t i = 1; i < words.size(); ++i) {
            const std::string w = upper_case(words[i]);
            if (w == "@" && i + 1 < words.size()) ordinal = "." + std::to_string(number_of(words[++i]).value_or(0));
            else if (w.starts_with('@')) ordinal = "." + std::to_string(number_of(std::string_view(w).substr(1)).value_or(0));
            else if (w == "RESIDENTNAME") rest += " resident";
            else if (w == "NODATA") rest += " nodata";
            else if (w == "PRIVATE") rest += " private";
            else if (!number_of(w)) error(1108, "module-definition file: '" + words[i] + "' is not known");       // (a number: words for OS/2's IOPL)
        }
        more_.push_back("export " + in_marks(upper_case(name)) + ordinal + "=" + in_marks(internal) + rest);
    }
    // [internal=]module.entry
    void put_import(const std::vector<std::string>& words) {
        const std::size_t equals = words[0].find('=');
        const std::string from = equals == std::string::npos ? words[0] : words[0].substr(equals + 1);
        const std::size_t dot = std::min(from.find('.'), from.size());
        const std::string module = from.substr(0, dot), entry = dot < from.size() ? from.substr(dot + 1) : "";
        if (entry.empty()) return error(1108, "module-definition file: import '" + words[0] + "'");
        const bool is_number = number_of(entry).has_value();
        more_.push_back("import " + in_marks(equals == std::string::npos ? entry : words[0].substr(0, equals)) + " " + in_marks(upper_case(module)) + "." + (is_number ? entry : in_marks(entry)));
    }

    void read_definitions(const std::vector<std::string>& folders) {
        const auto text = read_(definitions_);
        if (!text) return error(1102, "cannot open definition file " + definitions_);
        std::string part;
        for (std::vector<std::string>& l : lines_of_definitions(*text)) {
            if (l.empty()) continue;
            const std::string first = lower_case(l[0]);
            static const std::set<std::string> kParts = {"name", "library", "description", "stacksize", "heapsize", "exports", "sections", "segments", "imports", "exetype", "code", "data", "stub", "protmode", "realmode", "old", "apploader"};
            if (kParts.contains(first)) {
                part = first;
                l.erase(l.begin());
                if (part == "library") is_library_ = true;
                if (l.empty()) continue;
            }
            if (part == "exports") put_export(l);
            else if (part == "imports") put_import(l);
            else if (part == "name" || part == "library") {
                more_.push_back("option modname=" + in_marks(upper_case(l[0])));
                for (std::size_t i = 1; i < l.size(); ++i) {
                    const std::string w = lower_case(l[i]);
                    if (w == "initinstance" || w == "initglobal") starts_ = " " + w;
                    else if (w != "windowapi" && w != "windowcompat" && w != "newfiles" && w != "private") error(1108, "module-definition file: '" + l[i] + "' is not known");
                }
            } else if (part == "description") has_description_ = true, more_.push_back("option description " + in_marks(l[0]));
            else if (part == "stacksize") stack_ = stack_ != 0 ? stack_ : number_of(l[0]).value_or(0);
            else if (part == "heapsize") more_.push_back("option heapsize=" + (upper_case(l[0]) == "MAXVAL" ? "65535" : std::to_string(number_of(l[0]).value_or(0))));
            else if (part == "code") code_ = attributes(l, 0);
            else if (part == "data") data_ = attributes(l, 0);
            else if (part == "segments" || part == "sections") put_segment(l);
            else if (part == "stub") put_stub(l[0], folders);
            else if (part == "exetype") {
                if (const std::string w = upper_case(l[0]); w != "WINDOWS") error(1108, "module-definition file: EXETYPE " + l[0]);
                if (l.size() > 1) more_.push_back("option version=" + l[1]);
            } else if (part != "protmode" && part != "realmode") {
                error(1108, "module-definition file: '" + part + "' is not taken");
            }
        }
        if (!auto_data_.empty()) more_.push_back("option " + auto_data_);
    }
    // name [CLASS 'x'] attributes
    void put_segment(const std::vector<std::string>& l) {
        std::size_t at = 1;
        if (l.size() > 2 && lower_case(l[1]) == "class") at = 3;
        // (those listed come first, in this order, and nothing is packed unless that is asked for)
        const bool is_code = at == 1 || upper_case(l[2]).ends_with("CODE");
        if (is_code) order_ += " segment " + in_marks(l[0]);
        segments_.push_back({l[0], attributes(l, at), is_code});
    }
    void put_stub(const std::string& name, const std::vector<std::string>& folders) {
        if (upper_case(name) == "NONE") return more_.push_back("option nostub");
        std::string file = extension(name).empty() ? name + ".exe" : name;
        file = place_of(file, folders);
        // (Windows' own only says that it needs Windows: the linker's does so too)
        if (!read_(file) && library_name(file) == "WINSTUB") return;
        more_.push_back("option stub=" + in_marks(file));
    }

    void name_program(bool is_tiny) {
        std::string name = command_.link.program;
        const std::string ending = is_library_ || command_.target.is_library ? ".dll" : is_tiny ? ".com" : ".exe";
        if (name.empty() || name.ends_with('/') || name.ends_with('\\')) name += (objects_.empty() ? "" : base_name(objects_[0])) + ending;
        else if (extension(name).empty()) name += ending;
        out_.program = name;
    }
    std::string map_name() const {
        if (map_->empty()) return without_ending(out_.program) + ".map";
        return extension(*map_).empty() ? *map_ + ".map" : *map_;
    }

    const CommandLine& command_;
    const ReadFile& read_;
    LinkPlan out_;
    std::vector<std::string> objects_, libraries_, more_;
    std::set<std::string> without_;                 // libraries the objects ask for in vain
    struct Listed {
        std::string name, attributes;
        bool is_code = true;
    };
    std::vector<Listed> segments_;                  // SEGMENTS
    std::string order_, definitions_, code_, data_, auto_data_, starts_;
    std::optional<std::string> map_;
    std::uint32_t stack_ = 0, alignment_ = 512;
    bool without_all_ = false, is_library_ = false, is_tiny_ = false, zeros_ = true, says_packing_ = false, has_description_ = false, translates_ = false, is_exact_ = true, packs_functions_ = true;
};

}  // namespace

LinkPlan plan_link16(const CommandLine& command, const std::vector<std::string>& objects, const std::vector<std::string>& folders, const ReadFile& read) { return Planning16(command, read).run(objects, folders); }

}  // namespace cb::build::front

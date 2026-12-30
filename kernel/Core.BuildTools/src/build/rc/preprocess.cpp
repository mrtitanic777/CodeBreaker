#include "build/rc/preprocess.hpp"

#include <format>
#include <string_view>

#include "build/front/preprocessor.hpp"
#include "build/front/unit.hpp"
#include "build/rc/script_text.hpp"

namespace cb::build::rc {
namespace {

std::string said_by_rc(const front::Unit& unit, const front::Diagnostic& d, bool is_32) {
    const std::string at = d.at.is_known() ? std::format("{}({}) : ", unit.files.name(d.at.file), d.at.line) : std::string();
    const bool is_fatal = d.severity == front::Severity::Fatal;
    if (d.number == 1083) {         // (RC's own number and words for the commonest one)
        const std::size_t from = d.text.find('\''), to = d.text.find('\'', from + 1);
        const std::string name = from != std::string::npos && to != std::string::npos ? d.text.substr(from + 1, to - from - 1) : std::string();
        return is_32 ? std::format("{}fatal error RC1015: cannot open include file '{}'.", at, name) : std::format("{}fatal error C1024: cannot open include file '{}'", at, name);
    }
    if (d.number == 2189) return std::format("{}error {}: {}", at, is_32 ? "RC2188" : "C2189", d.text);
    if (d.number == 1020 && d.text.starts_with("unexpected #")) return std::format("{}fatal error {}1020: unexpected '{}'", at, is_32 ? "RC" : "C", d.text.substr(11));
    if (d.number == 1070) return std::format("{}fatal error {}1004: unexpected end of file found", at, is_32 ? "RC" : "C");
    const std::string_view kind = d.severity == front::Severity::Warning ? "warning" : is_fatal ? "fatal error" : "error";
    return std::format("{}{} {}{}: {}", at, kind, is_32 ? "RC" : "C", d.number, d.text);
}

}  // namespace

Preprocessed preprocess(const std::string& script, const std::string& file, const Preprocessing& how, const Options& options, const ReadFile& read) {
    front::Target target;
    target.machine = options.is_32 ? front::Machine::Bits32 : front::Machine::Bits16;
    front::Unit unit(target);
    const auto read_text = [&](const std::string& path) -> std::optional<std::string> {
        const std::optional<Bytes> data = read(path);
        if (!data) return std::nullopt;
        return is_header(path) ? header_for_c(as_text(*data)) : script_for_c(as_text(*data));
    };
    front::Preprocessor preprocessor(unit, read_text, how.folders);
    preprocessor.undefine_predefined();
    preprocessor.define("RC_INVOKED");
    if (options.is_32) {
        preprocessor.define("WIN32");
        preprocessor.define("_WIN32");
        preprocessor.undefine("__LINE__");
        preprocessor.undefine("__FILE__");
    }
    for (const std::string& d : how.definitions) preprocessor.define(d);
    Preprocessed made;
    try {
        const front::TokenList tokens = preprocessor.run(script_for_c(script), file);
        if (unit.diagnostics.errors() == 0) made.text = texts_joined(front::text_of(unit, tokens, true));
    } catch (const front::FatalError&) {
        // (it is among what was said)
    }
    for (const front::Diagnostic& d : unit.diagnostics.all())
        if (d.severity >= front::Severity::Warning) made.said.push_back(said_by_rc(unit, d, options.is_32));
    return made;
}

}  // namespace cb::build::rc

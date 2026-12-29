#include "build/front/diagnostics.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace cb::build::front {

std::uint32_t Files::add(std::string_view name) {
    const auto known = std::ranges::find(names_, name);
    if (known != names_.end()) return static_cast<std::uint32_t>(known - names_.begin());
    names_.emplace_back(name);
    return static_cast<std::uint32_t>(names_.size() - 1);
}

void Diagnostics::error(Position at, int number, std::string text) {
    all_.push_back({Severity::Error, number, 0, at, std::move(text)});
    ++errors_;
}

std::optional<Diagnostic> Diagnostics::warning_made(Position at, int number, int level, std::string text) const {
    const Treatment how = treatment(number);
    if (how == Treatment::Disabled || (level > warning_level_ && how != Treatment::AsError)) return std::nullopt;
    if (how == Treatment::Once && std::ranges::any_of(all_, [&](const Diagnostic& d) { return d.number == number; })) return std::nullopt;
    const bool is_error = how == Treatment::AsError || warnings_are_errors_;
    return Diagnostic{is_error ? Severity::Error : Severity::Warning, number, level, at, std::move(text)};
}

void Diagnostics::add(Diagnostic d) {
    if (d.severity == Severity::Error || d.severity == Severity::Fatal) ++errors_;
    all_.push_back(std::move(d));
}

void Diagnostics::warning(Position at, int number, int level, std::string text) {
    if (auto made = warning_made(at, number, level, std::move(text))) add(std::move(*made));
}

void Diagnostics::note(Position at, std::string text) { all_.push_back({Severity::Note, 0, 0, at, std::move(text)}); }

void Diagnostics::message(std::string text) { all_.push_back({Severity::Message, 0, 0, {}, std::move(text)}); }

void Diagnostics::fatal(Position at, int number, std::string text) {
    all_.push_back({Severity::Fatal, number, 0, at, std::move(text)});
    ++errors_;
    throw FatalError(text_of(all_.back()));
}

void Diagnostics::treat(int number, Treatment how) { rules_.push_back({number, how}); }
void Diagnostics::push_warnings() { pushed_.push_back(rules_.size()); }
void Diagnostics::pop_warnings() {
    if (pushed_.empty()) return;
    rules_.resize(std::min(rules_.size(), pushed_.back()));
    pushed_.pop_back();
}

Diagnostics::Treatment Diagnostics::treatment(int number) const {
    for (auto r = rules_.rbegin(); r != rules_.rend(); ++r)
        if (r->number == number) return r->how;
    return Treatment::Default;
}

std::string Diagnostics::text_of(const Diagnostic& d) const {
    if (d.severity == Severity::Message) return d.text;
    const char* const word = d.severity == Severity::Note ? "note" : d.severity == Severity::Warning ? "warning" : d.severity == Severity::Error ? "error" : "fatal error";
    std::string out;
    if (d.at.is_known()) out = std::format("{}({}) : ", files_->name(d.at.file), d.at.line);
    out += word;
    if (d.number != 0) out += std::format(" C{:04}", d.number);
    return out + ": " + d.text;
}

Diagnostics::Silence::~Silence() {
    diagnostics_.all_.resize(count_);
    diagnostics_.errors_ = before_;
}

}  // namespace cb::build::front

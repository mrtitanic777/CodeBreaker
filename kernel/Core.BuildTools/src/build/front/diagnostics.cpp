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
    keep({Severity::Error, number, 0, at, std::move(text)});
    ++errors_;
}

std::optional<Diagnostic> Diagnostics::warning_made(Position at, int number, int level, std::string text) const {
    const auto [how, other_level] = rule(number);
    if (other_level != 0) level = other_level;
    if (how == Treatment::Disabled || (level > warning_level_ && how != Treatment::AsError)) return std::nullopt;
    if (how == Treatment::Once && std::ranges::any_of(all_, [&](const Diagnostic& d) { return d.number == number; })) return std::nullopt;
    const bool is_error = how == Treatment::AsError || warnings_are_errors_;
    return Diagnostic{is_error ? Severity::Error : Severity::Warning, number, level, at, std::move(text)};
}

void Diagnostics::add(Diagnostic d) {
    if (d.severity == Severity::Error || d.severity == Severity::Fatal) ++errors_;
    keep(std::move(d));
}

void Diagnostics::warning(Position at, int number, int level, std::string text) {
    if (auto made = warning_made(at, number, level, std::move(text))) add(std::move(*made));
}

void Diagnostics::note(Position at, std::string text) { keep({Severity::Note, 0, 0, at, std::move(text)}); }

void Diagnostics::message(std::string text) { keep({Severity::Message, 0, 0, {}, std::move(text)}); }

void Diagnostics::fatal(Position at, int number, std::string text) {
    keep({Severity::Fatal, number, 0, at, std::move(text)});
    ++errors_;
    throw FatalError(text_of(all_.back()));
}

void Diagnostics::keep(Diagnostic d) {
    // (what stands before it and was found while there were only tokens)
    while (!tokens_ && silent_ == 0 && !due_.empty() && due_.back().first <= looked_at_ && due_.back().second.at.file == d.at.file && due_.back().second.at.line <= d.at.line) say_next();
    all_.push_back(std::move(d));
    if (tokens_) places_.push_back(tokens_());
}

Diagnostics::Rules& Diagnostics::new_rules() {
    Rules next = rules_[now_];
    next.from = tokens_ ? tokens_() : next.from;
    rules_.resize(now_ + 1);
    rules_.push_back(std::move(next));
    ++now_;
    return rules_.back();
}
void Diagnostics::treat(int number, Treatment how) {
    Rule& r = new_rules().all[number];
    r = {how, how == Treatment::Default ? 0 : r.level};
}
void Diagnostics::set_level(int number, int level) { new_rules().all[number] = {Treatment::Default, level}; }
void Diagnostics::push_warnings() { pushed_.push_back(rules_[now_].all); }
void Diagnostics::pop_warnings() {
    if (pushed_.empty()) return;
    new_rules().all = std::move(pushed_.back());
    pushed_.pop_back();
}
Diagnostics::Rule Diagnostics::rule(int number) const {
    const auto known = rules_[now_].all.find(number);
    return known != rules_[now_].all.end() ? known->second : Rule{};
}

void Diagnostics::begin_again() {
    tokens_ = nullptr;
    now_ = looked_at_ = 0;
    due_.clear();
    const std::size_t earlier = all_.size() - places_.size();
    for (std::size_t i = places_.size(); i-- > 0;) due_.emplace_back(places_[i], std::move(all_[earlier + i]));
    all_.resize(earlier);
    places_.clear();
}
void Diagnostics::reach(std::size_t taken, std::size_t looked_at) {
    while (now_ + 1 < rules_.size() && rules_[now_ + 1].from < taken) ++now_;
    looked_at_ = looked_at;
    while (silent_ == 0 && !due_.empty() && due_.back().first < taken) say_next();
}
void Diagnostics::say_next() {
    all_.push_back(std::move(due_.back().second));
    due_.pop_back();
}
std::size_t Diagnostics::treatments_at(std::size_t token) const {
    std::size_t n = now_;
    while (n + 1 < rules_.size() && rules_[n + 1].from <= token) ++n;
    return n;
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
    diagnostics_.places_.resize(places_);
    --diagnostics_.silent_;
}

}  // namespace cb::build::front

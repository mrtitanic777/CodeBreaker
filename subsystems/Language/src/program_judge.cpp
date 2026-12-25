#include "translate/program_judge.hpp"

#include <algorithm>
#include <format>
#include <set>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::translate::program_judge {

namespace stdfs = std::filesystem;

namespace {

// std::string::contains is C++23; this answers for strings and for sets and maps alike
template <class Haystack, class Needle>
bool contains(const Haystack& haystack, const Needle& needle) {
    if constexpr (requires { haystack.find(needle) != Haystack::npos; })
        return haystack.find(needle) != Haystack::npos;
    else
        return haystack.contains(needle);
}

constexpr std::size_t kRefusedShown = 400;
constexpr std::size_t kLogHead = 600;       // of a compiler's log when the translation did not compile
constexpr std::size_t kWhyTail = 400;       // of the original's log when it did not run
constexpr std::size_t kLineShown = 160;     // of a differing line
constexpr std::size_t kErrorLines = 12;
constexpr std::size_t kErrorLogTail = 800;

bool is_continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

// The first `n` bytes, shortened to end between characters.
std::string_view head(std::string_view s, std::size_t n) {
    if (s.size() <= n) return s;
    while (n > 0 && is_continuation(s[n])) --n;
    return s.substr(0, n);
}

// A line in single quotes, with what would make the message unreadable written out.
std::string quoted(std::string_view line) {
    std::string out = "'";
    for (const char c : line) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '\'': out += "\\'"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) out += std::format("\\x{:02x}", static_cast<unsigned>(c));
                else out += c;
        }
    }
    return out + "'";
}

std::string exit_text(const std::optional<std::uint32_t>& code) { return code ? std::to_string(*code) : "none"; }

}  // namespace

std::string_view tail(std::string_view s, std::size_t n) {
    if (s.size() <= n) return s;
    std::size_t start = s.size() - n;
    while (start < s.size() && is_continuation(s[start])) ++start;
    return s.substr(start);
}

std::string_view word(Verdict v) {
    switch (v) {
        case Verdict::Equivalent: return "equivalent";
        case Verdict::Divergent: return "divergent";
        case Verdict::Refused: return "refused";
        case Verdict::NoCompile: return "no-compile";
        case Verdict::NoOriginal: return "no-original";
    }
    return "";
}

std::string normalise(std::string_view output) {
    std::string out = text::replace_all(output, "\r\n", "\n");
    while (out.ends_with('\n')) out.pop_back();
    return out;
}

Judgement compare(const Run& original, const Run& translation, std::span<const std::string> refused) {
    if (!refused.empty()) {
        const std::set<std::string> distinct(refused.begin(), refused.end());   // sorted, once each
        return {Verdict::Refused, std::string(head(text::join(distinct, "; "), kRefusedShown))};
    }
    if (!original.ok || !original.exit) {
        const std::string& why = !original.log.empty() ? original.log : original.err;
        return {Verdict::NoOriginal, std::string(tail(why, kWhyTail))};
    }
    if (!translation.ok) return {Verdict::NoCompile, std::string(head(translation.log, kLogHead))};
    if (!translation.exit) return {Verdict::Divergent, "the translation did not finish (timeout)"};

    const std::string a = normalise(original.out), b = normalise(translation.out);
    if (a == b && original.exit == translation.exit) {
        const auto lines = a.empty() ? 0 : std::ranges::count(a, '\n') + 1;
        return {Verdict::Equivalent, std::format("{} lines", lines)};
    }
    const auto al = text::split(a, '\n'), bl = text::split(b, '\n');
    for (std::size_t i = 0; i < std::max(al.size(), bl.size()); ++i) {
        const std::string_view x = i < al.size() ? al[i] : "<end>", y = i < bl.size() ? bl[i] : "<end>";
        if (x != y) {
            std::string why = std::format("line {}: original {}, translation {}", i + 1, quoted(head(x, kLineShown)), quoted(head(y, kLineShown)));
            // (a translation that stopped early says how: its exit code, which names a crash, and what it wrote to stderr)
            if (original.exit != translation.exit)
                why += std::format("; exit code {}, translation {}", exit_text(original.exit), exit_text(translation.exit));
            if (original.exit != translation.exit && !translation.err.empty()) why += "; stderr " + quoted(tail(translation.err, kLineShown));
            return {Verdict::Divergent, why};
        }
    }
    return {Verdict::Divergent, std::format("exit code {}, translation {}", exit_text(original.exit),
                                            exit_text(translation.exit))};
}

std::string first_errors(std::string_view log) {
    std::vector<std::string_view> errors;
    for (const std::string_view line : text::lines(log)) {
        if (contains(line, ": error ") || contains(line, ": error:")) errors.push_back(line);
        if (errors.size() == kErrorLines) break;
    }
    return errors.empty() ? std::string(tail(log, kErrorLogTail)) : text::join(errors, "\n");
}

void fresh_folder(const stdfs::path& work) {
    std::error_code ec;   // (a folder that cannot be removed is made use of as it is)
    stdfs::remove_all(work, ec);
    fs::make_dirs(work);
}

}  // namespace cb::translate::program_judge

// decompile/decompiler.cpp -- the native program: what it is asked, how it is run, what is kept of it, what it said of each
// function; and a function's C written from its L2 document.
//
// The native program (decompile/engine/decompiler.exe) is given a description of a module (decompile/describe) and writes each
// function as a block of text: a line `/*@@ <name> <hex address> */`, the notes on lines of their own, then the C. See decompiler.hpp.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <future>
#include <mutex>
#include <semaphore>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

#include "toolchain/watcom.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/parts.hpp"
#include "core/json.hpp"
#include "core/log.hpp"
#include "core/parallel.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "decompile/asm_blocks.hpp"
#include "decompile/decompiler.hpp"
#include "decompile/decompiler_internal.hpp"
#include "decompile/farptr16.hpp"
#include "decompile/frame16.hpp"
#include "decompile/calls16.hpp"
#include "decompile/globals16.hpp"
#include "decompile/kernel_programs.hpp"
#include "decompile/kernel_workers.hpp"
#include "decompile/locals16.hpp"
#include "decompile/shape16.hpp"
#include "decompile/structs16.hpp"
#include "formats/deflate.hpp"
#include "l2/backends/c.hpp"
#include "l2/l2.hpp"
#include "l2/memory.hpp"

namespace cb::decompile::decompiler {

namespace ir = translate::ir;
namespace nl2 = translate::native_l2;
using internal::hex;
using internal::hex8;
using internal::is_lower_hex;
using internal::is_word_char;

// ---- settings and switches ------------------------------------------------------------------------------------------------

std::filesystem::path engine_bin(const config::Config& config) {
    return config.path("decompiler_bin").value_or(fs::executable_path().parent_path());
}

std::filesystem::path own_languages(const std::filesystem::path& checkout) {
    return checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
}

std::filesystem::path languages(const config::Config& config) {
    const std::optional<std::string> env = env::get("CB_LANGUAGES_DIR");
    return env && !env->empty() ? fs::from_text(*env) : own_languages(config.checkout_root());
}

Settings Settings::from_config(const config::Config& config) {
    Settings s;
    s.checkout = config.checkout_root();
    s.program = engine_bin(config) / fs::program_file("decompiler");
    s.languages = decompiler::languages(config);
    const std::string recovery = config.text("struct_recovery");
    s.struct_recovery = recovery.empty() ? "off" : recovery;
    const std::string threads = config.text("threads");
    s.threads = threads == "0" ? std::string() : threads;
    return s;
}

Policy Policy::from_environment() {
    Policy p;
    p.frame16 = env::flag("CB_FRAME16");
    p.asm_blocks = env::flag("CB_ASM_BLOCKS");
    p.c_from_l2 = env::flag("CB_C_FROM_L2");
    p.l2_requested = env::flag("CB_L2");
    return p;
}

// ---- the native program's output ------------------------------------------------------------------------------------------

int process_megabytes(double total_gb) {
    return total_gb < 0 ? kProcessMegabytes : std::clamp(static_cast<int>(total_gb * 1024 / 8), 64, kProcessMegabytes);
}

namespace {

// `/*@@ <name> <hex address> */` as the whole of a line: the name and the address; nullopt for any other line.
std::optional<std::pair<std::string, Va>> block_header(std::string_view line) {
    constexpr std::string_view kOpen = "/*@@ ", kClose = " */";
    if (line.size() < kOpen.size() + kClose.size() || !line.starts_with(kOpen) || !line.ends_with(kClose)) return std::nullopt;
    const std::string_view middle = line.substr(kOpen.size(), line.size() - kOpen.size() - kClose.size());
    const std::size_t space = middle.find(' ');
    if (space == std::string_view::npos || space == 0 || middle.find(' ', space + 1) != std::string_view::npos) return std::nullopt;
    const std::string_view name = middle.substr(0, space), digits = middle.substr(space + 1);
    if (std::any_of(name.begin(), name.end(), [](char c) { return text::is_space(c); })) return std::nullopt;
    if (digits.empty() || !std::all_of(digits.begin(), digits.end(), is_lower_hex)) return std::nullopt;
    const std::optional<std::uint64_t> va = text::parse_int<std::uint64_t>(digits, 16);
    if (!va) return std::nullopt;
    return std::pair<std::string, Va>(std::string(name), static_cast<Va>(*va));
}

// The marker lines at the start of a line of `out`: where each starts and the address it names. Only the start of the line is
// read (`/*@@ <name> <hex> */` and anything after it).
std::vector<std::pair<std::size_t, Va>> marker_lines(std::string_view out) {
    std::vector<std::pair<std::size_t, Va>> found;
    for (std::size_t at = out.find("/*@@ "); at != std::string_view::npos; at = out.find("/*@@ ", at + 1)) {
        if (at != 0 && out[at - 1] != '\n') continue;
        std::size_t i = at + 5;
        const std::size_t name_start = i;
        while (i < out.size() && !text::is_space(out[i])) ++i;
        if (i == name_start || i >= out.size() || out[i] != ' ') continue;
        ++i;
        const std::size_t digits_start = i;
        while (i < out.size() && is_lower_hex(out[i])) ++i;
        if (i == digits_start || out.substr(i, 3) != " */") continue;
        const std::optional<std::uint64_t> va = text::parse_int<std::uint64_t>(out.substr(digits_start, i - digits_start), 16);
        if (va) found.emplace_back(at, static_cast<Va>(*va));
    }
    return found;
}

// A hex number of a note or a description line.
std::int64_t hex_field(std::string_view s, std::string_view what) {
    const std::optional<std::int64_t> v = text::parse_int<std::int64_t>(s, 16);
    if (!v) throw FormatError("decompiler", 0, std::format("{}: `{}` is not a hexadecimal number", what, s));
    return *v;
}
std::int64_t decimal_field(std::string_view s, std::string_view what) {
    const std::optional<std::int64_t> v = text::parse_int<std::int64_t>(s, 10);
    if (!v) throw FormatError("decompiler", 0, std::format("{}: `{}` is not a number", what, s));
    return *v;
}

// An integer of 2**63 .. 2**64-1 anywhere in a document: what the typed tree cannot keep whole.
bool holds_big_integer(const Json& j) {
    if (j.is_number_unsigned()) return j.get<std::uint64_t>() > static_cast<std::uint64_t>(INT64_MAX);
    if (j.is_array() || j.is_object())
        for (const Json& x : j)
            if (holds_big_integer(x)) return true;
    return false;
}

// What the notes of a function say, before its L2 document is made into a node.
struct ParsedNotes {
    std::string text;
    FunctionNotes notes;
    std::optional<Json> l2;
    std::optional<std::string> l2_exact;
    std::string_view l2_text;   // the document as it was written: a part of the text that was read
};

// `/*@<kind> <rest> */` as the whole of a (trimmed) line, for kind G, P, S or L2.
std::optional<std::pair<std::string_view, std::string_view>> note_line(std::string_view line) {
    constexpr std::string_view kOpen = "/*@", kClose = " */";
    if (!line.starts_with(kOpen) || !line.ends_with(kClose)) return std::nullopt;
    const std::string_view inner = line.substr(kOpen.size());
    for (const std::string_view kind : {"G", "P", "S", "L2"}) {
        if (inner.size() >= kind.size() + 1 + kClose.size() && inner.starts_with(kind) && inner[kind.size()] == ' ')
            return std::pair<std::string_view, std::string_view>(kind, inner.substr(kind.size() + 1, inner.size() - kind.size() - 1 - kClose.size()));
    }
    return std::nullopt;
}

// `<hex offset>:<bytes>:<type>` of a structure note's field: the type is word characters, stars and `^`.
bool struct_field_of(std::string_view part, core16::StructField& field) {
    const std::size_t a = part.find(':');
    const std::size_t b = a == std::string_view::npos ? a : part.find(':', a + 1);
    if (b == std::string_view::npos) return false;
    const std::string_view offset = part.substr(0, a), bytes = part.substr(a + 1, b - a - 1), type = part.substr(b + 1);
    if (offset.empty() || !std::all_of(offset.begin(), offset.end(), is_lower_hex)) return false;
    if (bytes.empty() || !std::all_of(bytes.begin(), bytes.end(), [](char c) { return c >= '0' && c <= '9'; })) return false;
    if (type.empty() || !std::all_of(type.begin(), type.end(), [](char c) { return is_word_char(c) || c == '*' || c == '^'; })) return false;
    field.offset = *text::parse_int<std::int64_t>(offset, 16);
    field.bytes = *text::parse_int<std::int64_t>(bytes, 10);
    field.type = std::string(type);
    return true;
}

ParsedNotes parse_notes(std::string_view text) {
    ParsedNotes out;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        const std::size_t end = text.find('\n', begin);
        const std::string_view line = text::trim(text.substr(begin, end == std::string_view::npos ? std::string_view::npos : end - begin));
        const auto note = note_line(line);
        if (!note) break;
        const auto& [kind, rest] = *note;
        if (kind == "L2") {
            Json doc = json::parse(rest);
            if (holds_big_integer(doc)) out.l2_exact = std::string(rest);
            out.l2_text = rest;
            out.l2 = std::move(doc);
        } else if (kind == "S") {
            const std::vector<std::string_view> parts = text::split_ws(rest);
            if (parts.size() < 2) throw FormatError("decompiler", 0, std::format("a structure note without a name and size: {}", rest));
            core16::StructNote s;
            s.name = std::string(parts[0]);
            s.bytes = decimal_field(parts[1], "structure size");
            for (std::size_t i = 2; i < parts.size(); ++i) {
                core16::StructField f;
                if (!struct_field_of(parts[i], f)) throw FormatError("decompiler", 0, std::format("a structure field that is not <offset>:<bytes>:<type>: {}", parts[i]));
                s.fields.push_back(std::move(f));
            }
            out.notes.structs.push_back(std::move(s));
        } else {
            const std::vector<std::string_view> parts = text::split_ws(rest);
            if (kind == "G") {
                if (parts.size() < 2) throw FormatError("decompiler", 0, std::format("a global note without an address and size: {}", rest));
                const std::optional<std::uint64_t> whole = text::parse_int<std::uint64_t>(parts[0], 16);
                const bool nowhere = whole && *whole > static_cast<std::uint64_t>(INT64_MAX);   // (data read as code names such a place: no program has anything there)
                if (!nowhere) out.notes.globals.push_back({hex_field(parts[0], "global address"), decimal_field(parts[1], "global size"),
                                             parts.size() > 2 ? decimal_field(parts[2], "global element size") : 0});
            } else {
                if (parts.size() < 2) throw FormatError("decompiler", 0, std::format("a pointer note without a name and size: {}", rest));
                if (!out.notes.pointers.contains(std::string(parts[0]))) out.notes.pointers.insert_or_assign(std::string(parts[0]), decimal_field(parts[1], "pointer size"));
            }
        }
        if (end == std::string_view::npos) {
            begin = text.size() + 1;   // (every line was a note: nothing is left)
            break;
        }
        begin = end + 1;
    }
    out.text = begin <= text.size() ? std::string(text.substr(begin)) : std::string();
    return out;
}

}  // namespace

std::vector<Block> scan_blocks(std::string_view output) {
    std::vector<std::size_t> markers;
    for (std::size_t at = output.find("/*@@ "); at != std::string_view::npos; at = output.find("/*@@ ", at + 1))
        if (at == 0 || output[at - 1] == '\n') markers.push_back(at);
    std::vector<Block> out;
    for (std::size_t k = 0; k < markers.size(); ++k) {
        const std::size_t at = markers[k];
        const std::size_t newline = output.find('\n', at);
        if (newline == std::string_view::npos) continue;   // (the header must be followed by its newline)
        const auto header = block_header(output.substr(at, newline - at));
        if (!header) continue;
        out.push_back({header->first, header->second, at, newline + 1, k + 1 < markers.size() ? markers[k + 1] : output.size()});
    }
    return out;
}

Split split_notes(Arena& arena, std::string_view text) {
    ParsedNotes parsed = parse_notes(text);
    if (parsed.l2) parsed.notes.l2 = translate::l2::from_json(arena, *parsed.l2);
    parsed.notes.l2_exact_json = std::move(parsed.l2_exact);
    return {std::move(parsed.text), std::move(parsed.notes)};
}

// ---- helpers --------------------------------------------------------------------------------------------------------------

namespace internal {

bool has_word(std::string_view text, std::string_view name) {
    for (std::size_t at = text.find(name); at != std::string_view::npos; at = text.find(name, at + 1)) {
        const bool before = at == 0 || !is_word_char(text[at - 1]);
        const bool after = at + name.size() >= text.size() || !is_word_char(text[at + name.size()]);
        if (before && after) return true;
    }
    return false;
}

std::string tail_bytes(std::string_view text, std::size_t n) {
    if (text.size() <= n) return std::string(text);
    std::size_t from = text.size() - n;
    while (from < text.size() && (static_cast<unsigned char>(text[from]) & 0xC0) == 0x80) ++from;
    return std::string(text.substr(from));
}

std::vector<Placeholder> find_placeholders(std::string_view text) {
    std::vector<Placeholder> out;
    constexpr std::string_view kPrefix = "func_0x";
    for (std::size_t at = text.find(kPrefix); at != std::string_view::npos; at = text.find(kPrefix, at + 1)) {
        if (at != 0 && is_word_char(text[at - 1])) continue;
        const std::size_t digits = at + kPrefix.size();
        if (digits + 8 > text.size()) continue;
        const std::string_view eight = text.substr(digits, 8);
        if (!std::all_of(eight.begin(), eight.end(), is_lower_hex)) continue;
        if (digits + 8 < text.size() && is_word_char(text[digits + 8])) continue;
        out.push_back({at, std::string(eight)});
    }
    return out;
}

}  // namespace internal

// ---- the decompiler ---------------------------------------------------------------------------------------------------------

Decompiler::Decompiler(Context context) : context_(std::move(context)) {
    CB_ASSERT(context_.environment != nullptr, "a decompiler needs an Environment");
}

std::filesystem::path Decompiler::scratch_for(std::initializer_list<std::string_view> parts) const {
    if (context_.scratch.empty()) return toolchain::watcom::scratch_dir(std::span<const std::string_view>(parts.begin(), parts.size()));
    std::filesystem::path p = context_.scratch;
    for (const std::string_view part : parts) p /= std::string(part);
    return p;
}

bool Decompiler::available() const {
    return parts::is_there(context_.settings.program) && fs::is_folder(context_.settings.languages);
}

const std::string& Decompiler::language_stamp() const {
    std::lock_guard<std::mutex> hold(stamp_lock_);
    if (!language_stamp_) language_stamp_ = base::cache::folder_id(context_.settings.languages);
    return *language_stamp_;
}

std::string Decompiler::program_named() const {
    return context_.cache != nullptr ? context_.cache->program_id(context_.settings.program) : base::cache::program_id(context_.settings.program);
}

Decompiler::Generation Decompiler::generation() const {
    Generation g;
    g.program = program_named();
    // (not the folder of CB_LANGUAGES_DIR: a run that compares another folder of them shares the generation of now)
    const std::filesystem::path own = own_languages(context_.settings.checkout);
    g.languages = fs::same_path(own, context_.settings.languages) ? language_stamp() : base::cache::folder_id(own);
    return g;
}

// "1" when the native program is to recover structures for this description (its CB_STRUCTS), else "0". The setting
// `struct_recovery`: "off", "32" (32-bit x86 only), or "all" (the default: 16-bit code too).
std::string Decompiler::structs_for(const std::filesystem::path& description) const {
    const std::string want = text::lower(text::trim(context_.settings.struct_recovery));
    if (want == "all") return "1";
    if (want != "32") return "0";
    std::string content;
    try {
        content = fs::read_text(description);
    } catch (const IoError&) {
        return "0";
    }
    for (const std::string_view line : text::lines(content)) {
        if (!line.starts_with("arch\t")) continue;
        const std::vector<std::string_view> fields = text::split(line, '\t');
        return fields.size() > 1 && fields[1].starts_with("x86:LE:32") ? "1" : "0";
    }
    return "0";
}

bool Decompiler::recovers_structures(const describe::NeDescription& description) { return structs_for(description.path) == "1"; }

// {segment: bytes} of a 16-bit module's code, from its description's `bytes` lines (describe16).
c_text::SegmentImages images_in_description(const std::filesystem::path& description) {
    c_text::SegmentImages images;
    const std::string content = fs::read_text(description);
    for (const std::string_view line : text::lines(content)) {
        const std::vector<std::string_view> p = text::split(line, '\t');
        if (p.size() < 5 || p[0] != "bytes") continue;
        const Bytes file = fs::read_file(fs::from_text(p[2]));
        const std::int64_t offset = hex_field(p[3], "bytes offset"), length = hex_field(p[4], "bytes length");
        const std::size_t from = std::min<std::size_t>(static_cast<std::size_t>(std::max<std::int64_t>(offset, 0)), file.size());
        const std::size_t to = std::min<std::size_t>(from + static_cast<std::size_t>(std::max<std::int64_t>(length, 0)), file.size());
        images[core16::where(hex_field(p[1], "bytes address")).seg] = Bytes(file.begin() + static_cast<std::ptrdiff_t>(from), file.begin() + static_cast<std::ptrdiff_t>(to));
    }
    return images;
}

c_text::SegmentImages Decompiler::segment_images(const describe::NeDescription& description) { return images_in_description(description.path); }

std::shared_ptr<Arena> Decompiler::trees_home() const {
    std::lock_guard<std::mutex> hold(arena_lock_);
    return arena_;
}

void Decompiler::let_trees_go() {
    std::shared_ptr<Arena> old;   // (emptied after the lock is given back)
    std::lock_guard<std::mutex> hold(arena_lock_);
    if (arena_.use_count() == 1) old = std::exchange(arena_, std::make_shared<Arena>());
}

translate::ir::Node* Decompiler::node_of(const Json& l2_document) {
    std::lock_guard<std::mutex> hold(arena_lock_);
    return translate::l2::from_json(*arena_, l2_document);
}

// the extra parts a cache key carries when the L2 notes are asked for: a text made with them is another text
std::vector<base::cache::KeyPart> Decompiler::l2_key(bool l2) const {
    std::vector<base::cache::KeyPart> out;
    const bool asked = l2 || context_.policy.l2_requested;
    if (asked) out.emplace_back("l2 2");
    if (asked && context_.policy.frame16) out.emplace_back("frame16");
    return out;
}

// ---- running the native program ---------------------------------------------------------------------------------------------

namespace {

std::string joined(const std::vector<std::string>& parts) {
    std::string out;
    for (const std::string& p : parts) out += p;
    return out;
}

// What the native program wrote, as text: invalid UTF-8 replaced, and every line end a plain `\n` (it writes the Windows ones, and
// the blocks are found by lines).
std::string program_text(ByteView written) {
    const std::string clean = text::sanitize_utf8(as_text(written));
    std::string out;
    out.reserve(clean.size());
    for (std::size_t i = 0; i < clean.size(); ++i) {
        if (clean[i] != '\r') {
            out += clean[i];
        } else {
            out += '\n';
            if (i + 1 < clean.size() && clean[i + 1] == '\n') ++i;
        }
    }
    return out;
}

std::int64_t threads_in(const std::map<std::string, std::string>& env) {
    const auto it = env.find("CB_THREADS");
    if (it == env.end() || it->second.empty()) return 1;
    const std::optional<std::int64_t> n = text::parse_int<std::int64_t>(it->second, 10);
    return n && *n != 0 ? *n : 1;
}

// "/* decompile failed: over the memory budget (...) */" at the very end of the output: the governor stopped the function in hand.
std::optional<std::string> governed_note(std::string_view out) {
    const std::string_view trimmed = text::rtrim(out);
    if (!trimmed.ends_with("*/")) return std::nullopt;
    std::size_t at = std::string_view::npos;
    for (const std::string_view reason : {"memory budget", "time limit"}) {
        const std::string phrase = "/* decompile failed: over the " + std::string(reason);
        const std::size_t found = trimmed.rfind(phrase);
        if (found != std::string_view::npos && (at == std::string_view::npos || found > at)) at = found;
    }
    if (at == std::string_view::npos) return std::nullopt;
    const std::string_view rest = trimmed.substr(at);
    // nothing between the phrase and the closing `*/` but text without a star
    const std::size_t close = rest.size() - 2;
    if (rest.find('*', 2) != close) return std::nullopt;
    const std::size_t over = rest.find("over the ");
    return std::string(text::trim(rest.substr(over, close - over)));
}

}  // namespace

// The native program on the description; when it dies part way (a crash that depends on what it did before -- the function it
// died on decompiles on its own), it is started again from the next function it had not written, and so on. A function a fresh
// start dies on at once is left out, with a note on stderr.
Decompiler::NativeOutput Decompiler::resuming(const std::filesystem::path& description, bool first_has_at,
                                              std::map<std::string, std::string> env, std::vector<Va> left) const {
    bool first = true;
    std::vector<std::string> outs, errs;
    for (;;) {
        process::ProcessSpec spec;
        spec.argv = {fs::to_text(context_.settings.program), fs::to_text(description)};
        if (first_has_at || !first) {
            spec.argv.push_back("--at");
            for (const Va va : left) spec.argv.push_back(hex(va));
        }
        spec.env = env;
        const process::ProcessResult r = process::run(spec);
        const std::string out = program_text(r.out);
        outs.push_back(out);
        errs.push_back(internal::tail_bytes(program_text(r.err), 1000));
        if (r.exit_code == 0) return {joined(outs), internal::tail_bytes(joined(errs), 2000), true};
        const std::vector<std::pair<std::size_t, Va>> marks = marker_lines(out);
        std::set<Va> done;
        for (const auto& m : marks) done.insert(m.second);
        std::optional<Va> last;
        if (!marks.empty()) last = marks.back().second;
        // (the last one written may be cut off by the crash: it is done again. Last as it wrote them -- in the description's
        // order, not the addresses': a function found in a later round is described at the end.)
        if (threads_in(env) > 1) {
            // Several threads at work: what ended the process was any of the functions in hand, not the last one written.
            // What is left is done on one thread, where the last written is the one in hand.
            env["CB_THREADS"] = "1";
            std::vector<Va> remaining;
            for (const Va va : left)
                if (!done.contains(va) || (last && va == *last)) remaining.push_back(va);
            left = std::move(remaining);
            if (!done.empty()) outs.back() = out.substr(0, marks.back().first);
            first = false;
            continue;
        }
        // the governor stopped it on one function (over its memory budget or its time): that one is done -- failed, as
        // written -- and is not tried again
        const std::optional<std::string> governed = governed_note(out);
        if (governed && last) errs.push_back("\n[" + hex(*last) + " stopped by the governor: " + *governed + "]\n");
        const bool stopped_by_governor = governed && last;
        {
            std::vector<Va> remaining;
            for (const Va va : left)
                if (!done.contains(va) || (last && va == *last && !stopped_by_governor)) remaining.push_back(va);
            left = std::move(remaining);
        }
        if (!done.empty() && last && !stopped_by_governor) outs.back() = out.substr(0, marks.back().first);
        const bool in_left = last && std::find(left.begin(), left.end(), *last) != left.end();
        if (done.empty() || (done.size() == 1 && last && *done.begin() == *last && in_left)) {
            Va dead = 0;
            if (!done.empty()) {
                const auto it = std::find(left.begin(), left.end(), *last);
                dead = *it;
                left.erase(it);
            } else if (!left.empty()) {
                dead = left.front();
                left.erase(left.begin());
            }
            errs.push_back("\n[decompiler died on " + hex(dead) + "; left out]\n");
        }
        first = false;
        if (left.empty()) return {joined(outs), internal::tail_bytes(joined(errs), 2000), false};
    }
}

namespace {

// The functions the processes of one run have noted as finished: a line each in their files of `folder` (a process started again
// after a death notes on in the same file, so a function it does again counts twice: the caller keeps the count to the total).
std::size_t noted_finished(const std::filesystem::path& folder) {
    std::size_t lines = 0;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        lines += static_cast<std::size_t>(it->file_size(ec));   // (a note is one byte: "\n")
    }
    return lines;
}

std::string keyed_text(const std::string& description_text);

}  // namespace

// Run the native program on the description; chunks of functions as processes of their own. -> (stdout, stderr, whether every
// function was attempted)
Decompiler::NativeOutput Decompiler::run_native(const std::filesystem::path& description, std::span<const Va> only,
                                                std::optional<std::int64_t> max_instructions, bool l2, const Watch& watch) const {
    const auto progress = [&](std::size_t done, std::size_t total) {
        if (progress_ && !watch.quiet) progress_(done, total);
    };
    // Settings "threads": functions analysed at once in the one process, by hand; unset, one thread, and the functions are
    // shared among processes instead (below).
    const std::string& threads = context_.settings.threads;
    std::map<std::string, std::string> env;
    env["CB_LANGUAGES"] = fs::to_text(context_.settings.languages);
    env["CB_THREADS"] = threads.empty() ? "1" : threads;
    env["CB_STRUCTS"] = structs_for(description);   // (structures: see structs_for)
    if (max_instructions && *max_instructions) env["CB_MAX_INSTRUCTIONS"] = std::to_string(*max_instructions);
    if (l2) env["CB_L2"] = "1";
    std::vector<Va> wanted;
    if (!only.empty()) {
        wanted.assign(only.begin(), only.end());
        std::sort(wanted.begin(), wanted.end());
    } else {
        std::set<Va> found;
        const std::string description_text = fs::read_text(description);   // (lines views it: keep it alive through the loop)
        for (const std::string_view line : text::lines(description_text))
            if (line.starts_with("F\t")) {
                const std::vector<std::string_view> p = text::split(line, '\t');
                if (p.size() > 1) found.insert(hex_field(p[1], "function address"));
            }
        wanted.assign(found.begin(), found.end());
    }
    if (wanted.empty()) return {};   // (no code: a font or resource-only module)
    progress(0, wanted.size());
    // A few functions: the kernel, where the program's analysis is kept ready. Not one tried again with room for a large function: it may take
    // more memory than anything else here, and over the limit only a process of its own can say so.
    if (threads.empty() && wanted.size() <= kChunk && !max_instructions) {
        const std::string text = fs::read_text(description);
        if (const auto core = kernel_programs::kernel_for(context_.settings.program, text)) {
            const std::string key = base::cache::key({keyed_text(text)});
            const kernel_programs::Request request{.key = key, .description = text, .structures = env["CB_STRUCTS"] == "1", .l2 = l2 || env::flag("CB_L2"),
                                                   .frame16 = env::flag("CB_FRAME16")};
            const auto told = [&](std::size_t done) {
                progress(done, wanted.size());
            };
            if (const auto out = kernel_programs::decompile(*core, context_.settings.languages, request, wanted, told)) return {program_text(as_bytes(*out)), {}, true, {}};
        }
    }
    // Else the kernels of worker processes, kept ready between requests. Whatever they cannot do, the program does.
    const std::optional<std::filesystem::path> worker = threads.empty() ? kernel_workers::worker_for(context_.settings.program) : std::nullopt;
    std::atomic<std::size_t> by_workers{0};
    const auto run_chunk = [&](std::span<const Va> functions, bool named, const std::map<std::string, std::string>& chunk_env) -> NativeOutput {
        if (worker) {
            const kernel_workers::Request request{.description = description, .structures = env.at("CB_STRUCTS") == "1", .l2 = l2 || env::flag("CB_L2"),
                                                  .frame16 = env::flag("CB_FRAME16"),
                                                  .max_instructions = max_instructions ? static_cast<std::uint32_t>(*max_instructions) : 0};
            if (auto made = kernel_workers::decompile(*worker, context_.settings.languages, request, functions, [&] { ++by_workers; }))
                return {program_text(as_bytes(made->text)), std::move(made->notes), made->whole, {}};
        }
        return resuming(description, named, chunk_env, std::vector<Va>(functions.begin(), functions.end()));
    };
    // each process notes the functions it finishes in a file of this run's own folder: the count reaches the window while it works
    const std::filesystem::path notes = description.parent_path() / std::format("progress-{:x}-{}", static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) ^ reinterpret_cast<std::uintptr_t>(this), progress_runs_.fetch_add(1));
    std::error_code notes_ec;
    std::filesystem::remove_all(notes, notes_ec);
    std::filesystem::create_directories(notes, notes_ec);
    struct NotesGone {
        std::filesystem::path folder;
        ~NotesGone() {
            std::error_code ec;
            std::filesystem::remove_all(folder, ec);
        }
    } notes_gone{notes};
    const auto noted = [&] { return std::min(wanted.size(), by_workers.load() + noted_finished(notes)); };
    if (!threads.empty() || wanted.size() <= kChunk) {   // (set by hand: as it says)
        env["CB_PROGRESS_FILE"] = fs::to_text(notes / "whole.txt");
        NativeOutput whole_run;
        std::exception_ptr failed;
        std::atomic<bool> finished{false};
        // (one dedicated side thread, not a pool: the caller polls the notes for progress while this one runs the whole program)
        std::thread runner([&] {
            try {
                whole_run = run_chunk(wanted, !only.empty(), env);
            } catch (...) {
                failed = std::current_exception();
            }
            finished = true;
        });
        while (!finished) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (!finished) progress(noted(), wanted.size());
        }
        runner.join();
        if (failed) std::rethrow_exception(failed);
        progress(wanted.size(), wanted.size());
        return whole_run;
    }
    // More than a chunk: the functions in fixed chunks of kChunk, in address order, each chunk a process of its own on one
    // thread, as many at once as the governor gives slots and memory for. Not the native program's threads: each keeps its own
    // analysis, and the globals one function types stay typed for the next -- so with threads a function's text depended on
    // which thread it fell to. A chunk is always the same functions in the same order, so the texts are the same however many
    // run at once, on any machine.
    std::vector<std::vector<Va>> chunks;
    for (std::size_t i = 0; i < wanted.size(); i += kChunk)
        chunks.emplace_back(wanted.begin() + static_cast<std::ptrdiff_t>(i),
                            wanted.begin() + static_cast<std::ptrdiff_t>(std::min(wanted.size(), i + kChunk)));
    // A job started on a busy machine gets few slots: while chunks are waiting it takes another whenever a processor has come free.
    base::budget::Limits limits = context_.limits;
    limits.workers = parallel::for_engines(limits.workers);
    base::budget::Slots slots(limits, static_cast<int>(chunks.size()), process_megabytes(base::budget::total_gb().value_or(-1)), "decompile");
    const double idle_needed = std::min(1.5, parallel::cpu_count() * 0.375);   // (one busy processor of two leaves one, never one and a half)
    std::vector<NativeOutput> parts(chunks.size());
    std::vector<std::exception_ptr> failed(chunks.size());
    std::atomic<std::size_t> next{0};
    std::mutex lock;
    std::condition_variable changed;
    std::size_t chunks_done = 0;
    std::vector<char> chunk_finished(chunks.size(), 0);
    const auto work = [&] {
        for (std::size_t i = next.fetch_add(1); i < chunks.size(); i = next.fetch_add(1)) {
            try {
                std::map<std::string, std::string> chunk_env = env;
                chunk_env["CB_PROGRESS_FILE"] = fs::to_text(notes / std::format("chunk-{}.txt", i));
                NativeOutput made = run_chunk(chunks[i], true, chunk_env);
                if (watch.made) watch.made(made.out);
                made.parts.emplace_back(std::exchange(made.out, std::string()));   // (held small until every chunk is there)
                parts[i] = std::move(made);
            } catch (...) {   // (handed to the caller below, once every process has ended)
                failed[i] = std::current_exception();
            }
            {
                const std::lock_guard<std::mutex> hold(lock);
                ++chunks_done;
                chunk_finished[i] = 1;
            }
            changed.notify_all();
        }
    };
    // (Not a parallel::ThreadPool: the set GROWS while the job runs, one more thread whenever the machine-wide governor gives a slot, and a
    // ThreadPool has a fixed size. The slot count, not workers(), says how many.)
    struct Workers {
        std::vector<std::thread> threads;
        ~Workers() {
            for (std::thread& t : threads) t.join();
        }
    };
    {
        Workers workers;
        for (int i = 0; i < std::min(slots.count(), static_cast<int>(chunks.size())); ++i) workers.threads.emplace_back(work);
        std::size_t chunks_told = 0, functions_told = 0;
        std::unique_lock<std::mutex> hold(lock);
        // Told in chunk order, one line a chunk, so the same job prints the same lines however its chunks raced.
        const auto tell_finished = [&] {
            while (chunks_told < chunks.size() && chunk_finished[chunks_told]) {
                functions_told += chunks[chunks_told++].size();
                hold.unlock();
                progress(functions_told, wanted.size());
                hold.lock();
            }
        };
        while (chunks_done < chunks.size()) {
            changed.wait_for(hold, std::chrono::seconds(1));
            tell_finished();
            if (progress_ && !watch.quiet && chunks_told < chunks.size()) {   // (between chunks: what the processes have noted)
                const std::size_t now = std::max(functions_told, noted());
                hold.unlock();
                progress(now, wanted.size());
                hold.lock();
            }
            hold.unlock();
            if (next.load() < chunks.size() && (static_cast<std::size_t>(slots.count()) > workers.threads.size() || slots.grow(idle_needed)))
                workers.threads.emplace_back(work);
            hold.lock();
        }
        tell_finished();
    }
    for (const std::exception_ptr& e : failed)
        if (e) std::rethrow_exception(e);
    // The blocks in address order. The chunks are, so each one's blocks are sorted on their own and nothing is held twice; if ever a block fell into
    // another chunk's addresses, all of them are sorted together.
    using Placed = std::pair<Va, std::string>;
    const auto placed_in = [](const std::string& text) {
        std::vector<Placed> blocks;
        for (const Block& b : scan_blocks(text)) blocks.emplace_back(b.va, text.substr(b.start, b.end - b.start));
        std::sort(blocks.begin(), blocks.end());
        return blocks;
    };
    const auto together = [](std::vector<Placed>& blocks) {
        std::string text;
        for (Placed& b : blocks) {
            text += b.second;
            std::string().swap(b.second);
        }
        return text;
    };
    NativeOutput result;
    std::vector<std::string> errs;
    std::optional<Va> last;
    bool apart = true;
    for (NativeOutput& p : parts) {
        std::vector<Placed> blocks;
        for (HeldText& held : p.parts) blocks = placed_in(held.take());   // (one, or none)
        if (!blocks.empty()) {
            apart = apart && (!last || *last < blocks.front().first);
            last = std::max(last.value_or(0), blocks.back().first);
        }
        result.parts.emplace_back(together(blocks));
        errs.push_back(std::move(p.err));
        result.whole = result.whole && p.whole;
    }
    if (!apart) {
        std::vector<Placed> blocks;
        for (HeldText& held : result.parts) std::ranges::move(placed_in(held.take()), std::back_inserter(blocks));
        std::sort(blocks.begin(), blocks.end());
        result.parts.assign(1, HeldText(together(blocks)));
    }
    result.err = internal::tail_bytes(joined(errs), 2000);
    return result;
}

namespace {

// the description's `bytes` lines name files; what the cache keys on is what the files hold, not where they are
std::string bytes_digest(std::map<std::string, std::string>& by_file, const std::string& path) {
    auto it = by_file.find(path);
    if (it == by_file.end()) it = by_file.emplace(path, base::cache::key({fs::read_file(fs::from_text(path))})).first;
    return it->second;
}

// the text of the description with each `bytes` line's file name replaced by the file's digest
std::string keyed_text(const std::string& description_text) {
    std::map<std::string, std::string> digests;
    std::string out;
    std::size_t at = 0;
    while (at < description_text.size()) {
        const std::size_t end = description_text.find('\n', at);
        const std::string_view line = std::string_view(description_text).substr(at, end == std::string::npos ? std::string::npos : end - at);
        bool replaced = false;
        if (line.starts_with("bytes\t")) {
            const std::size_t first = line.find('\t', 6);
            const std::string_view hex_part = line.substr(6, first == std::string_view::npos ? 0 : first - 6);
            if (first != std::string_view::npos && !hex_part.empty() && std::all_of(hex_part.begin(), hex_part.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; })) {
                const std::size_t second = line.find_first_of("\t\r\n", first + 1);
                if (second != std::string_view::npos && second > first + 1 && line[second] == '\t') {
                    out += line.substr(0, first + 1);
                    out += bytes_digest(digests, std::string(line.substr(first + 1, second - first - 1)));
                    out += line.substr(second);
                    replaced = true;
                }
            }
        }
        if (!replaced) out += line;
        if (end == std::string::npos) break;
        out += '\n';
        at = end + 1;
    }
    return out;
}

constexpr std::size_t kKeptWhole = 4 << 20;   // the most text of a run that is kept as a whole, beside each of its functions
constexpr std::string_view kBlockOfNothing = "/* decompile failed";
constexpr std::string_view kTooLong = "/* decompile failed: Flow exceeded maximum allowable instructions";

// A function's entry in the per-function cache (decompiled_fn): name, text, callees n, n x (name, line), placeholders. A key holds a
// few of them (fn_packed), one for each description the function was made from; one written before there were several is one.
using FnEntry = std::vector<std::string>;
constexpr std::string_view kPackedEntries = "\x1f" "entries";
constexpr std::string_view kEveryLine = "\x1f" "every line";   // (a callee standing for every function's and import's line: a failure's)
constexpr std::size_t kEntriesPerFunction = 4;

std::vector<FnEntry> fn_entries(const std::vector<std::string>& kept) {
    if (kept.empty() || kept[0] != kPackedEntries) return {kept};
    std::vector<FnEntry> out;
    std::size_t at = 1;
    const std::optional<std::size_t> count = kept.size() > 1 ? text::parse_int<std::size_t>(kept[1]) : std::nullopt;
    if (!count) return {};
    ++at;
    for (std::size_t n = 0; n < *count && at < kept.size(); ++n) {
        const std::optional<std::size_t> size = text::parse_int<std::size_t>(kept[at++]);
        if (!size || *size > kept.size() - at) return {};   // (cut short: none of it trusted)
        out.emplace_back(kept.begin() + static_cast<std::ptrdiff_t>(at), kept.begin() + static_cast<std::ptrdiff_t>(at + *size));
        at += *size;
    }
    return out;
}

std::vector<std::string> fn_packed(const std::vector<FnEntry>& entries) {
    if (entries.size() == 1) return entries[0];   // (as one was always written)
    std::vector<std::string> out{std::string(kPackedEntries), std::to_string(entries.size())};
    for (const FnEntry& e : entries) {
        out.push_back(std::to_string(e.size()));
        out.insert(out.end(), e.begin(), e.end());
    }
    return out;
}

// Whether the program fails a function the same way each time it is given the same description: the analysis's own errors and its
// budgets are (instructions, rule tests, memory: a function the governor stops for its memory fails again on its own -- NETDI's 82
// that the whole run's processes lost so all failed again when they were done by themselves, none was made); the clock is not
// (CB_FUNCTION_SECONDS: a busy machine is slower), nor, with threads set by hand, memory (the function holding the most of the
// process's stops: which one depends on what the others are doing).
bool failure_repeats(std::string_view text, bool one_thread) {
    if (text.find("over the time limit") != std::string_view::npos) return false;
    return one_thread || (text.find(" MB) in ") == std::string_view::npos && text.find("over the memory budget") == std::string_view::npos);
}

}  // namespace

void Decompiler::not_made(Va va, std::string_view name, std::string_view said) const {
    std::string_view why = said;
    if (why.starts_with(kBlockOfNothing)) why.remove_prefix(kBlockOfNothing.size());
    while (!why.empty() && (why.front() == ':' || why.front() == ' ')) why.remove_prefix(1);
    why = why.substr(0, why.find("*/"));
    std::string line;   // (what it said in several lines, in one)
    for (const std::string_view part : text::split(why, '\n')) {
        const std::string_view t = text::trim(part);
        if (t.empty() || t == "...") continue;
        if (!line.empty()) line += ' ';
        line += t;
    }
    const std::scoped_lock hold(not_made_lock_);
    not_made_[va] = {std::string(name), line.substr(0, 200)};
}

// The native program on a description as a whole (or on `only`). The description holds the module's bytes and every fact given
// with them, so what the program says of it is kept under its hash: a module is decompiled once.
Decompiler::Texts Decompiler::run_whole(const std::filesystem::path& description, std::span<const Va> only,
                                        std::optional<std::int64_t> max_instructions, bool l2, const Watch& watch) const {
    const std::string description_text = fs::read_text(description);
    std::string only_hex;
    for (const Va va : only) only_hex += (only_hex.empty() ? "" : "\x1f") + hex(va);
    base::cache::Cache* cache = context_.cache;
    std::string key;
    std::string err;
    std::vector<HeldText> pieces;   // (what the program wrote, in address order)
    bool had = false;
    if (cache != nullptr) {
        std::vector<base::cache::KeyPart> parts{kRevision, program_named(), language_stamp(), keyed_text(description_text), only_hex,
                                                max_instructions && *max_instructions ? std::to_string(*max_instructions) : std::string(), structs_for(description)};
        for (base::cache::KeyPart& p : l2_key(l2)) parts.push_back(std::move(p));
        key = base::cache::key(parts);
        if (const std::optional<Bytes> kept = cache->get("decompiled", key)) {
            const std::string all = text::sanitize_utf8(as_text(*kept));
            const std::size_t cut = all.find('\0');
            if (cut != std::string::npos) {
                pieces.emplace_back(all.substr(0, cut));
                err = all.substr(cut + 1);
                had = true;
            }
        }
    }
    const bool retried = !(max_instructions && *max_instructions);   // (one too long is tried again with room)
    // Functions longer than a wrong start would run, each on its own: from the moment its chunk says so, beside the chunks still to come (KERNEL32's
    // one took 13 seconds, after all the others were done), and after them where memory is little.
    struct Larges {
        std::mutex lock;
        std::counting_semaphore<> room{kLargeAtOnce};
        std::map<Va, std::future<Texts>> of;
    } larges;
    const auto try_with_room = [&](Va va, std::launch how) {
        const std::scoped_lock hold(larges.lock);
        if (larges.of.contains(va)) return;
        larges.of.emplace(va, std::async(how, [this, &larges, &description, va, l2] {
            larges.room.acquire();
            const std::unique_ptr<std::counting_semaphore<>, void (*)(std::counting_semaphore<>*)> back(&larges.room, [](auto* room) { room->release(); });
            const Va one[] = {va};
            return run_functions(description, one, kLargeInstructionLimit, l2, {.quiet = true, .made = {}});
        }));
    };
    if (!had) {
        Watch watched{.quiet = watch.quiet, .made = {}};
        if (retried && !parallel::little_memory())
            watched.made = [&](const std::string& piece) {
                for (const Block& b : scan_blocks(piece))
                    if (text::trim(std::string_view(piece).substr(b.body, b.end - b.body)).starts_with(kTooLong)) try_with_room(b.va, std::launch::async);
            };
        NativeOutput made = run_native(description, only, max_instructions, l2, watched);
        if (!made.whole) cut_short_ = true;
        pieces = std::move(made.parts);
        if (!made.out.empty()) pieces.emplace_back(std::move(made.out));
        err = std::move(made.err);
        std::size_t bytes = 0;
        for (const HeldText& piece : pieces) bytes += piece.size();
        // (a large one is not kept as a whole: run_functions keeps each function of it, and the whole again would be as much memory and disk once more)
        if (cache != nullptr && made.whole && bytes != 0 && bytes <= kKeptWhole) {
            std::string all;
            for (const HeldText& piece : pieces) all += piece.text();
            all += '\0';
            all += err;
            cache->put("decompiled", key, as_bytes(all));
        }
    }
    Texts result;
    std::vector<Va> large;
    for (HeldText& held : pieces) {
      const std::string piece = held.take();   // (let go once its functions are taken out)
      for (const Block& b : scan_blocks(piece)) {
        const std::string_view t = text::trim(std::string_view(piece).substr(b.body, b.end - b.body));
        if (t.starts_with(kTooLong)) large.push_back(b.va);
        if (t.empty() || t.starts_with(kBlockOfNothing)) {
            const bool repeats = failure_repeats(t, context_.settings.threads.empty() || context_.settings.threads == "1");
            if (!repeats) cut_short_ = true;
            not_made(b.va, b.name, t);
            if (!(retried && t.starts_with(kTooLong)) && repeats) result.failed.try_emplace(b.va, b.name);
            continue;
        }
        if (!result.texts.contains(b.name)) {
            result.texts.insert_or_assign(b.name, HeldText(std::string(t)));
            result.order.push_back(b.name);
            result.by_va[b.va] = b.name;
        }
      }
    }
    for (const auto& [va, name] : result.by_va) result.failed.erase(va);   // (made under another of its blocks)
    if (!large.empty() && retried) {   // longer than a wrong start would run: again, with room
        if (phase_) phase_("large");
        struct PhaseEnds {
            const std::function<void(std::string_view)>& phase;
            ~PhaseEnds() {
                if (phase) phase("");
            }
        } phase_ends{phase_};
        for (const Va va : large) try_with_room(va, parallel::little_memory() ? std::launch::deferred : std::launch::async);
        for (auto& [at, made] : larges.of) {
            const Texts more = made.get();
            for (const auto& [name, text] : more.texts) result.texts.insert_or_assign(name, text);
            for (const std::string& n : more.order)
                if (std::find(result.order.begin(), result.order.end(), n) == result.order.end()) result.order.push_back(n);
            const std::scoped_lock hold(not_made_lock_);
            for (const auto& [va, name] : more.by_va) {
                result.by_va[va] = name;
                not_made_.erase(va);   // (said to be too long, above)
            }
            for (const auto& [va, name] : more.failed) result.failed.try_emplace(va, name);   // (failed with room too: that is its answer)
        }
    }
    result.err = err;
    return result;
}

// Run the native program on a description. Works for any processor it has a language for; `only` limits it to those addresses.
// Each function's text is kept on its own with the lines of the description it was made from: its own line, the calls through
// pointers inside it, and the line of every function and import its text calls (or that there was none, for a `func_0x...` it
// calls). A function whose lines are all as they were is not decompiled again: a change to the description -- one function found
// to take its arguments off by hand -- has only the functions it touches made again.
Decompiler::Texts Decompiler::run_functions(const std::filesystem::path& description, std::span<const Va> only,
                                            std::optional<std::int64_t> max_instructions, bool l2, const Watch& watch) const {
    const std::string description_text = fs::read_text(description);
    std::map<Va, std::string> fn_line;
    std::map<std::string, std::string> name_line;
    std::vector<std::pair<Va, std::string>> o_lines;
    std::vector<std::string> base_lines;
    std::map<std::string, std::string> digests;
    for (const std::string_view ln : text::lines(description_text)) {
        const std::vector<std::string_view> p = text::split(ln, '\t');
        if (p[0] == "F" && p.size() > 2) {
            fn_line[hex_field(p[1], "function address")] = std::string(ln);
            name_line[std::string(p[2])] = std::string(ln);
            if (p.size() > 4 && p[4] == "inline") base_lines.emplace_back(ln);   // (shown inside its callers, whose text does not name it: every function's)
        } else if (p[0] == "X" && p.size() > 2) {
            name_line[std::string(p[2])] = std::string(ln);
            base_lines.emplace_back(ln);   // (an import: every caller's as well)
        } else if (p[0] == "O" && p.size() > 2) {
            o_lines.emplace_back(hex_field(p[1], "call address"), std::string(ln));
        } else if (p[0] == "bytes" && p.size() > 2) {
            base_lines.push_back("bytes\t" + std::string(p[1]) + "\t" + bytes_digest(digests, std::string(p[2])));
        } else {
            base_lines.emplace_back(ln);
        }
    }
    if (fn_line.empty()) return run_whole(description, only, max_instructions, l2, watch);
    base::cache::Cache* cache = context_.cache;
    std::string common;
    if (cache != nullptr) {
        std::vector<base::cache::KeyPart> parts{kRevision, program_named(), language_stamp(), base_lines,
                                                max_instructions && *max_instructions ? std::to_string(*max_instructions) : std::string(), structs_for(description)};
        for (base::cache::KeyPart& p : l2_key(l2)) parts.push_back(std::move(p));   // (with the L2 notes: another text)
        common = base::cache::key(parts);
    }
    std::vector<Va> starts;
    for (const auto& kv : fn_line) starts.push_back(kv.first);   // (sorted: a map)
    // The lines of the calls through pointers a function holds: those at an address from its start to the next function's (in the
    // same 64K) -- or the end of its 64K.
    auto own = [&](Va va) {
        const auto it = std::upper_bound(starts.begin(), starts.end(), va);
        const Va end = (it != starts.end() && (*it >> 16) == (va >> 16)) ? *it : ((va >> 16) + 1) << 16;
        std::vector<std::string> lines;
        for (const auto& [site, ln] : o_lines)
            if (va <= site && site < end) lines.push_back(ln);
        return lines;
    };
    auto entry_key = [&](Va va) { return base::cache::key({common, fn_line.at(va), own(va)}); };
    std::vector<Va> wanted;
    if (!only.empty()) {
        wanted.assign(only.begin(), only.end());
        std::sort(wanted.begin(), wanted.end());
    } else {
        wanted = starts;
    }
    // A function that failed was made with every function's and import's line as they were (which of them it reached is not known)
    std::optional<std::string> every_line;
    auto all_lines = [&]() -> const std::string& {
        if (!every_line) {
            std::vector<std::string> lines;
            for (const auto& [name, line] : name_line) lines.push_back(line);
            every_line = base::cache::key({lines});
        }
        return *every_line;
    };
    // What a text says of the addresses it uses as data still holds: `_sub_00108D` is a word where a function starts (none does now: another text), and
    // `pcRambfeb108d` one where none does. (VERSION's thunks call through a word that was taken for a function once: they kept its name.)
    auto data_holds = [&](std::string_view text) {
        for (std::size_t i = 0; i < text.size();) {
            if (!is_word_char(text[i])) {
                ++i;
                continue;
            }
            std::size_t j = i;
            while (j < text.size() && is_word_char(text[j])) ++j;
            const std::string_view word = text.substr(i, j - i);
            i = j;
            const std::string_view bare = word.starts_with('_') ? word.substr(1) : word;
            if (bare.starts_with("sub_") && bare.size() == 10 && bare.find('_', 4) == std::string_view::npos && !name_line.contains(std::string(bare))) return false;
            const std::size_t ram = word.find("Ram");
            if (ram == std::string_view::npos || ram > 4 || word.size() != ram + 11) continue;
            if (const auto at = text::parse_int<std::int64_t>(word.substr(ram + 3), 16); at && fn_line.contains(*at)) return false;
        }
        return true;
    };
    // an entry: name, text (none: the function failed, as it does each time), then the callees it was made with (name, line) and the
    // placeholders it showed. Is it one for the description of now?
    auto entry_holds = [&](const std::vector<std::string>& e) {
        if (e.size() < 3) return false;
        const std::size_t deps = static_cast<std::size_t>(decimal_field(e[2], "cache entry"));
        bool ok = e.size() >= 3 + 2 * deps;
        for (std::size_t i = 0; ok && i < deps; ++i) {
            if (e[3 + 2 * i] == kEveryLine) {
                ok = e[4 + 2 * i] == all_lines();
                continue;
            }
            const auto it = name_line.find(e[3 + 2 * i]);
            ok = it != name_line.end() && it->second == e[4 + 2 * i];
        }
        for (std::size_t i = 3 + 2 * deps; ok && i < e.size(); ++i) {   // (a function that was not there then must not be there now)
            const std::optional<std::int64_t> unknown = text::parse_int<std::int64_t>(e[i], 16);
            ok = unknown && !fn_line.contains(*unknown);
        }
        return ok && data_holds(e[1]);
    };
    struct Reused {
        std::string name;
        HeldText text;
    };
    std::map<Va, Reused> reused;
    std::map<Va, std::vector<FnEntry>> kept_entries;   // (each miss's entries as they were: the new one goes beside them)
    std::vector<Va> misses;
    for (const Va va : wanted) {
        if (!fn_line.contains(va) || cache == nullptr) {
            misses.push_back(va);
            continue;
        }
        // its entries: one for each description it was made from (a later round of the module states a callee's arguments, and the
        // next build asks for the first round's text again)
        const std::optional<std::vector<std::string>> had = cache->value<std::vector<std::string>>("decompiled_fn", entry_key(va));
        std::vector<FnEntry> entries = had ? fn_entries(*had) : std::vector<FnEntry>();
        const auto hit = std::find_if(entries.begin(), entries.end(), entry_holds);
        if (hit != entries.end()) {
            reused[va] = Reused{(*hit)[0], HeldText(std::move((*hit)[1]))};
        } else {
            misses.push_back(va);
            kept_entries[va] = std::move(entries);
        }
    }
    Texts out;
    if (!misses.empty()) {
        const bool whole_set = !only.empty() || misses.size() < starts.size();
        out = run_whole(description, whole_set ? std::span<const Va>(misses) : std::span<const Va>(), max_instructions, l2, watch);
    }
    // (kept beside the entries it has for other descriptions, the newest first; one for the same lines is this one again)
    auto keep = [&](Va va, FnEntry entry) {
        std::vector<FnEntry> entries{entry};
        for (FnEntry& other : kept_entries[va]) {
            const bool same = other.size() == entry.size() && other[0] == entry[0] && std::equal(other.begin() + 2, other.end(), entry.begin() + 2);
            if (!same && entries.size() < kEntriesPerFunction) entries.push_back(std::move(other));
        }
        cache->keep("decompiled_fn", entry_key(va), fn_packed(entries));
    };
    // (a failed one's entry has what was said of it beside its name)
    const auto why_failed = [&](Va va) {
        const std::scoped_lock hold(not_made_lock_);
        const auto it = not_made_.find(va);
        return it == not_made_.end() ? std::string() : it->second.why;
    };
    if (cache != nullptr) {
        const base::cache::Cache::Together one_go(*cache, "decompiled_fn");
        for (const auto& [va, name] : out.failed)   // (it fails each time: not tried again on these lines)
            if (fn_line.contains(va) && !out.by_va.contains(va)) keep(va, FnEntry{name + "\t" + why_failed(va), "", "1", std::string(kEveryLine), all_lines()});
        for (const auto& [va, name] : out.by_va) {   // (kept for the next time, with their lines)
            if (!fn_line.contains(va)) continue;
            const std::string text = out.texts.at(name).text();
            std::vector<std::string> entry{name, text, ""};
            std::set<std::string> seen;
            for (std::size_t i = 0; i < text.size();) {
                if (!is_word_char(text[i])) {
                    ++i;
                    continue;
                }
                std::size_t j = i;
                while (j < text.size() && is_word_char(text[j])) ++j;
                const std::string word = text.substr(i, j - i);
                std::size_t k = j;
                while (k < text.size() && text::is_space(text[k])) ++k;
                const bool identifier = !(word[0] >= '0' && word[0] <= '9');
                if (identifier && k < text.size() && text[k] == '(' && word != name && !seen.contains(word)) {
                    const auto line = name_line.find(word);
                    if (line != name_line.end()) {
                        seen.insert(word);
                        entry.push_back(word);
                        entry.push_back(line->second);
                    }
                }
                i = j;
            }
            entry[2] = std::to_string(seen.size());
            for (const internal::Placeholder& p : internal::find_placeholders(text)) entry.push_back(p.digits);
            keep(va, std::move(entry));
        }
    }
    for (auto& [va, r] : reused) {
        if (r.text.empty()) {   // (failed, as it did then)
            const std::string name = r.name.substr(0, r.name.find('\t'));
            out.failed[va] = name;
            not_made(va, name, std::string_view(r.name).substr(std::min(name.size() + 1, r.name.size())));
            continue;
        }
        out.texts.insert_or_assign(r.name, std::move(r.text));
        out.by_va[va] = r.name;
    }
    out.order.clear();
    for (const auto& [va, name] : out.by_va) out.order.push_back(name);
    {
        const std::scoped_lock hold(not_made_lock_);
        for (const auto& [va, name] : out.by_va) not_made_.erase(va);
    }
    return out;
}

// ---- run() ------------------------------------------------------------------------------------------------------------------

void Decompiler::declare_kinds() {
    std::call_once(kinds_once_, [this] {
        if (context_.cache == nullptr) return;
        // (the kinds this makes: results of another revision, program or language files are not asked for again)
        const Generation g = generation();
        const std::string generation_text = base::cache::key({std::to_string(g.revision), g.program, g.languages});
        context_.cache->declare_kind("decompiled", {.scope = base::cache::Scope::State, .generation = generation_text});
        context_.cache->declare_kind("decompiled_source", {.scope = base::cache::Scope::State, .generation = generation_text});
        context_.cache->declare_kind("decompiled_fn", {.scope = base::cache::Scope::State, .generation = generation_text});
        // (these depend on the compiler of the machine alone, which their keys name)
        context_.cache->declare_kind("cpp_tiers", {.scope = base::cache::Scope::State, .generation = "1"});
        context_.cache->declare_kind("visual_studio", {.scope = base::cache::Scope::State, .generation = "1"});
    });
}

namespace {

// CB_L2_OPEN's lines for a function: how many reads and writes it has, then one for each its L2 leaves open -- what is open, and the node.
std::string open_accesses(std::string_view module, std::string_view name, const ir::Node& tree) {
    const translate::l2::MemoryFacts facts = translate::l2::memory_facts(&tree);
    std::string out = std::format("{}\t{}\tall\t{}\t{}\n", module, name, facts.reads, facts.writes);
    for (const translate::l2::OpenAccess& o : facts.open)
        out += std::format("{}\t{}\t{}\t{}\t{}\n", module, name, translate::l2::to_text(o.open), o.write ? "write" : "read",
                           translate::l2::to_json(*o.node).dump().substr(0, 600));
    return out;
}

}  // namespace

Run Decompiler::run(const std::filesystem::path& description, std::span<const Va> only, const RunOptions& options) {
    declare_kinds();
    const bool l2 = options.l2.value_or(context_.policy.c_from_l2);
    Texts made = run_functions(description, only, options.max_instructions, l2);
    // (what follows is this process's fullest moment, and after so many functions the workers hold 50 to 100 MB each: another starts in a moment)
    constexpr std::size_t kManyFunctions = 200;
    if (parallel::little_memory() && made.texts.size() >= kManyFunctions) kernel_workers::end_idle();
    std::optional<c_text::SegmentImages> images;
    if (l2 && context_.policy.tree_images()) images = images_in_description(description);
    Run out;
    out.arena = trees_home();
    out.order = std::move(made.order);
    out.by_va = std::move(made.by_va);
    out.stderr_text = std::move(made.err);
    const std::optional<std::filesystem::path> open_file = env::path("CB_L2_OPEN");
    std::string open_lines;
    for (auto& [name, printed] : made.texts) {
        const std::string whole = printed.take();   // (its document as text is let go once it is a tree)
        ParsedNotes parsed = parse_notes(whole);
        FunctionNotes notes = std::move(parsed.notes);
        Arena passing;   // (of a document that is not kept)
        if (parsed.l2 && options.pack_trees) {
            out.packed.insert_or_assign(name, formats::deflate::compress(as_bytes(parsed.l2_text), 1));
        } else if (parsed.l2 && options.keep_trees) {
            std::lock_guard<std::mutex> hold(arena_lock_);
            notes.l2 = translate::l2::from_json(*arena_, *parsed.l2);
        } else if (parsed.l2) {
            notes.l2 = translate::l2::from_json(passing, *parsed.l2);
        }
        if (open_file && parsed.l2) {
            const translate::ir::Node* tree = notes.l2 != nullptr ? notes.l2 : translate::l2::from_json(passing, *parsed.l2);
            open_lines += open_accesses(fs::to_text(description.parent_path().filename()), name, *tree);
        }
        parsed.l2.reset();
        notes.l2_exact_json = std::move(parsed.l2_exact);
        std::string text = std::move(parsed.text);
        if (l2 && options.write) text = c_from_l2(text, notes, images, nullptr).value_or(text);
        if (options.each) options.each(name, text, notes);
        if (!options.keep_trees) {
            notes.l2 = nullptr;
            notes.l2_exact_json.reset();
        }
        out.notes.insert_or_assign(name, std::move(notes));
        out.texts.insert_or_assign(name, std::move(text));
    }
    if (open_file && !open_lines.empty()) fs::append_file(*open_file, as_bytes(open_lines));
    return out;
}

// ---- a function's C from its L2 document -------------------------------------------------------------------------------------

// A function's C written by the C back end from its L2 document in place of the C the decompiler printed (`text`). Without a
// document, or one the back end declines, the printed C stays. With `images` ({segment: code}; tree_images) a 16-bit function's tree
// is first given the passes that read its instructions: with CB_ASM_BLOCKS its interrupts made the _asm blocks its instructions
// say; with CB_FRAME16=1 its locals laid out as the original's frame and its statements shaped as C 8 writes them (frame16,
// shape16) -- once: notes.l2 is the document so made (the module's L2 tree is made of them), notes.placed says it is. `module`:
// what the module says of the function, for the back end's passes that need it, and where the back end puts what it reports.
std::optional<std::string> Decompiler::c_from_l2(const std::optional<std::string>& text, FunctionNotes& notes,
                                                 const std::optional<c_text::SegmentImages>& images, c_text::ModuleFacts* module) {
    if (notes.l2 == nullptr) return text;
    const auto* segment_origin = notes.l2->origin ? std::get_if<ir::OriginSegment>(notes.l2->origin.get()) : nullptr;
    if (images && !images->empty() && segment_origin != nullptr && images->contains(segment_origin->segment) && !notes.placed) {
        const Bytes& code = images->at(segment_origin->segment);
        const auto offset = static_cast<std::uint32_t>(segment_origin->offset);
        if (context_.policy.asm_blocks || context_.policy.frame16) {
            Json doc = notes.l2_exact_json ? json::parse(*notes.l2_exact_json) : translate::l2::to_json(*notes.l2);
            if (context_.policy.asm_blocks) asm_blocks::place(doc, code, offset, static_cast<std::uint32_t>(code.size()));
            if (context_.policy.frame16) {   // (and its locals as the frame had them)
                frame16::lay_out(doc, code, offset, static_cast<std::uint32_t>(code.size()));
                shape16::reshape(doc, code);
            }
            std::lock_guard<std::mutex> hold(arena_lock_);
            notes.l2 = translate::l2::from_json(*arena_, doc);
        }
        notes.placed = true;
    }
    static const std::vector<std::string> kMoved = [] {
        const auto passes = translate::backends::c::moved_passes();
        return std::vector<std::string>(passes.begin(), passes.end());
    }();
    const nl2::Library& lib = library();
    std::string body;
    // (a 32-bit or PowerPC function, and one written without a module's facts: the C back end reads its tree as it is, and no document is made)
    const bool as_it_is = !notes.l2_exact_json && (module == nullptr || module->path == c_text::ModuleFacts::Path::Flat32 || module->path == c_text::ModuleFacts::Path::PowerPc);
    try {
        if (as_it_is && module == nullptr) {
            body = lib.function(*notes.l2, kMoved);
            notes.from_l2 = true;
            return "\n" + body;
        }
        if (as_it_is) {
            translate::ctree::Left left;
            body = lib.function(*notes.l2, kMoved, c_text::given_of(*module), &left);
            c_text::apply_left(*module, std::move(left));
            notes.from_l2 = true;
            return "\n" + body;
        }
        Json doc = notes.l2_exact_json ? json::parse(*notes.l2_exact_json) : translate::l2::to_json(*notes.l2);   // (its far pointers: L2's types say which)
        if (module != nullptr && module->ds_globals) {   // (the data segment's globals by name, a far pointer held to one first its place)
            globals16::fold_pointers(doc);
            globals16::name(doc, *module->ds_globals);
        }
        if (module != nullptr && module->ds_arrays) globals16::name_tables(doc, *module->ds_arrays, module->ds_size);   // (... and its arrays)
        if (module != nullptr && module->path == c_text::ModuleFacts::Path::Win16)   // (far pointers passed as two words: one parameter)
            farptr16::merge_parameters(doc, module->sdk_declared.get(), module->called_inside.get());
        if (module != nullptr && module->pascal_calls) calls16::order(doc, *module->pascal_calls, &module->pascal_misfits, module->constant_names.get(), &module->constants_named);   // (Windows' functions called in the SDK's order)
        if (module != nullptr && module->ds_globals && module->ds_size > 0 && module->pascal_calls) {   // (a far address of the data segment: its global)
            std::set<std::string> prototyped;
            for (const auto& [symbol, sig] : *module->pascal_calls) prototyped.insert(symbol);
            globals16::name_addresses(doc, *module->ds_globals, module->ds_arrays ? *module->ds_arrays : globals16::Arrays(), module->ds_size, prototyped, module->data_bytes_named);
        }
        if (module != nullptr && module->path == c_text::ModuleFacts::Path::Win16) farptr16::join(doc);   // (far pointers put together again, as the pointers)
        if (module != nullptr && module->structs && module->import_names)   // (the structures behind the module's tables, by their fields)
            structs16::name(doc, *module->import_names, *module->structs);
        if (module != nullptr && module->result_names && doc.contains("sym") && doc["sym"].is_object()) {   // (its results by the header's names)
            const std::string self = doc["sym"].value("name", std::string());
            const auto& of = *module->result_names;
            calls16::name_results(doc, [&](std::int64_t v) { return of(self, v); }, &module->constants_named);
        }
        if (module != nullptr && module->import_names) module->local_names = locals16::plan(doc, *module->import_names, module->param_types.get());   // (its locals by what they hold: for the source form)
        if (module != nullptr && module->result_types) module->local_types = locals16::types(doc, *module->result_types, module->param_types.get());   // (... and their SDK types)
        if (module != nullptr && module->path == c_text::ModuleFacts::Path::Flat32) {
            // (a 32-bit module: its facts given typed, the module-wide parts shared, not copied)
            translate::ctree::Left left;
            body = lib.function(doc, kMoved, c_text::given_of(*module), &left);
            c_text::apply_left(*module, std::move(left));
        } else if (module != nullptr) {
            const bool win16 = module->path == c_text::ModuleFacts::Path::Win16;
            // (CB_L2CC_MEASURE=1: the tree written from kept, with what the back end wrote otherwise than it spells it, for a build
            // that compiles it again through L2 -- build/l2cc/measure.hpp. Nothing written changes.)
            static const bool keep_written = env::flag("CB_L2CC_MEASURE");
            std::vector<nl2::Handed> handed;
            translate::ctree::Left left;
            try {
                body = lib.function(doc, kMoved, c_text::given_of(*module), &left, keep_written && win16 ? &handed : nullptr);
            } catch (...) {
                if (win16) module->left = true;   // (the 16-bit path's flags() reads the facts it was given)
                throw;
            }
            c_text::apply_left(*module, std::move(left));
            if (win16) module->left = true;
            if (keep_written && win16) {
                auto written = std::make_shared<nl2::Written>();
                written->arena = std::make_shared<Arena>();
                written->tree = translate::l2::from_json(*written->arena, doc);
                written->handed = std::move(handed);
                notes.written = std::move(written);
            }
        } else {
            body = lib.function(doc, kMoved);
        }
    } catch (const nl2::LibraryError& e) {
        const std::string& kind = e.type();
        if (kind == "Decline") {   // (what C has no way to write: a 32-bit program's source files list the function, with the reason)
            const auto* at = notes.l2->origin ? std::get_if<ir::OriginVa>(notes.l2->origin.get()) : nullptr;
            const auto* method = ir::get<ir::MethodDecl>(notes.l2);
            if (module != nullptr && module->path == c_text::ModuleFacts::Path::Flat32 && at != nullptr && method != nullptr && method->sym != nullptr)
                not_made(static_cast<Va>(at->va), method->sym->name, std::string("C cannot say it: ") + e.what());
            return text;
        }
        if (kind == nl2::fault::bad_value || kind == nl2::fault::missing) {   // a document the back end could not read: the printed C stays, and says so
            notes.l2_fallback = std::format("{}: {}", kind, e.what());
            log::warn(std::format("c_from_l2: the C back end could not read the document ({}); the printed C stays", notes.l2_fallback));
            return text;
        }
        throw;
    }
    notes.from_l2 = true;
    return "\n" + body;
}

}  // namespace cb::decompile::decompiler

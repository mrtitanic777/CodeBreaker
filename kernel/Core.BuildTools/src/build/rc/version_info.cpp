// VERSIONINFO.
#include <array>
#include <string_view>

#include "build/rc/data.hpp"
#include "build/rc/statements.hpp"

namespace cb::build::rc {
namespace {

// The fixed part, field by field.
enum Field : std::uint8_t { Signature, StructureVersion, FileHigh, FileLow, ProductHigh, ProductLow, FlagsMask, Flags, System, Type, SubType, DateHigh, DateLow, FieldCount };

struct NumberField {
    std::string_view word;
    Field field;
};
constexpr std::array<NumberField, 5> kNumberFields{
    {{"FILEFLAGSMASK", FlagsMask}, {"FILEFLAGS", Flags}, {"FILEOS", System}, {"FILETYPE", Type}, {"FILESUBTYPE", SubType}}};

class VersionInfo {
public:
    explicit VersionInfo(Reader& in) : in_(in), is_32_(in.options().is_32), out_(in.options()) {}

    Bytes run() {
        const std::array<std::uint32_t, FieldCount> fields = this->fields();
        const std::size_t start = block_start(FieldCount * 4, 0);
        out_.text("VS_VERSION_INFO");
        out_.align();
        for (const std::uint32_t f : fields) out_.u32(f);
        blocks();
        out_.set16(start, static_cast<std::uint32_t>(out_.size() - start));
        return out_.take();
    }

private:
    std::array<std::uint32_t, FieldCount> fields();
    // The lengths of a block, whose own is not known yet.
    std::size_t block_start(std::uint32_t value_size, std::uint32_t is_text) {
        const std::size_t start = out_.size();
        out_.u16(0);
        out_.u16(value_size);
        if (is_32_) out_.u16(is_text);
        return start;
    }
    void blocks();
    void value(std::size_t start);

    Reader& in_;
    bool is_32_;
    Data out_;
};

std::array<std::uint32_t, FieldCount> VersionInfo::fields() {
    std::array<std::uint32_t, FieldCount> all{};
    all[Signature] = 0xFEEF04BD;
    all[StructureVersion] = 0x00010000;
    while (!in_.skip_begin()) {
        const bool is_file = in_.skip_word("FILEVERSION");
        if (is_file || in_.skip_word("PRODUCTVERSION")) {
            std::array<std::uint32_t, 4> words{};
            std::size_t count = 0;
            do words[count++] = in_.word_number(Say::VersionWords);
            while (count < words.size() && in_.skip_comma());
            all[is_file ? FileHigh : ProductHigh] = words[0] << 16 | words[1];
            all[is_file ? FileLow : ProductLow] = words[2] << 16 | words[3];
            continue;
        }
        const NumberField* found = nullptr;
        for (const NumberField& f : kNumberFields)
            if (found == nullptr && in_.skip_word(f.word)) found = &f;
        if (found == nullptr) in_.stop_here(Say::VersionField);
        all[found->field] = in_.expression(Say::VersionNumber).value;
    }
    return all;
}

// The BLOCKs and VALUEs up to END. Each begins at a place that 4 divides; the blanks before it are its parent's.
void VersionInfo::blocks() {
    while (!in_.skip_block_end()) {
        out_.align();
        const bool is_block = in_.skip_word("BLOCK");
        if (!is_block && !in_.skip_word("VALUE")) in_.stop_here(Say::VersionStatement);
        const std::size_t start = block_start(0, 1);
        out_.text(in_.text(Say::VersionKey));
        if (is_block) {
            out_.align();
            if (!in_.skip_begin()) in_.stop_here(Say::BeginInVersion);
            blocks();
        } else {
            value(start);
        }
        out_.set16(start, static_cast<std::uint32_t>(out_.size() - start));
    }
}

void VersionInfo::value(std::size_t start) {
    if (is_32_) {
        if (in_.skip_comma() || !in_.at_text()) out_.align();
    } else {
        out_.align();
        in_.skip_comma();
    }
    std::size_t size = 0;           // in 32 bits texts count in characters
    bool has_numbers = false, is_behind_text = false, has_comma = true;
    for (;; has_comma = in_.skip_comma()) {
        if (in_.at_text()) {
            const Text t = in_.text();
            if (is_32_) {
                if (t.size() == 0 || (t.is_wide ? t.wide[0] == 0 : t.narrow[0] == 0)) continue;     // (one that ends at once is none)
                if (is_behind_text && !has_comma) out_.remove_last(2);
                out_.text(t);
                size += (t.is_wide ? t.size() : t.characters(in_.options().code_page).size()) + 1;
                is_behind_text = true;
            } else {
                out_.raw(t);
                size += t.size();
            }
        } else if (in_.at_number()) {
            const Number n = in_.expression();
            out_.value(n);
            size += n.is_long ? 4 : 2;
            has_numbers = true;
            is_behind_text = false;
        } else if (!in_.skip_comma()) {
            break;
        }
    }
    if (!in_.at_block_end() && !in_.at_word("VALUE") && !in_.at_word("BLOCK")) in_.stop_here(Say::VersionValue);
    out_.set16(start + 2, static_cast<std::uint32_t>(size));
    if (is_32_ && has_numbers) out_.set16(start + 4, 0);
}

}  // namespace

Bytes version_info(Reader& in) { return VersionInfo(in).run(); }

}  // namespace cb::build::rc

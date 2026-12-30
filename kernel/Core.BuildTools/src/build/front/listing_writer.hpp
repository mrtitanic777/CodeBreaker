// What the two forms of a listing have in common: lines with columns, the source's lines, and data.
#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "build/front/listing.hpp"

namespace cb::build::front {

class ListingWriter {
public:
    ListingWriter(const ListedModule& module, const ListingText& text) : module_(module), object_(module.object()), notes_(module.notes()), text_(text) {}
    virtual ~ListingWriter() = default;
    ListingWriter(const ListingWriter&) = delete;
    ListingWriter& operator=(const ListingWriter&) = delete;

protected:
    using Section = ObjectFile::Section;
    using Symbol = ObjectFile::Symbol;
    using Reference = ObjectFile::Reference;
    using Item = ListedModule::Item;
    using Value = ListingNotes::Value;

    void line(std::string_view s) { (out_ += s) += '\n'; }

    // `s` and tabs up to a column; one at least, when `s` is beyond it.
    static std::string up_to(std::string s, int column);
    // 0ffH: a digit first, so that it is a number.
    static std::string hex(std::uint64_t v);
    static std::string hex(std::uint64_t v, int digits);
    static bool all_are(std::span<const std::uint8_t> bytes, std::uint8_t what);

    // The data of [begin, end) of a section.
    void data(int section, std::uint32_t begin, std::uint32_t end);
    // Each of these writes a line; `name` is what it defines, or empty.
    virtual void put_value(const std::string& name, const char* directive, const std::string& value, const std::string& comment) = 0;
    virtual void put_text(const std::string& name, std::span<const std::uint8_t> bytes) = 0;
    virtual void put_nothing(const std::string& name, std::uint32_t size) = 0;         // zeros
    virtual void put_room(const std::string& name, std::uint32_t size) = 0;            // without a value
    virtual std::string address(int section, const Reference& r) const = 0;            // as a first value
    virtual std::string real_comment(double v, int size) const = 0;
    // A text in pieces: each a line's worth of what DB takes.
    static std::vector<std::string> text_pieces(std::span<const std::uint8_t> bytes, std::size_t width, std::string_view before_text, std::string_view before_number);

    static const char* directive(std::uint32_t size);          // DB, DW, DD, DQ; null: none of this size
    static std::string_view size_name(int size);               // BYTE, WORD ...; empty: none

    // The lines [first, last] of a source file.
    std::vector<std::string_view> source_lines(std::uint32_t file, std::uint32_t first, std::uint32_t last);

    const ListedModule& module_;
    const ObjectFile& object_;
    const ListingNotes& notes_;
    const ListingText& text_;
    std::string out_;

private:
    struct Source {
        std::string text;
        std::vector<std::string_view> lines;
    };
    std::map<std::uint32_t, Source> sources_;
};

}  // namespace cb::build::front

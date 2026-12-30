#include "build/front/listing_writer.hpp"

#include <algorithm>
#include <bit>
#include <format>
#include <utility>

namespace cb::build::front {

std::string ListingWriter::up_to(std::string s, int column) {
    constexpr int kTab = 8;
    int at = 0;
    for (const char c : s) at = c == '\t' ? at / kTab * kTab + kTab : c == '\n' ? 0 : at + 1;
    if (at >= column) return s + ' ';
    for (; at < column; at = at / kTab * kTab + kTab) s += '\t';
    return s;
}

std::string ListingWriter::hex(std::uint64_t v) { return std::format("0{:x}H", v); }
std::string ListingWriter::hex(std::uint64_t v, int digits) { return std::format("{:0{}x}H", v, digits); }

bool ListingWriter::all_are(std::span<const std::uint8_t> bytes, std::uint8_t what) {
    return std::ranges::all_of(bytes, [&](std::uint8_t b) { return b == what; });
}

const char* ListingWriter::directive(std::uint32_t size) {
    switch (size) {
    case 1: return "DB";
    case 2: return "DW";
    case 4: return "DD";
    case 8: return "DQ";
    default: return nullptr;
    }
}

std::string_view ListingWriter::size_name(int size) {
    switch (size) {
    case 1: return "BYTE";
    case 2: return "WORD";
    case 4: return "DWORD";
    case 6: return "FWORD";
    case 8: return "QWORD";
    case 10: return "TBYTE";
    default: return {};
    }
}

std::vector<std::string> ListingWriter::text_pieces(std::span<const std::uint8_t> bytes, std::size_t width, std::string_view before_text, std::string_view before_number) {
    std::vector<std::string> pieces;
    std::string piece;
    std::size_t used = 0;
    bool is_open = false;
    const auto close = [&] {
        if (std::exchange(is_open, false)) piece += '\'';
    };
    for (const std::uint8_t b : bytes) {
        if (used >= width) {
            close();
            pieces.push_back(std::exchange(piece, {}));
            used = 0;
        }
        if (b >= 0x20 && b < 0x7F) {
            if (!is_open) {
                if (!piece.empty()) (piece += ',') += before_text;
                piece += '\'';
                is_open = true;
            }
            piece += static_cast<char>(b);
            if (b == '\'') piece += '\'';       // (one of them in a text is written twice)
            ++used;
        } else {
            constexpr std::size_t kNumber = 5;
            close();
            if (!piece.empty()) (piece += ',') += before_number;
            piece += std::format("0{:0{}x}H", b, b < 0x10 ? 1 : 2);
            used += kNumber;
        }
    }
    close();
    if (!piece.empty()) pieces.push_back(std::move(piece));
    return pieces;
}

void ListingWriter::data(int section, std::uint32_t begin, std::uint32_t end) {
    const Section& in = object_.sections[static_cast<std::size_t>(section)];
    static const std::map<std::uint32_t, Value> kNone;
    const auto& values = static_cast<std::size_t>(section) < notes_.values.size() ? notes_.values[static_cast<std::size_t>(section)] : kNone;
    for (std::uint32_t at = begin; at < end;) {
        std::vector<std::string> names;
        for (const int s : module_.symbols_at(section, at)) names.push_back(object_.symbols[static_cast<std::size_t>(s)].name);
        if (const std::string* const label = module_.label_at(section, at)) names.push_back(*label);
        // (several names of one place: a label for each but the last)
        for (std::size_t i = 0; i + 1 < names.size(); ++i) line(names[i] + "\tLABEL\tBYTE");
        const std::string name = names.empty() ? "" : names.back();
        const std::uint32_t next = module_.next_name(section, at, end);
        if (in.kind == Section::Kind::Zero) {
            put_room(name, next - at);
            at = next;
            continue;
        }
        const std::span<const std::uint8_t> bytes(in.bytes);
        if (const Reference* const r = module_.reference(section, at)) {
            const int width = ListedModule::width_of(*r);
            put_value(name, directive(static_cast<std::uint32_t>(width)), address(section, *r), {});
            at += static_cast<std::uint32_t>(width);
            continue;
        }
        const auto value = values.find(at);
        if (value != values.end() && value->second.size != 0 && at + value->second.size <= next) {
            const auto [kind, size] = value->second;
            const std::span<const std::uint8_t> those = bytes.subspan(at, size);
            std::uint64_t number = 0;
            for (std::uint32_t i = 0; i < std::min(size, 8U); ++i) number |= static_cast<std::uint64_t>(those[i]) << 8 * i;
            const char* const d = directive(size);
            if (kind == Value::Kind::Text) {
                put_text(name, those);
            } else if (kind == Value::Kind::Real && size == 4) {
                put_value(name, d, std::format("0{:08x}r", number), real_comment(std::bit_cast<float>(static_cast<std::uint32_t>(number)), 4));
            } else if (kind == Value::Kind::Real && size == 8) {
                put_value(name, d, std::format("0{:016x}r", number), real_comment(std::bit_cast<double>(number), 8));
            } else if (d != nullptr) {
                put_value(name, d, size == 1 && number >= 0x10 ? std::format("0{:02x}H", number) : hex(number), {});
            } else {
                for (std::uint32_t i = 0; i < size; ++i) put_value(i == 0 ? name : "", "DB", hex(those[i]), {});
            }
            at += size;
            continue;
        }
        // Up to the next thing that is known: nothing but zeros, or bytes nobody told of.
        std::uint32_t to = next;
        if (const auto other = values.upper_bound(at); other != values.end()) to = std::min(to, other->first);
        if (const auto other = module_.references(section).upper_bound(at); other != module_.references(section).end()) to = std::min(to, other->first);
        if (all_are(bytes.subspan(at, to - at), 0)) put_nothing(name, to - at);
        else for (std::uint32_t i = at; i < to; ++i) put_value(i == at ? name : "", "DB", hex(bytes[i]), {});
        at = to;
    }
}

std::vector<std::string_view> ListingWriter::source_lines(std::uint32_t file, std::uint32_t first, std::uint32_t last) {
    const auto [known, is_new] = sources_.try_emplace(file);
    Source& s = known->second;
    if (is_new && text_.read) {
        s.text = text_.read(notes_.files.at(file)).value_or("");
        std::string_view rest = s.text;
        while (!rest.empty()) {
            const std::size_t end = rest.find('\n');
            std::string_view one = rest.substr(0, end);
            if (one.ends_with('\r')) one.remove_suffix(1);
            s.lines.push_back(one);
            rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
        }
    }
    std::vector<std::string_view> out;
    for (std::uint32_t n = std::max(first, 1U); n <= last; ++n) out.push_back(n <= s.lines.size() ? s.lines[n - 1] : std::string_view{});
    return out;
}

}  // namespace cb::build::front

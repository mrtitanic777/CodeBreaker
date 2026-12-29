// The librarian for 16-bit programs, whose libraries hold object files in Intel's format: a header, the modules, each on a page of its own, and a
// dictionary that leads from a name to the page.
#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <utility>

#include "build/front/librarian.hpp"

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;

// Kinds of records.
constexpr std::uint8_t kModuleBegin = 0x80, kLibraryBegin = 0xF0, kLibraryEnd = 0xF1, kComment = 0x88, kPublic = 0x90, kModuleEnd = 0x8A, kAlias = 0xC6;
// Kinds of comments.
constexpr std::uint8_t kLinkerWords = 0xA0, kModuleName = 0xA3;

std::uint32_t number_at(const Bytes& bytes, std::size_t at, int size) {
    std::uint32_t v = 0;
    for (int i = 0; i < size; ++i) v |= static_cast<std::uint32_t>(bytes[at + static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}
void put(Bytes& to, std::uint32_t v, int size) {
    for (int i = 0; i < size; ++i) to.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

struct Record {
    std::uint8_t kind = 0;              // (32-bit kinds are one higher)
    std::size_t begin = 0, end = 0;     // with its head and its check sum
};

std::optional<Record> record_at(const Bytes& bytes, std::size_t at) {
    if (at + 4 > bytes.size()) return std::nullopt;
    const Record r{bytes[at], at, at + 3 + number_at(bytes, at + 1, 2)};
    return r.end > bytes.size() || r.end < at + 4 ? std::nullopt : std::optional(r);
}

// Reads the fields of one record.
class Fields {
public:
    Fields(const Bytes& bytes, const Record& r) : bytes_(bytes), at_(r.begin + 3), end_(r.end - 1) {}
    bool at_end() const { return at_ >= end_; }
    std::uint32_t number(int size) {
        if (at_ + static_cast<std::size_t>(size) > end_) {
            at_ = end_;
            return 0;
        }
        const std::uint32_t v = number_at(bytes_, at_, size);
        at_ += static_cast<std::size_t>(size);
        return v;
    }
    std::uint32_t index() {
        const std::uint32_t first = number(1);
        return (first & 0x80) == 0 ? first : (first & 0x7F) << 8 | number(1);
    }
    std::string name() {
        const std::size_t size = std::min<std::size_t>(number(1), end_ - at_);
        const std::string out(bytes_.begin() + static_cast<std::ptrdiff_t>(at_), bytes_.begin() + static_cast<std::ptrdiff_t>(at_ + size));
        at_ += size;
        return out;
    }

private:
    const Bytes& bytes_;
    std::size_t at_, end_;
};

struct Module {
    std::string name;
    Bytes object;                       // without the comment that says the name in a library
    std::vector<std::string> symbols;
    std::string library;                // it was in
};

// The module that begins at `at`, and where it ends.
std::optional<std::pair<Module, std::size_t>> read_module(const Bytes& bytes, std::size_t at) {
    Module m;
    const auto add = [&](const Record& r) { m.object.insert(m.object.end(), bytes.begin() + static_cast<std::ptrdiff_t>(r.begin), bytes.begin() + static_cast<std::ptrdiff_t>(r.end)); };
    for (auto r = record_at(bytes, at); r; r = record_at(bytes, r->end)) {
        if (m.object.empty() != (r->kind == kModuleBegin)) return std::nullopt;
        Fields f(bytes, *r);
        switch (r->kind & 0xFE) {
        case kModuleBegin: m.name = base_name(f.name()); break;
        case kComment: {
            f.number(1);
            const std::uint32_t about = f.number(1);
            if (about == kModuleName) {
                m.name = f.name();
                continue;
            }
            if (about == kLinkerWords && f.number(1) == 1) {        // (what a DLL gives)
                f.number(1);
                m.symbols.push_back(f.name());
            }
            break;
        }
        case kPublic: {
            const std::uint32_t group = f.index(), segment = f.index();
            if (group == 0 && segment == 0) f.number(2);
            while (!f.at_end()) {
                m.symbols.push_back(f.name());
                f.number((r->kind & 1) != 0 ? 4 : 2);
                f.index();
            }
            break;
        }
        case kAlias:
            while (!f.at_end()) {
                m.symbols.push_back(f.name());
                f.name();
            }
            break;
        case kModuleEnd: add(*r); return std::pair(std::move(m), r->end);
        default: break;
        }
        add(*r);
    }
    return std::nullopt;
}

struct Library {
    std::vector<Module> modules;
    std::size_t page = 0;
};

std::optional<Library> read_library(const Bytes& bytes) {
    const auto head = record_at(bytes, 0);
    if (!head || head->kind != kLibraryBegin) return std::nullopt;
    Library out;
    out.page = head->end;
    for (std::size_t at = out.page; at < bytes.size() && bytes[at] != kLibraryEnd;) {
        auto next = read_module(bytes, at);
        if (!next) return std::nullopt;
        out.modules.push_back(std::move(next->first));
        at = (next->second + out.page - 1) / out.page * out.page;
    }
    return out;
}

// The dictionary: blocks of 512 bytes, each with 37 places that lead to names in the rest of it. A name's letters say where to look first and
// how far to step when that place is taken.
class Dictionary {
public:
    static constexpr std::size_t kBlock = 512, kPlaces = 37;

    static Bytes of(const std::vector<std::pair<std::string, std::uint32_t>>& names) {
        for (std::size_t blocks = 2;; ++blocks) {
            if (!is_prime(blocks)) continue;
            Dictionary d(blocks);
            if (std::ranges::all_of(names, [&](const auto& n) { return d.add(n.first, n.second); })) return std::move(d.bytes_);
        }
    }

private:
    explicit Dictionary(std::size_t blocks) : blocks_(blocks), bytes_(blocks * kBlock) {
        for (std::size_t b = 0; b < blocks; ++b) bytes_[b * kBlock + kPlaces] = kFirst;
    }

    static constexpr std::uint8_t kFirst = (kPlaces + 1) / 2, kFull = 0xFF;     // where the next name goes, in words

    static bool is_prime(std::size_t n) {
        for (std::size_t d = 2; d * d <= n; ++d)
            if (n % d == 0) return false;
        return true;
    }

    bool add(const std::string& name, std::uint32_t page) {
        const auto length = static_cast<std::uint8_t>(name.size());
        std::uint16_t block = length | 0x20, place_step = block, block_step = 0, place = 0;
        for (std::size_t i = 0; i < name.size(); ++i) {
            const auto front = static_cast<std::uint16_t>(static_cast<unsigned char>(name[i]) | 0x20), back = static_cast<std::uint16_t>(static_cast<unsigned char>(name[name.size() - 1 - i]) | 0x20);
            place = static_cast<std::uint16_t>(std::rotr(place, 2) ^ back);
            block_step = static_cast<std::uint16_t>(std::rotl(block_step, 2) ^ back);
            if (i + 1 == name.size()) break;
            block = static_cast<std::uint16_t>(std::rotl(block, 2) ^ front);
            place_step = static_cast<std::uint16_t>(std::rotr(place_step, 2) ^ front);
        }
        const std::size_t size = (name.size() + 4) / 2 * 2, step = std::max<std::size_t>(place_step % kPlaces, 1);
        std::size_t b = block % blocks_, p = place % kPlaces;
        for (std::size_t i = 0; i < blocks_; ++i, b = (b + std::max<std::size_t>(block_step % blocks_, 1)) % blocks_) {
            std::uint8_t* const at = &bytes_[b * kBlock];
            for (std::size_t k = 0; k < kPlaces; ++k, p = (p + step) % kPlaces) {
                if (at[p] != 0) continue;
                const std::size_t free = at[kPlaces] == kFull ? kBlock : at[kPlaces] * std::size_t{2};
                if (free + size > kBlock) {
                    at[kPlaces] = kFull;        // (who looks for a name goes on in the next block)
                    break;
                }
                at[p] = static_cast<std::uint8_t>(free / 2);
                at[free] = length;
                std::ranges::copy(name, at + free + 1);
                at[free + 1 + name.size()] = static_cast<std::uint8_t>(page);
                at[free + 2 + name.size()] = static_cast<std::uint8_t>(page >> 8);
                at[kPlaces] = free + size == kBlock ? kFull : static_cast<std::uint8_t>((free + size) / 2);
                return true;
            }
        }
        return false;
    }

    std::size_t blocks_;
    Bytes bytes_;
};

// ---- the command line

struct Command {
    bool adds = false, removes = false, copies = false;
    std::string name;
};

struct Commands {
    std::string library, listing, made;
    std::vector<Command> all;
    std::vector<std::string> options;
    std::optional<std::string> missing;     // a response file that is not there
};

bool is_space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

class Reading {
public:
    explicit Reading(const Host& host) : host_(host) {}

    Commands run(const std::string& text) {
        read(text);
        end_word();
        return std::move(out_);
    }

private:
    enum class Field : std::uint8_t { Library, Commands, Listing, Made };

    void read(std::string_view text) {
        for (std::size_t i = 0; i < text.size() && !is_ended_; ++i) {
            const char c = text[i];
            if (c == '@' && word_.empty()) {
                std::size_t end = i + 1;
                while (end < text.size() && !is_space(text[end]) && text[end] != ',' && text[end] != ';') ++end;
                response(std::string(text.substr(i + 1, end - i - 1)));
                i = end - 1;
            } else if (c == ',') {
                next();
            } else if (c == ';') {
                end_word();
                is_ended_ = true;
            } else if (is_space(c)) {
                end_word();
            } else if ((c == '+' || c == '-' || c == '*') && !word_.starts_with('/') && field_ <= Field::Commands) {
                end_word();
                (c == '+' ? command_.adds : c == '-' ? command_.removes : command_.copies) = true;
            } else {
                if (c == '/') end_word();
                word_ += c;
            }
        }
    }

    // Its lines are what somebody would answer to LIB's questions; & at the end of one: the answer goes on in the next.
    void response(const std::string& name) {
        const auto all = host_.read(name);
        if (!all) {
            out_.missing = name;
            is_ended_ = true;
            return;
        }
        std::string_view rest = *all;
        while (!rest.empty() && !is_ended_) {
            const std::size_t end = std::min(rest.find('\n'), rest.size());
            std::string_view line = rest.substr(0, end);
            rest.remove_prefix(std::min(end + 1, rest.size()));
            while (!line.empty() && (is_space(line.back()) || line.back() == '\x1A')) line.remove_suffix(1);
            const bool goes_on = line.ends_with('&');
            if (goes_on) line.remove_suffix(1);
            // ("Library does not exist. Create?")
            if (field_ == Field::Commands && out_.all.empty() && (line == "y" || line == "Y") && !host_.read(out_.library)) continue;
            const Field before = field_;
            read(line);
            end_word();
            if (!goes_on && !line.ends_with(',') && (before != Field::Library || !out_.all.empty())) next();
        }
    }

    void end_word() {
        if (word_.empty()) return;
        std::string word = std::exchange(word_, {});
        if (word[0] == '/') {
            out_.options.push_back(std::move(word));
            return;
        }
        switch (field_) {
        case Field::Library:
            out_.library = std::move(word);
            if (extension(out_.library).empty()) out_.library += ".lib";
            field_ = Field::Commands;
            break;
        case Field::Commands: {
            Command c = std::exchange(command_, {});
            if (!c.adds && !c.removes && !c.copies) c.adds = true;
            c.name = std::move(word);
            out_.all.push_back(std::move(c));
            break;
        }
        case Field::Listing: out_.listing = std::move(word); break;
        case Field::Made:
            out_.made = std::move(word);
            if (extension(out_.made).empty()) out_.made += ".lib";
            break;
        }
    }
    void next() {
        end_word();
        field_ = field_ <= Field::Commands ? Field::Listing : Field::Made;
    }

    const Host& host_;
    Commands out_;
    std::string word_;
    Command command_;
    Field field_ = Field::Library;
    bool is_ended_ = false;
};

// ---- the work

class Librarian {
public:
    explicit Librarian(const Host& host) : host_(host) {}

    Compiled run(const std::vector<std::string>& arguments) {
        std::string text;
        for (const std::string& a : arguments) text += (text.empty() ? "" : " ") + a;
        const Commands commands = Reading(host_).run(text);
        if (commands.missing) fail("LIB : fatal error U1183: " + *commands.missing + " : cannot open response file");
        else if (options(commands.options)) work(commands);
        return std::move(out_);
    }

private:
    void say(const std::string& line) { out_.out += line + "\n"; }
    void fail(const std::string& line) {
        say(line);
        out_.exit_code = 2;
    }

    bool options(const std::vector<std::string>& all) {
        for (const std::string& o : all) {
            const std::size_t colon = std::min(o.find(':'), o.size());
            const std::string name = lower_case(std::string_view(o).substr(1, colon - 1));
            const auto is = [&](std::string_view full, std::size_t least) { return name.size() >= least && full.starts_with(name); };
            if (is("pagesize", 1)) {
                std::size_t size = 0;
                for (const char c : std::string_view(o).substr(std::min(colon + 1, o.size())))
                    size = c >= '0' && c <= '9' && size <= kLargestPage ? size * 10 + static_cast<std::size_t>(c - '0') : kLargestPage + 1;
                if (size < kSmallestPage || size > kLargestPage || !std::has_single_bit(size)) say("LIB : warning U4153: page size is not a power of 2 from 16 to 32768; ignored");
                else page_ = size;
            } else if (is("noignorecase", 3)) {
                tells_case_ = true;
            } else if (!is("ignorecase", 1) && !is("noextdictionary", 3) && !is("nologo", 3)) {
                fail("LIB : fatal error U1154: unrecognized option");
                return false;
            }
        }
        return true;
    }

    std::optional<Bytes> read(const std::string& file) const {
        const auto text = host_.read(file);
        return text ? std::optional(Bytes(text->begin(), text->end())) : std::nullopt;
    }

    void work(const Commands& commands) {
        if (commands.library.empty()) {
            fail("LIB : fatal error U1151: no library name");
            return;
        }
        const std::optional<Bytes> old = read(commands.library);
        if (old) {
            auto library = read_library(*old);
            if (!library) {
                fail("LIB : fatal error U1200: " + commands.library + " : invalid library header");
                return;
            }
            page_ = std::max(page_, library->page);
            modules_ = std::move(library->modules);
            for (Module& m : modules_) m.library = commands.library;
        }
        // (first what goes, then what comes, whatever their order)
        for (const Command& c : commands.all)
            if (c.copies) copy(c);
        for (const Command& c : commands.all)
            if (c.removes && !c.copies) remove(c);
        for (const Command& c : commands.all)
            if (c.adds) add(c.name);
        if (out_.exit_code != 0) return;
        const std::vector<std::pair<std::string, std::size_t>> names = index();
        if (!commands.listing.empty() && lower_case(base_name(commands.listing)) != "nul") list(commands.listing, names);
        if (old && commands.all.empty() && commands.made.empty()) return;       // (only looked at)
        const std::string& made = commands.made.empty() ? commands.library : commands.made;
        if (old && commands.made.empty()) write(made.substr(0, made.size() - extension(made).size()) + ".bak", *old);
        write(made, file(names));
    }

    void write(const std::string& path, const Bytes& bytes) {
        if (!host_.write(path, bytes)) fail("LIB : fatal error U1185: " + path + " : cannot write file");
    }

    std::vector<Module>::iterator find(const std::string& name) {
        const std::string wanted = lower_case(base_name(name));
        return std::ranges::find_if(modules_, [&](const Module& m) { return lower_case(m.name) == wanted; });
    }

    void copy(const Command& c) {
        const auto at = find(c.name);
        if (at == modules_.end()) {
            fail("LIB : error U2155: " + c.name + " : module not in library; ignored");
            return;
        }
        write(extension(c.name).empty() ? c.name + ".obj" : c.name, at->object);
        if (c.removes) modules_.erase(at);
    }
    void remove(const Command& c) {
        const auto at = find(c.name);
        if (at != modules_.end()) modules_.erase(at);
        else if (c.adds) say("LIB : warning U4155: " + c.name + " : module not in library");
        else fail("LIB : error U2155: " + c.name + " : module not in library; ignored");
    }
    void add(const std::string& name) {
        const std::string path = extension(name).empty() ? name + ".obj" : name;
        const auto bytes = read(path);
        if (!bytes) {
            fail("LIB : error U2157: " + path + " : cannot access file");
            return;
        }
        std::vector<Module> more;
        if (auto library = read_library(*bytes)) {
            more = std::move(library->modules);
            for (Module& m : more) m.library = path;
        } else if (auto module = read_module(*bytes, 0)) {
            module->first.name = base_name(path);
            more.push_back(std::move(module->first));
        } else {
            fail("LIB : error U2159: " + path + " : invalid format; file ignored");
            return;
        }
        for (Module& m : more) {
            if (find(m.name) != modules_.end()) say("LIB : warning U4150: " + m.name + " : module redefinition ignored");
            else modules_.push_back(std::move(m));
        }
    }

    // Each name and the first module that has it, by the names' order.
    std::vector<std::pair<std::string, std::size_t>> index() {
        std::map<std::string, std::size_t> places;
        std::vector<std::pair<std::string, std::size_t>> out;
        for (std::size_t i = 0; i < modules_.size(); ++i) {
            for (const std::string& s : modules_[i].symbols) {
                const auto [at, is_new] = places.try_emplace(tells_case_ ? s : lower_case(s), i);
                if (is_new) out.emplace_back(s, i);
                else if (at->second != i) say((modules_[i].library.empty() ? modules_[i].name + ".obj" : modules_[i].library + "(" + modules_[i].name + ")") + " : warning U4151: '" + s + "' : symbol defined in module " + modules_[at->second].name + ", redefinition ignored");
            }
        }
        std::ranges::sort(out);
        return out;
    }

    // Two parts: where each name is, and what is in each module.
    void list(const std::string& path, const std::vector<std::pair<std::string, std::size_t>>& names) {
        constexpr std::size_t kWidth = 18;
        std::string text;
        for (const auto& [name, module] : names) text += name + std::string(kWidth - std::min(name.size(), kWidth - 1), '.') + modules_[module].name + "\r\n";
        text += "\r\n";
        for (std::size_t i = 0; i < modules_.size(); ++i) {
            text += "\r\n" + modules_[i].name + "\r\n";
            for (const auto& [name, module] : names)
                if (module == i) text += "  " + name + "\r\n";
        }
        if (lower_case(base_name(path)) == "con") out_.out += text;
        else write(path, {text.begin(), text.end()});
    }

    Bytes file(const std::vector<std::pair<std::string, std::size_t>>& names) const {
        for (std::size_t page = page_;; page *= 2) {
            Bytes out(page);
            std::vector<std::uint32_t> pages;
            for (const Module& m : modules_) {
                pages.push_back(static_cast<std::uint32_t>(out.size() / page));
                const std::size_t after_first = record_at(m.object, 0)->end;
                const auto middle = m.object.begin() + static_cast<std::ptrdiff_t>(after_first);
                out.insert(out.end(), m.object.begin(), middle);
                Bytes comment = {kComment};
                put(comment, static_cast<std::uint32_t>(m.name.size() + 4), 2);
                put(comment, 0, 1);
                put(comment, kModuleName, 1);
                put(comment, static_cast<std::uint32_t>(m.name.size()), 1);
                comment.insert(comment.end(), m.name.begin(), m.name.end());
                std::uint8_t sum = 0;
                for (const std::uint8_t b : comment) sum = static_cast<std::uint8_t>(sum + b);
                comment.push_back(static_cast<std::uint8_t>(-sum));
                out.insert(out.end(), comment.begin(), comment.end());
                out.insert(out.end(), middle, m.object.end());
                out.resize((out.size() + page - 1) / page * page);
            }
            if (out.size() / page > 0xFFFF && page < kLargestPage) continue;
            const std::size_t end = out.size(), dictionary = (end + 4 + Dictionary::kBlock - 1) / Dictionary::kBlock * Dictionary::kBlock;
            out.resize(dictionary);
            out[end] = kLibraryEnd;
            out[end + 1] = static_cast<std::uint8_t>(dictionary - end - 3);
            out[end + 2] = static_cast<std::uint8_t>((dictionary - end - 3) >> 8);
            std::vector<std::pair<std::string, std::uint32_t>> all;
            for (const auto& [name, module] : names) all.emplace_back(name, pages[module]);
            for (std::size_t i = 0; i < modules_.size(); ++i) all.emplace_back(modules_[i].name + "!", pages[i]);
            const Bytes table = Dictionary::of(all);
            Bytes head = {kLibraryBegin};
            put(head, static_cast<std::uint32_t>(page - 3), 2);
            put(head, static_cast<std::uint32_t>(dictionary), 4);
            put(head, static_cast<std::uint32_t>(table.size() / Dictionary::kBlock), 2);
            put(head, tells_case_ ? 1 : 0, 1);
            std::ranges::copy(head, out.begin());
            out.insert(out.end(), table.begin(), table.end());
            return out;
        }
    }

    static constexpr std::size_t kSmallestPage = 16, kLargestPage = 32768;

    const Host& host_;
    Compiled out_;
    std::size_t page_ = kSmallestPage;
    bool tells_case_ = false;
    std::vector<Module> modules_;
};

}  // namespace

Compiled run_librarian16(const std::vector<std::string>& arguments, const Host& host) { return Librarian(host).run(arguments); }

}  // namespace cb::build::front

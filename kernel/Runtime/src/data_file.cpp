// core/data_file.cpp -- see data_file.hpp.
//
// The programs' files are in a section of Core of their own: ".cbdata" in a Windows DLL, a section of the type kDfElfType in a Linux library.
// Its contents: "CBDATA1\n"; the number of files and the length of the names (32 bits each, little-endian, as every number here); for each file,
// in the order of its name in small letters, where its name starts and how long it is (32 bits each), where its bytes start and how many they
// are (64 bits each); the names, UTF-8 with '/'; the SHA-256 of all this and of the files, 32 bytes, which names the contents; then the files'
// bytes, each from a multiple of 16. Not compressed: the download is, and a file is read without unpacking anything.
#include "core/data_file.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/parts.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"

namespace cb::data_file {

namespace stdfs = std::filesystem;

namespace {

constexpr std::string_view kDfMagic = "CBDATA1\n";
constexpr std::size_t kDfHead = 16, kDfRecord = 24, kDfDigest = 32, kDfAlign = 16;

std::uint64_t df_number(std::string_view data, std::size_t at, int bytes) {
    std::uint64_t value = 0;
    for (int i = bytes - 1; i >= 0; --i) value = value << 8 | static_cast<std::uint8_t>(data[at + static_cast<std::size_t>(i)]);
    return value;
}

void df_put(std::string& out, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) out += static_cast<char>(value >> (8 * i) & 0xFF);
}

// Where the data is in a program file: a PE file's or an ELF file's section. Empty when it has none.
constexpr std::uint64_t kDfElfType = 0x8CBDA7A1;   // (of those a program may use as it likes)

struct DfElf {   // the places of what is read and changed in an ELF file, 32 or 64 bits
    bool wide;
    std::size_t table() const { return wide ? 0x28 : 0x20; }   // e_shoff
    std::size_t count() const { return wide ? 0x3C : 0x30; }   // e_shnum
    std::size_t entry() const { return wide ? 64 : 40; }
    std::size_t offset() const { return wide ? 0x18 : 0x10; }  // sh_offset, then sh_size
    int word() const { return wide ? 8 : 4; }
};

std::uint32_t df_pe(std::string_view file) {   // where the PE header is; 0: not a PE file
    if (file.size() < 0x40 || !file.starts_with("MZ")) return 0;
    const std::uint64_t at = df_number(file, 0x3C, 4);
    return at != 0 && at + 0x100 <= file.size() && file.substr(static_cast<std::size_t>(at), 4) == std::string_view("PE\0\0", 4) ? static_cast<std::uint32_t>(at) : 0;
}
bool df_is_elf(std::string_view file) { return file.size() >= 0x40 && file.starts_with("\x7F" "ELF"); }

std::string_view df_section(std::string_view file) {
    const auto part = [&](std::uint64_t at, std::uint64_t size) {
        return at <= file.size() && size <= file.size() - at ? file.substr(static_cast<std::size_t>(at), static_cast<std::size_t>(size)) : std::string_view();
    };
    if (const std::uint32_t pe = df_pe(file); pe != 0) {
        const std::uint64_t first = pe + 24 + df_number(file, pe + 20, 2), count = df_number(file, pe + 6, 2);
        for (std::uint64_t i = 0; i < count && first + (i + 1) * 40 <= file.size(); ++i) {
            const std::size_t s = static_cast<std::size_t>(first + i * 40);
            if (file.substr(s, 8) == std::string_view(".cbdata\0", 8)) return part(df_number(file, s + 20, 4), df_number(file, s + 8, 4));   // (its true size, not the padded one)
        }
    } else if (df_is_elf(file)) {
        const DfElf elf{file[4] == 2};
        const std::uint64_t table = df_number(file, elf.table(), elf.word()), count = df_number(file, elf.count(), 2);
        if (table > file.size() || count * elf.entry() > file.size() - table) return {};
        for (std::uint64_t i = 0; i < count; ++i) {
            const std::size_t s = static_cast<std::size_t>(table + i * elf.entry());
            if (df_number(file, s + 4, 4) == kDfElfType)
                return part(df_number(file, s + elf.offset(), elf.word()), df_number(file, s + elf.offset() + static_cast<std::size_t>(elf.word()), elf.word()));
        }
    }
    return {};
}

void df_set(std::string& out, std::size_t at, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) out[at + static_cast<std::size_t>(i)] = static_cast<char>(value >> (8 * i) & 0xFF);
}

// The data as a new last section of a program file.
std::string df_with_section(std::string file, const std::string& data, const stdfs::path& name) {
    const auto refuse = [&](const char* why) { throw FormatError(fs::to_text(name), 0, why); };
    if (!df_section(file).empty()) refuse("it holds CodeBreaker's files already");
    const auto pad = [&](std::uint64_t to) { file.resize(static_cast<std::size_t>((file.size() + to - 1) / to * to), '\0'); };
    if (const std::uint32_t pe = df_pe(file); pe != 0) {
        const std::size_t optional = pe + 24, count = static_cast<std::size_t>(df_number(file, pe + 6, 2));
        const std::size_t first = optional + static_cast<std::size_t>(df_number(file, pe + 20, 2)), s = first + count * 40;
        const std::uint64_t pages = df_number(file, optional + 32, 4), raw = df_number(file, optional + 36, 4), headers = df_number(file, optional + 60, 4);
        if (count == 0 || pages == 0 || raw == 0 || s + 40 > headers || file.substr(s, 40).find_first_not_of('\0') != std::string::npos)
            refuse("its header has no room for another section");
        std::uint64_t end = 0;
        for (std::size_t i = 0; i < count; ++i) end = std::max(end, df_number(file, first + i * 40 + 12, 4) + std::max(df_number(file, first + i * 40 + 8, 4), df_number(file, first + i * 40 + 16, 4)));
        const auto up = [](std::uint64_t n, std::uint64_t to) { return (n + to - 1) / to * to; };
        const std::uint64_t address = up(end, pages);
        pad(raw);
        file.replace(s, 8, std::string_view(".cbdata\0", 8));
        df_set(file, s + 8, data.size(), 4);
        df_set(file, s + 12, address, 4);
        df_set(file, s + 16, up(data.size(), raw), 4);
        df_set(file, s + 20, file.size(), 4);
        df_set(file, s + 36, 0x40000040, 4);                          // initialized data, read only
        df_set(file, pe + 6, count + 1, 2);
        df_set(file, optional + 56, up(address + data.size(), pages), 4);   // the size of the image
        df_set(file, optional + 64, 0, 4);                            // (no checksum: only drivers need one)
        file += data;
        pad(raw);
    } else if (df_is_elf(file)) {
        const DfElf elf{file[4] == 2};
        const std::uint64_t table = df_number(file, elf.table(), elf.word()), count = df_number(file, elf.count(), 2);
        if (table > file.size() || count * elf.entry() > file.size() - table) refuse("its section table is damaged");
        const std::string sections = file.substr(static_cast<std::size_t>(table), static_cast<std::size_t>(count * elf.entry()));
        std::string ours(elf.entry(), '\0');
        df_set(ours, 4, kDfElfType, 4);
        pad(kDfAlign);
        df_set(ours, elf.offset(), file.size(), elf.word());
        df_set(ours, elf.offset() + static_cast<std::size_t>(elf.word()), data.size(), elf.word());
        file += data;
        pad(kDfAlign);
        df_set(file, elf.table(), file.size(), elf.word());   // the table again, after the data, with ours in it
        df_set(file, elf.count(), count + 1, 2);
        file += sections + ours;
    } else {
        refuse("not a program file");
    }
    return file;
}

// The data of an opened program file. Its records are read where they are; opening checks each once, so that none points outside the file.
class DfPack {
public:
    explicit DfPack(const stdfs::path& file) : map_(file), all_(df_section(as_text(map_.view()))) {
        const auto damaged = [&](const char* what) { throw FormatError(fs::to_text(file), 0, what); };
        if (all_.size() < kDfHead || !all_.starts_with(kDfMagic)) damaged("CodeBreaker's files in it are damaged");
        count_ = static_cast<std::size_t>(df_number(all_, 8, 4));
        const std::uint64_t names = df_number(all_, 12, 4), at = kDfHead + std::uint64_t{count_} * kDfRecord;
        if (at + names + kDfDigest > all_.size()) damaged("CodeBreaker's files in it are cut short");
        names_ = all_.substr(static_cast<std::size_t>(at), static_cast<std::size_t>(names));
        id_ = crypto::to_hex(as_bytes(all_.substr(static_cast<std::size_t>(at + names), kDfDigest)));
        for (std::size_t i = 0; i < count_; ++i) {
            const std::size_t r = kDfHead + i * kDfRecord;
            if (df_number(all_, r, 4) + df_number(all_, r + 4, 4) > names_.size()) damaged("CodeBreaker's files in it are damaged");
            const std::uint64_t start = df_number(all_, r + 8, 8), size = df_number(all_, r + 16, 8);
            if (start > all_.size() || size > all_.size() - start) damaged("CodeBreaker's files in it are cut short");
        }
    }

    const std::string& id() const { return id_; }
    std::size_t size() const { return count_; }
    std::string_view name(std::size_t i) const {
        const std::size_t r = kDfHead + i * kDfRecord;
        return names_.substr(static_cast<std::size_t>(df_number(all_, r, 4)), static_cast<std::size_t>(df_number(all_, r + 4, 4)));
    }
    std::string_view bytes(std::size_t i) const {
        const std::size_t r = kDfHead + i * kDfRecord;
        return all_.substr(static_cast<std::size_t>(df_number(all_, r + 8, 8)), static_cast<std::size_t>(df_number(all_, r + 16, 8)));
    }
    // The first file whose name is not before `lower`.
    std::size_t first(std::string_view lower) const {
        std::size_t low = 0, high = count_;
        while (low < high) {
            const std::size_t middle = (low + high) / 2;
            if (text::lower(name(middle)) < lower) low = middle + 1;
            else high = middle;
        }
        return low;
    }

private:
    fs::MappedFile map_;
    std::string_view all_, names_;
    std::size_t count_ = 0;
    std::string id_;
};

struct DfPlace {
    std::shared_ptr<const DfPack> pack;   // null: no program holds it
    stdfs::path root, file;
    std::string name;                     // in the root, small letters; "" is the root itself
};

bool df_has(const stdfs::path& program) {
    const fs::MappedFile map(program);
    return !df_section(as_text(map.view())).empty();
}

bool df_is_file(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::is_regular_file(p, ec);
}

// The names Core has in a download, from its folder; that of this program's kind first.
constexpr std::string_view kDfWin64 = "/win64/Core.dll", kDfWin32 = "/win32/Core.dll";
// (or it is this program, when Core is a part of it: CodeBreaker's folder is then its home, or the one it lies in)
bool df_in_this_program() {
    static const bool inside = parts::has(sys::kWindows ? "Core.dll" : "Core.so");
    return inside;
}
std::vector<std::string_view> df_carriers() {
    if (!sys::kWindows) return {"/bin/Core.so"};
    return sizeof(void*) == 8 ? std::vector{kDfWin64, kDfWin32} : std::vector{kDfWin32, kDfWin64};
}

struct DfOpen {
    std::shared_ptr<const DfPack> pack;   // null: a Core without files in it (a checkout's)
    stdfs::path file;
};

// A folder as df_place walks it: no '/' at its end, which the top of a drive has ("E:/", a USB stick's).
std::string df_folder_text(const stdfs::path& folder) {
    std::string text = fs::to_text(folder.lexically_normal());
    while (text.size() > 1 && text.back() == '/') text.pop_back();
    return text;
}

// The program that holds the files above a path. The ones found stay open; a folder that has none is asked again, as one may be put there.
DfPlace df_place(const stdfs::path& path) {
    static std::mutex lock;
    static auto& open = *new std::map<std::string, DfOpen>;   // by the root they are of; never closed: views of them stay good
    std::error_code ec;
    stdfs::path whole = path.is_absolute() ? path : stdfs::absolute(path, ec);
    if (ec) return {};
    std::string text = fs::to_text(whole.lexically_normal());
    if (text.starts_with("//?/")) text.erase(0, 4);   // (a long path's prefix)
    while (text.size() > 1 && text.back() == '/') text.pop_back();
    const std::lock_guard hold(lock);
    for (std::size_t end = text.size(); end != std::string::npos && end > 0; end = text.rfind('/', end - 1)) {
        const std::string folder = text.substr(0, end);
        auto known = open.find(folder);
        if (known == open.end()) {
            std::vector<stdfs::path> files;
            if (df_in_this_program())
                if (const stdfs::path self = fs::executable_path();
                    text::iequals(df_folder_text(self.parent_path()), folder) || text::iequals(df_folder_text(parts::home().folder), folder))
                    files.push_back(self);
            for (const std::string_view carrier : df_carriers()) files.push_back(fs::from_text(folder + std::string(carrier)));
            for (const stdfs::path& file : files) {
                if (!df_is_file(file)) continue;
                known = open.emplace(folder, DfOpen{df_has(file) ? std::make_shared<const DfPack>(file) : nullptr, file}).first;
                break;
            }
            if (known == open.end()) continue;
        }
        if (!known->second.pack) continue;
        return {known->second.pack, fs::from_text(folder.ends_with(':') ? folder + "/" : folder), known->second.file, text::lower(end < text.size() ? std::string_view(text).substr(end + 1) : std::string_view())};
    }
    return {};
}

// Calls `each` with what follows `folder`/ in the name of every file there, until it says false.
template <class Each>
void df_under(const DfPlace& at, Each each) {
    const std::string start = at.name.empty() ? std::string() : at.name + "/";
    for (std::size_t i = at.pack->first(start); i < at.pack->size(); ++i) {
        const std::string_view name = at.pack->name(i);
        if (!text::lower(name.substr(0, start.size())).starts_with(start) || name.size() <= start.size()) break;
        if (!each(name.substr(start.size()))) break;
    }
}

}  // namespace

std::optional<std::string_view> find(const stdfs::path& file) {
    const DfPlace at = df_place(file);
    if (!at.pack || at.name.empty()) return std::nullopt;
    const std::size_t i = at.pack->first(at.name);
    if (i == at.pack->size() || text::lower(at.pack->name(i)) != at.name) return std::nullopt;
    return at.pack->bytes(i);
}

bool has_folder(const stdfs::path& folder) {
    const DfPlace at = df_place(folder);
    bool any = false;
    if (at.pack) df_under(at, [&](std::string_view) { return !(any = true); });
    return any;
}

std::vector<stdfs::path> files(const stdfs::path& folder, bool deep) {
    std::vector<stdfs::path> out;
    if (const DfPlace at = df_place(folder); at.pack)
        df_under(at, [&](std::string_view rest) {
            if (deep || rest.find('/') == std::string_view::npos) out.push_back(folder / fs::from_text(rest));
            return true;
        });
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<stdfs::path> folders(const stdfs::path& folder) {
    std::vector<stdfs::path> out;
    if (const DfPlace at = df_place(folder); at.pack)
        df_under(at, [&](std::string_view rest) {
            if (const std::size_t slash = rest.find('/'); slash != std::string_view::npos) out.push_back(folder / fs::from_text(rest.substr(0, slash)));
            return true;
        });
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::optional<Source> source_of(const stdfs::path& path) {
    const DfPlace at = df_place(path);
    if (!at.pack) return std::nullopt;
    return Source{at.root, at.file, at.pack->id()};
}

bool is_root(const stdfs::path& folder) {
    const DfPlace at = df_place(folder);
    return at.pack && at.name.empty();
}

stdfs::path carrier(const stdfs::path& root) { return fs::from_text(fs::to_text(root) + std::string(df_carriers().front())); }

std::size_t write(const stdfs::path& root, const stdfs::path& program) {
    struct Item {
        std::string lower, name;
        Bytes data;
    };
    std::vector<Item> items;
    for (const auto& entry : stdfs::recursive_directory_iterator(root)) {
        if (!entry.is_regular_file()) continue;
        std::string name = fs::to_text(entry.path().lexically_relative(root));
        std::string lower = text::lower(name);
        items.push_back({std::move(lower), std::move(name), fs::read_file(entry.path())});
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.lower < b.lower; });
    for (std::size_t i = 1; i < items.size(); ++i)
        if (items[i].lower == items[i - 1].lower) throw UsageError(items[i - 1].name + " and " + items[i].name + " are one file on Windows");

    std::string names, records;
    std::uint64_t names_size = 0;
    for (const Item& item : items) names_size += item.name.size();
    const auto rounded = [](std::uint64_t n) { return (n + kDfAlign - 1) / kDfAlign * kDfAlign; };
    std::uint64_t at = rounded(kDfHead + items.size() * kDfRecord + names_size + kDfDigest);
    crypto::Hasher contents(crypto::Hasher::Algorithm::Sha256);
    for (const Item& item : items) {
        df_put(records, names.size(), 4);
        df_put(records, item.name.size(), 4);
        df_put(records, at, 8);
        df_put(records, item.data.size(), 8);
        names += item.name;
        at = rounded(at + item.data.size());
    }
    std::string whole(kDfMagic);
    df_put(whole, items.size(), 4);
    df_put(whole, names.size(), 4);
    whole += records + names;
    contents.update(as_bytes(whole));
    for (const Item& item : items) contents.update(item.data);
    whole += as_text(contents.finish());
    for (const Item& item : items) {
        whole.resize(static_cast<std::size_t>(rounded(whole.size())), '\0');
        whole += as_text(item.data);
    }
    fs::write_file_atomic(program, as_bytes(df_with_section(std::string(as_text(fs::read_file(program))), whole, program)));
    return items.size();
}

}  // namespace cb::data_file

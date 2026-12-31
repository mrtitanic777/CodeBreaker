#include "build/link/resource_tree.hpp"

#include <algorithm>
#include <compare>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"
#include "build/rc/resource_file.hpp"

namespace cb::build::linking {
namespace {

// A kind's or a resource's name: those with a text come before the numbers.
struct Name {
    bool is_number = false;
    std::uint16_t number = 0;
    std::u16string text;
    auto operator<=>(const Name&) const = default;
};
struct Data {
    std::uint32_t begin = 0, size = 0;              // in the file
};
using Languages = std::map<std::uint16_t, Data>;
using Names = std::map<Name, Languages>;
using Kinds = std::map<Name, Names>;

class Reader {
public:
    explicit Reader(ByteView file) : file_(file) {}

    Kinds run() {
        if (rc::is_open_watcoms(file_)) throw Fault(fault::kNoResource, "the file of resources is of Open Watcom's own kind: make it with codebreaker rc, or with wrc's -zm");
        Kinds out;
        while (next_ + 8 <= file_.size()) {
            const std::uint32_t begin = next_, size = number(4), header = number(4);
            const Name kind = name(), called = name();
            align();
            number(4);                              // (the data's version)
            number(2);                              // (how it was kept in memory: of 16 bits)
            const auto language = static_cast<std::uint16_t>(number(2));
            const std::uint32_t data = begin + header;
            if (header < next_ - begin || data > file_.size() || size > file_.size() - data) damaged();
            next_ = data + size;
            align();
            if (kind.is_number && kind.number == 0) continue;           // (the empty one at the beginning)
            if (!out[kind][called].try_emplace(language, Data{data, size}).second) throw Fault(fault::kNoResource, "a resource is there twice");
        }
        return out;
    }

private:
    [[noreturn]] static void damaged() { throw Fault(fault::kNoResource, "the file of resources is damaged"); }
    std::uint32_t number(int size) {
        if (next_ + static_cast<std::uint32_t>(size) > file_.size()) damaged();
        const std::uint32_t v = number_at(file_, next_, size);
        next_ += static_cast<std::uint32_t>(size);
        return v;
    }
    void align() { next_ = (next_ + 3) & ~3u; }
    Name name() {
        constexpr std::uint32_t kIsNumber = 0xFFFF;
        std::uint32_t c = number(2);
        if (c == kIsNumber) return {true, static_cast<std::uint16_t>(number(2)), {}};
        Name out;
        for (; c != 0; c = number(2)) out.text += static_cast<char16_t>(c);
        return out;
    }

    ByteView file_;
    std::uint32_t next_ = 0;
};

// Folders in three levels (kinds, names, languages), the lower levels behind the higher; then the records of the data, the texts, the data.
class Tree {
public:
    Tree(ByteView file, std::uint32_t address, std::uint32_t time, bool keeps_order) : file_(file), all_(Reader(file).run()), address_(address), time_(time), keeps_order_(keeps_order) {}

    Bytes run() {
        constexpr std::uint32_t kRecord = 16;
        std::uint32_t names = 0, resources = 0;
        for (const auto& [kind, called] : all_) {
            names += static_cast<std::uint32_t>(called.size());
            for (const auto& [name, languages] : called) resources += static_cast<std::uint32_t>(languages.size());
        }
        const auto kinds = static_cast<std::uint32_t>(all_.size());
        std::uint32_t second = folder_size(kinds), third = second + kinds * kHead + names * kEntry;
        std::uint32_t record = third + names * kHead + resources * kEntry;
        texts_at_ = record + resources * kRecord;
        gather_texts();
        std::uint32_t data_at = (texts_at_ + static_cast<std::uint32_t>(texts_.size()) + 3) & ~3u;
        if (keeps_order_) data_at = (data_at + 15) & ~15u;
        std::vector<Data> in_order;
        each([&](const Data& d) { in_order.push_back(d); });
        if (keeps_order_) std::ranges::sort(in_order, {}, &Data::begin);
        std::map<std::uint32_t, std::uint32_t> places;                  // of the data: by where it begins in the file
        const std::uint32_t data_begins = data_at;
        for (const Data& d : in_order) {
            places[d.begin] = data_at;
            data_at = (data_at + d.size + 3) & ~3u;
        }

        head(all_);
        for (const auto& [kind, called] : all_) {
            entry(kind, kIsFolder | second);
            second += folder_size(static_cast<std::uint32_t>(called.size()));
        }
        for (const auto& [kind, called] : all_) {
            head(called);
            for (const auto& [name, languages] : called) {
                entry(name, kIsFolder | third);
                third += folder_size(static_cast<std::uint32_t>(languages.size()));
            }
        }
        for (const auto& [kind, called] : all_)
            for (const auto& [name, languages] : called) {
                put_head(0, languages.size());
                for (const auto& [language, data] : languages) {
                    put(out_, language, 4);
                    put(out_, record, 4);
                    record += kRecord;
                }
            }
        each([&](const Data& d) {
            put(out_, address_ + places.at(d.begin), 4);
            put(out_, d.size, 4);
            put(out_, 0, 8);
        });
        append(out_, texts_);
        out_.resize(data_begins);
        for (const Data& d : in_order) {
            append(out_, file_.subspan(d.begin, d.size));
            fill_up_to(out_, 4);
        }
        return std::move(out_);
    }

private:
    static constexpr std::uint32_t kHead = 16, kEntry = 8, kIsFolder = 0x80000000;
    static constexpr std::uint32_t folder_size(std::uint32_t entries) { return kHead + entries * kEntry; }

    template <class One>
    void each(One one) const {
        for (const auto& [kind, called] : all_)
            for (const auto& [name, languages] : called)
                for (const auto& [language, data] : languages) one(data);
    }
    void gather_texts() {
        const auto text = [&](const Name& n) {
            if (n.is_number || !places_.try_emplace(n.text, texts_at_ + static_cast<std::uint32_t>(texts_.size())).second) return;
            put(texts_, static_cast<std::uint32_t>(n.text.size()), 2);
            for (const char16_t c : n.text) put(texts_, c, 2);
        };
        if (keeps_order_) {
            std::map<std::uint32_t, std::pair<const Name*, const Name*>> in_order;              // by where the data begins
            for (const auto& [kind, called] : all_)
                for (const auto& [name, languages] : called)
                    for (const auto& [language, data] : languages) in_order.emplace(data.begin, std::pair(&kind, &name));
            for (const auto& [begin, names] : in_order) {
                text(*names.first);
                text(*names.second);
            }
            return;
        }
        for (const auto& [kind, called] : all_) text(kind);
        for (const auto& [kind, called] : all_)
            for (const auto& [name, languages] : called) text(name);
    }
    template <class Entries>
    void head(const Entries& entries) {
        const auto texts = static_cast<std::size_t>(std::ranges::count_if(entries, [](const auto& e) { return !e.first.is_number; }));
        put_head(texts, entries.size() - texts);
    }
    void put_head(std::size_t texts, std::size_t numbers) {
        put(out_, 0, 4);
        put(out_, time_, 4);
        put(out_, 0, 4);                            // (no version)
        put(out_, static_cast<std::uint32_t>(texts), 2);
        put(out_, static_cast<std::uint32_t>(numbers), 2);
    }
    void entry(const Name& name, std::uint32_t to) {
        put(out_, name.is_number ? name.number : kIsFolder | places_.at(name.text), 4);
        put(out_, to, 4);
    }

    ByteView file_;
    Kinds all_;
    std::uint32_t address_, time_;
    bool keeps_order_;
    std::uint32_t texts_at_ = 0;
    Bytes texts_, out_;
    std::map<std::u16string, std::uint32_t> places_;
};

}  // namespace

Bytes resource_tree(ByteView file, std::uint32_t address, std::uint32_t time, bool keeps_order) { return Tree(file, address, time, keeps_order).run(); }

}  // namespace cb::build::linking

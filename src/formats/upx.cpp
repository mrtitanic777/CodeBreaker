// formats/upx.cpp -- see upx.hpp.
#include "formats/upx.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "formats/pe.hpp"
#include "formats/read.hpp"

namespace cb::formats::upx {

namespace {

constexpr std::string_view kReader = "upx";
constexpr std::size_t kHeaderSize = 32;
// How much of the claimed output is reserved up front: the packed size times this (typical packers reach 2-5x; the
// output still grows past it as it is really produced, up to the claimed size, which kMaxClaimedBytes caps).
constexpr std::uint64_t kReserveRatio = 64;

std::uint32_t le32(ByteView b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 | static_cast<std::uint32_t>(b[at + 2]) << 16 |
           static_cast<std::uint32_t>(b[at + 3]) << 24;
}
std::uint16_t le16(ByteView b, std::size_t at) { return static_cast<std::uint16_t>(b[at] | b[at + 1] << 8); }
std::uint64_t le64(ByteView b, std::size_t at) { return le32(b, at) | static_cast<std::uint64_t>(le32(b, at + 4)) << 32; }
std::uint32_t be32(ByteView b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) << 24 | static_cast<std::uint32_t>(b[at + 1]) << 16 | static_cast<std::uint32_t>(b[at + 2]) << 8 | b[at + 3];
}
void put_le(std::span<std::uint8_t> b, std::size_t at, std::uint64_t v, int n) {
    for (int k = 0; k < n; ++k) b[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (8 * k));
}
void put32(std::span<std::uint8_t> b, std::size_t at, std::uint32_t v) { put_le(b, at, v, 4); }

std::uint32_t align_up(std::uint32_t v, std::uint32_t a) { return a == 0 ? v : (v + a - 1) / a * a; }

// `n` bytes at `at` of a buffer of `size`, or TruncatedError.
void need(std::uint64_t at, std::uint64_t n, std::uint64_t size, std::uint64_t where) {
    if (at > size || n > size - at) throw TruncatedError(kReader, where, n, at < size ? size - at : 0);
}

// A PE header as UPX keeps it: "PE\0\0", the file header and the whole optional header with its 16 directories.
struct PeHeader {
    bool plus = false;
    std::size_t size() const { return plus ? 264 : 248; }
    std::size_t dirs() const { return plus ? 136 : 120; }
    static constexpr std::size_t kObjects = 6, kFlags = 22, kCodeSize = 28, kCodeBase = 44, kFileAlign = 60, kHeaderSize = 84, kChecksum = 88;
    std::size_t image_base() const { return plus ? 48 : 52; }
};

constexpr std::size_t kDirExport = 0, kDirImport = 1, kDirResource = 2, kDirBaseReloc = 5, kDirDebug = 6, kDirBoundImport = 11, kDirIat = 12;
constexpr std::uint16_t kRelocsStripped = 0x0001;

// A section header: name 8, virtual size, virtual address, raw size, raw pointer, ...
struct Section {
    std::uint32_t vsize = 0, vaddr = 0, size = 0, rawptr = 0;
};
Section section_at(ByteView b, std::size_t at) { return {le32(b, at + 8), le32(b, at + 12), le32(b, at + 16), le32(b, at + 20)}; }

// The base relocation table of `relocs` ({address: type}), as PE writes it: a block for each 4 KB page with an entry for
// each address in it, padded to a multiple of four bytes with an entry of type 0.
Bytes reloc_table(const std::map<std::uint32_t, unsigned>& relocs) {
    Bytes out;
    auto it = relocs.begin();
    while (it != relocs.end()) {
        const std::uint32_t page = it->first & ~0xFFFu;
        std::vector<std::uint16_t> entries;
        for (; it != relocs.end() && (it->first & ~0xFFFu) == page; ++it) entries.push_back(static_cast<std::uint16_t>(it->second << 12 | (it->first & 0xFFF)));
        if (entries.size() % 2 != 0) entries.push_back(0);
        const std::size_t at = out.size();
        out.resize(at + 8 + entries.size() * 2);
        put32(out, at, page);
        put32(out, at + 4, static_cast<std::uint32_t>(8 + entries.size() * 2));
        for (std::size_t k = 0; k < entries.size(); ++k) put_le(out, at + 8 + 2 * k, entries[k], 2);
    }
    return out;
}

std::size_t c_strlen(ByteView b, std::size_t at, std::uint64_t where) {
    std::size_t n = 0;
    while (true) {
        need(at + n, 1, b.size(), where);
        if (b[at + n] == 0) return n;
        ++n;
    }
}

// ---- the resource tree, read and written as UPX's unpacker does ----------------------------------------------------------
// A directory (16 bytes, then an 8-byte entry for each child: its id or name, and where it is), three levels deep (type,
// name, language), each language a data entry (16 bytes: the data's address, its size, its code page). Written back: the
// directories and data entries in depth-first order from 0, then the names (a 16-bit length and UTF-16), the whole
// padded to four bytes.
struct ResNode {
    std::uint32_t id = 0;
    Bytes name;                                   // a named entry's string (length word included); empty: a number
    ResNode* parent = nullptr;
    Bytes header;                                 // a directory's 16 bytes, or a leaf's 16-byte data entry
    std::vector<std::unique_ptr<ResNode>> children;
    bool leaf = false;
    std::uint32_t newoffset = 0;
};

class ResTree {
public:
    ResTree(ByteView buffer, std::size_t start) : buf_(buffer), start_(start) { root_ = read(start_, nullptr, 0); }
    std::uint32_t dirsize() const { return align_up(dsize_ + ssize_, 4); }
    // The leaves, in the order UPX's unpacker visits them (each one read put in front of the list).
    const std::vector<ResNode*>& leaves() const { return leaves_; }
    Bytes build() const {
        Bytes out(dirsize(), 0);
        std::uint32_t bpos = 0, spos = dsize_;
        if (root_) write(*root_, out, bpos, spos, 0);
        return out;
    }
    static std::uint32_t type_of(const ResNode& leaf) { return leaf.parent->parent->id; }

private:
    std::unique_ptr<ResNode> read(std::size_t at, ResNode* parent, unsigned level) {
        auto node = std::make_unique<ResNode>();
        node->parent = parent;
        if (level == 3) {
            need(at, 16, buf_.size(), at);
            node->leaf = true;
            node->header.assign(buf_.begin() + static_cast<std::ptrdiff_t>(at), buf_.begin() + static_cast<std::ptrdiff_t>(at + 16));
            leaves_.insert(leaves_.begin(), node.get());
            dsize_ += 16;
            return node;
        }
        need(at, 16, buf_.size(), at);
        const unsigned n = le16(buf_, at + 12) + le16(buf_, at + 14);
        if (n == 0) throw FormatError(kReader, at, "a resource directory with no entries");
        node->header.assign(buf_.begin() + static_cast<std::ptrdiff_t>(at), buf_.begin() + static_cast<std::ptrdiff_t>(at + 16));
        node->children.resize(n);
        for (unsigned ic = n; ic-- > 0;) {
            const std::size_t e = at + 16 + 8 * ic;
            need(e, 8, buf_.size(), e);
            const std::uint32_t tnl = le32(buf_, e), child = le32(buf_, e + 4);
            if (((child & 0x80000000u) == 0) != (level == 2)) throw FormatError(kReader, e, "an unsupported resource structure");
            node->children[ic] = read(start_ + (child & 0x7FFFFFFFu), node.get(), level + 1);
            ResNode& c = *node->children[ic];
            c.id = tnl;
            if ((tnl & 0x80000000u) != 0) {
                const std::size_t p = start_ + (tnl & 0x7FFFFFFFu);
                need(p, 2, buf_.size(), p);
                const std::size_t len = 2 + 2 * static_cast<std::size_t>(le16(buf_, p));
                need(p, len, buf_.size(), p);
                c.name.assign(buf_.begin() + static_cast<std::ptrdiff_t>(p), buf_.begin() + static_cast<std::ptrdiff_t>(p + len));
                ssize_ += static_cast<std::uint32_t>(len);
            }
        }
        dsize_ += 16 + 8 * n;
        return node;
    }
    void write(const ResNode& node, Bytes& out, std::uint32_t& bpos, std::uint32_t& spos, unsigned level) const {
        if (level == 3) {
            if (bpos + 16 > out.size()) throw FormatError(kReader, bpos, "corrupted resources");
            std::copy(node.header.begin(), node.header.end(), out.begin() + bpos);
            if (node.newoffset != 0) put32(out, bpos, node.newoffset);
            bpos += 16;
            return;
        }
        const std::uint32_t n = static_cast<std::uint32_t>(node.children.size());
        if (bpos + 16 + 8 * n > out.size()) throw FormatError(kReader, bpos, "corrupted resources");
        const std::uint32_t at = bpos;
        std::copy(node.header.begin(), node.header.end(), out.begin() + at);
        bpos += 16 + 8 * n;
        for (std::uint32_t ic = 0; ic < n; ++ic) {
            const ResNode& c = *node.children[ic];
            std::uint32_t tnl = c.id;
            put32(out, at + 16 + 8 * ic + 4, bpos + (level < 2 ? 0x80000000u : 0));
            if (!c.name.empty()) {
                tnl = spos + 0x80000000u;
                if (spos + c.name.size() > out.size()) throw FormatError(kReader, spos, "corrupted resources");
                std::copy(c.name.begin(), c.name.end(), out.begin() + spos);
                spos += static_cast<std::uint32_t>(c.name.size());
            }
            put32(out, at + 16 + 8 * ic, tnl);
            write(c, out, bpos, spos, level + 1);
        }
    }

    ByteView buf_;
    std::size_t start_;
    std::unique_ptr<ResNode> root_;
    std::vector<ResNode*> leaves_;
    std::uint32_t dsize_ = 0, ssize_ = 0;
};

// ---- the export table, read from where UPX moved it and written back as UPX's unpacker does ------------------------------
// Written: the 40-byte directory, the address table, the name pointers, the ordinals, the DLL's name, the names, then the
// forwarders (a function whose address is inside the table names "DLL.Function").
// `section` is the packed file's third section, at address `section_vaddr`; the table is at `erva`, `esize` long.
Bytes build_exports(ByteView section, std::uint32_t section_vaddr, std::uint32_t erva, std::uint32_t esize, std::uint32_t newoffs) {
    const auto at_rva = [&](std::uint32_t rva, std::uint64_t n) -> std::size_t {
        if (rva < section_vaddr) throw FormatError(kReader, rva, "an export address before its section");
        need(rva - section_vaddr, n, section.size(), rva);
        return rva - section_vaddr;
    };
    const std::size_t e = at_rva(erva, 40);
    Bytes edir(section.begin() + static_cast<std::ptrdiff_t>(e), section.begin() + static_cast<std::ptrdiff_t>(e + 40));
    const std::uint32_t functions = le32(edir, 20), names = le32(edir, 24);
    const std::size_t addrtable = at_rva(le32(edir, 28), 4ull * functions), nameptrs = at_rva(le32(edir, 32), 4ull * names),
                      ordinals = at_rva(le32(edir, 36), 2ull * names);
    const auto str = [&](std::uint32_t rva) {
        const std::size_t at = at_rva(rva, 1);
        const std::size_t n = c_strlen(section, at, rva);
        return std::string(reinterpret_cast<const char*>(section.data() + at), n);
    };
    const std::string ename = str(le32(edir, 12));
    std::vector<std::string> name_of;
    for (std::uint32_t ic = 0; ic < names; ++ic) name_of.push_back(str(le32(section, nameptrs + 4 * ic)));
    std::vector<std::optional<std::string>> forwarder(functions);
    for (std::uint32_t ic = 0; ic < functions; ++ic) {
        const std::uint32_t fp = le32(section, addrtable + 4 * ic);
        if (fp >= erva && fp < erva + esize) forwarder[ic] = str(fp);
    }
    const ByteView base = section;
    const std::uint32_t functionp = 40, namep = functionp + 4 * functions, ordinalp = namep + 4 * names, enamep = ordinalp + 2 * names;
    std::uint32_t size = enamep + static_cast<std::uint32_t>(ename.size()) + 1;
    for (const std::string& s : name_of) size += static_cast<std::uint32_t>(s.size()) + 1;
    for (const auto& f : forwarder)
        if (f) size += static_cast<std::uint32_t>(f->size()) + 1;
    Bytes out(align_up(size, 4), 0);
    put32(edir, 28, newoffs + functionp);
    put32(edir, 36, newoffs + ordinalp);
    std::copy(base.begin() + ordinals, base.begin() + ordinals + 2 * names, out.begin() + ordinalp);
    put32(edir, 12, newoffs + enamep);
    std::copy(ename.begin(), ename.end(), out.begin() + enamep);
    put32(edir, 32, newoffs + namep);
    std::uint32_t at = enamep + static_cast<std::uint32_t>(ename.size()) + 1;
    for (std::uint32_t ic = 0; ic < names; ++ic) {
        std::copy(name_of[ic].begin(), name_of[ic].end(), out.begin() + at);
        put32(out, namep + 4 * ic, newoffs + at);
        at += static_cast<std::uint32_t>(name_of[ic].size()) + 1;
    }
    std::copy(base.begin() + addrtable, base.begin() + addrtable + 4 * functions, out.begin() + functionp);
    for (std::uint32_t ic = 0; ic < functions; ++ic)
        if (forwarder[ic]) {
            std::copy(forwarder[ic]->begin(), forwarder[ic]->end(), out.begin() + at);
            put32(out, functionp + 4 * ic, newoffs + at);
            at += static_cast<std::uint32_t>(forwarder[ic]->size()) + 1;
        }
    std::copy(edir.begin(), edir.end(), out.begin());
    return out;
}

}  // namespace

std::optional<PackHeader> find_pack_header(ByteView file) {
    for (std::size_t at = 0; at + kHeaderSize <= file.size(); ++at) {
        if (file[at] != 'U' || file[at + 1] != 'P' || file[at + 2] != 'X' || file[at + 3] != '!') continue;
        if (file[at + 4] < 10) continue;
        unsigned sum = 0;
        for (std::size_t k = 4; k < kHeaderSize - 1; ++k) sum += file[at + k];
        if (sum % 251 != file[at + kHeaderSize - 1]) continue;
        PackHeader h;
        h.at = at;
        h.version = file[at + 4];
        h.format = file[at + 5];
        h.method = file[at + 6];
        h.level = file[at + 7];
        h.u_adler = le32(file, at + 8);
        h.c_adler = le32(file, at + 12);
        h.u_len = le32(file, at + 16);
        h.c_len = le32(file, at + 20);
        h.u_file_size = le32(file, at + 24);
        h.filter = file[at + 28];
        h.filter_cto = file[at + 29];
        return h;
    }
    return std::nullopt;
}

Bytes nrv2b_decompress(ByteView src, std::size_t out_len) { return nrv_decompress(src, out_len, kNrv2bLe32); }

Bytes nrv_decompress(ByteView src, std::size_t out_len, std::uint8_t method) {
    if (method != kNrv2bLe32 && method != kNrv2dLe32 && method != kNrv2eLe32)
        throw FormatError(kReader, 0, std::format("UPX method {} is not one of the NRV methods (2, 5, 8)", method));
    const bool b = method == kNrv2bLe32, e = method == kNrv2eLe32;
    Bytes out;
    formats::claimed_size(out_len, src.size(), 0, kReader);
    out.reserve(formats::reserve_hint(out_len, src.size(), kReserveRatio));
    std::size_t in = 0;
    std::uint32_t bb = 0;
    unsigned bc = 0;
    const auto byte = [&]() -> std::uint8_t {
        if (in >= src.size()) throw TruncatedError(kReader, in, 1, 0);
        return src[in++];
    };
    const auto bit = [&]() -> std::uint32_t {
        if (bc == 0) {
            if (in + 4 > src.size()) throw TruncatedError(kReader, in, 4, src.size() - in);
            bb = le32(src, in);
            in += 4;
            bc = 32;
        }
        return (bb >> --bc) & 1;
    };
    const std::string_view name = b ? "NRV2B" : e ? "NRV2E" : "NRV2D";
    const auto too_long = [&](std::uint32_t length) {
        if (length > out_len) throw FormatError(kReader, in, std::format("{}: a match longer than the output", name));
    };
    std::uint32_t last_offset = 1;
    for (;;) {
        while (bit() != 0) {
            if (out.size() >= out_len) throw FormatError(kReader, in, std::format("{}: more output than the header says", name));
            out.push_back(byte());
        }
        // the offset's high part: NRV2B a plain gamma code; NRV2D and NRV2E one whose pairs may step back
        std::uint32_t offset = 1;
        for (;;) {
            offset = offset * 2 + bit();
            if (offset > 0x1000002) throw FormatError(kReader, in, std::format("{}: a match offset too large", name));
            if (bit() != 0) break;
            if (!b) offset = (offset - 1) * 2 + bit();
        }
        std::uint32_t length = 0;
        if (offset == 2) {
            offset = last_offset;
            if (!b) length = bit();
        } else {
            offset = (offset - 3) * 256 + byte();
            if (offset == 0xFFFFFFFF) break;
            if (!b) {   // (the offset's low bit is the length's first)
                length = (offset ^ 0xFFFFFFFF) & 1;
                offset >>= 1;
            }
            last_offset = ++offset;
        }
        if (b) {
            length = bit();
            length = length * 2 + bit();
            if (length == 0) {
                length = 1;
                do {
                    length = length * 2 + bit();
                    too_long(length);
                } while (bit() == 0);
                length += 2;
            }
            length += offset > 0xD00 ? 1 : 0;
        } else if (!e) {   // NRV2D
            length = length * 2 + bit();
            if (length == 0) {
                length = 1;
                do {
                    length = length * 2 + bit();
                    too_long(length);
                } while (bit() == 0);
                length += 2;
            }
            length += offset > 0x500 ? 1 : 0;
        } else {   // NRV2E
            if (length != 0) {
                length = 1 + bit();
            } else if (bit() != 0) {
                length = 3 + bit();
            } else {
                length = 1;
                do {
                    length = length * 2 + bit();
                    too_long(length);
                } while (bit() == 0);
                length += 3;
            }
            length += offset > 0x500 ? 1 : 0;
        }
        if (offset > out.size()) throw FormatError(kReader, in, std::format("{}: a match reaching before the output's start", name));
        if (out.size() + length + 1 > out_len) throw FormatError(kReader, in, std::format("{}: more output than the header says", name));
        const std::size_t from = out.size() - offset;
        for (std::uint32_t k = 0; k <= length; ++k) out.push_back(out[from + k]);
    }
    if (out.size() != out_len) throw FormatError(kReader, in, std::format("{}: {} bytes out, the header says {}", name, out.size(), out_len));
    if (in != src.size()) throw FormatError(kReader, in, std::format("{}: the stream ends with {} bytes left over", name, src.size() - in));
    return out;
}

namespace {

// LZMA's range decoder, reading its input only as each bit needs it (the classic decoder's order: normalize, then decode).
class RangeDecoder {
public:
    explicit RangeDecoder(ByteView src) : src_(src) {
        for (int k = 0; k < 5; ++k) code_ = code_ << 8 | next();
    }
    std::uint32_t bit(std::uint16_t& prob) {
        normalize();
        const std::uint32_t bound = (range_ >> 11) * prob;
        if (code_ < bound) {
            range_ = bound;
            prob = static_cast<std::uint16_t>(prob + ((2048 - prob) >> 5));
            return 0;
        }
        range_ -= bound;
        code_ -= bound;
        prob = static_cast<std::uint16_t>(prob - (prob >> 5));
        return 1;
    }
    std::uint32_t direct(unsigned n) {
        std::uint32_t v = 0;
        for (; n > 0; --n) {
            normalize();
            range_ >>= 1;
            v <<= 1;
            if (code_ >= range_) {
                code_ -= range_;
                v |= 1;
            }
        }
        return v;
    }
    std::uint32_t tree(std::uint16_t* probs, unsigned bits) {
        std::uint32_t m = 1;
        for (unsigned k = 0; k < bits; ++k) m = (m << 1) + bit(probs[m]);
        return m - (1u << bits);
    }
    std::uint32_t reverse(std::uint16_t* probs, unsigned bits) {
        std::uint32_t m = 1, v = 0;
        for (unsigned k = 0; k < bits; ++k) {
            const std::uint32_t b = bit(probs[m]);
            m = (m << 1) + b;
            v |= b << k;
        }
        return v;
    }
    std::size_t used() const { return at_; }

private:
    std::uint8_t next() {
        if (at_ >= src_.size()) throw TruncatedError(kReader, at_, 1, 0);
        return src_[at_++];
    }
    void normalize() {
        if (range_ < (1u << 24)) {
            range_ <<= 8;
            code_ = code_ << 8 | next();
        }
    }
    ByteView src_;
    std::size_t at_ = 0;
    std::uint32_t range_ = 0xFFFFFFFF, code_ = 0;
};

struct LzmaLength {
    std::uint16_t choice = 1024, choice2 = 1024;
    std::array<std::array<std::uint16_t, 8>, 16> low{}, mid{};
    std::array<std::uint16_t, 256> high{};
    LzmaLength() {
        for (auto& a : low) a.fill(1024);
        for (auto& a : mid) a.fill(1024);
        high.fill(1024);
    }
    std::uint32_t decode(RangeDecoder& rc, unsigned pos_state) {
        if (rc.bit(choice) == 0) return rc.tree(low[pos_state].data(), 3);
        if (rc.bit(choice2) == 0) return 8 + rc.tree(mid[pos_state].data(), 3);
        return 16 + rc.tree(high.data(), 8);
    }
};

}  // namespace

Bytes lzma_decompress(ByteView src, std::size_t out_len) {
    if (src.size() < 3) throw TruncatedError(kReader, 0, 3, src.size());
    const unsigned pb = src[0] & 7, lp = src[1] >> 4, lc = src[1] & 15;
    if (pb >= 5 || lp >= 5 || lc >= 9 || static_cast<unsigned>(src[0] >> 3) != lc + lp) throw FormatError(kReader, 0, "LZMA: bad properties");
    RangeDecoder rc(src.subspan(2));
    std::vector<std::uint16_t> is_match(12 << 4, 1024), is_rep(12, 1024), is_rep_g0(12, 1024), is_rep_g1(12, 1024), is_rep_g2(12, 1024),
        is_rep0_long(12 << 4, 1024), pos_slot(4 * 64, 1024), spec(114, 1024), align(16, 1024), literal(0x300u << (lc + lp), 1024);
    LzmaLength len_coder, rep_len_coder;
    Bytes out;
    formats::claimed_size(out_len, src.size(), 0, kReader);
    out.reserve(formats::reserve_hint(out_len, src.size(), kReserveRatio));
    unsigned state = 0;
    std::uint32_t rep0 = 1, rep1 = 1, rep2 = 1, rep3 = 1;
    std::uint8_t previous = 0;
    const std::uint32_t pos_mask = (1u << pb) - 1, lit_mask = (1u << lp) - 1;
    while (out.size() < out_len) {
        const std::size_t now = out.size();
        const unsigned pos_state = static_cast<unsigned>(now & pos_mask);
        if (rc.bit(is_match[(state << 4) + pos_state]) == 0) {
            std::uint16_t* probs = literal.data() + 0x300 * ((static_cast<std::uint32_t>(now & lit_mask) << lc) + (previous >> (8 - lc)));
            std::uint32_t symbol = 1;
            if (state >= 7) {
                if (rep0 > now) throw FormatError(kReader, rc.used(), "LZMA: a match before the output's start");
                std::uint32_t match = out[now - rep0];
                do {
                    const std::uint32_t match_bit = (match >> 7) & 1;
                    match <<= 1;
                    const std::uint32_t b = rc.bit(probs[0x100 + (match_bit << 8) + symbol]);
                    symbol = symbol << 1 | b;
                    if (match_bit != b) break;
                } while (symbol < 0x100);
            }
            while (symbol < 0x100) symbol = symbol << 1 | rc.bit(probs[symbol]);
            previous = static_cast<std::uint8_t>(symbol);
            out.push_back(previous);
            state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
            continue;
        }
        std::uint32_t len = 0;
        if (rc.bit(is_rep[state]) != 0) {
            if (now == 0) throw FormatError(kReader, rc.used(), "LZMA: a repeat before any output");
            if (rc.bit(is_rep_g0[state]) == 0) {
                if (rc.bit(is_rep0_long[(state << 4) + pos_state]) == 0) {   // one byte at the last distance
                    state = state < 7 ? 9 : 11;
                    previous = out[now - rep0];
                    out.push_back(previous);
                    continue;
                }
            } else {
                std::uint32_t distance = 0;
                if (rc.bit(is_rep_g1[state]) == 0) {
                    distance = rep1;
                } else {
                    if (rc.bit(is_rep_g2[state]) == 0) {
                        distance = rep2;
                    } else {
                        distance = rep3;
                        rep3 = rep2;
                    }
                    rep2 = rep1;
                }
                rep1 = rep0;
                rep0 = distance;
            }
            len = rep_len_coder.decode(rc, pos_state);
            state = state < 7 ? 8 : 11;
        } else {
            rep3 = rep2;
            rep2 = rep1;
            rep1 = rep0;
            len = len_coder.decode(rc, pos_state);
            state = state < 7 ? 7 : 10;
            const std::uint32_t slot = rc.tree(pos_slot.data() + 64 * std::min<std::uint32_t>(len, 3), 6);
            std::uint32_t distance = slot;
            if (slot >= 4) {
                const unsigned direct = (slot >> 1) - 1;
                distance = (2 | (slot & 1)) << direct;
                if (slot < 14) {
                    distance += rc.reverse(spec.data() + distance - slot - 1, direct);
                } else {
                    distance += rc.direct(direct - 4) << 4;
                    distance += rc.reverse(align.data(), 4);
                }
            }
            rep0 = distance + 1;
            if (rep0 == 0) break;   // (the end marker)
        }
        len += 2;
        if (rep0 > now) throw FormatError(kReader, rc.used(), "LZMA: a match before the output's start");
        if (now + len > out_len) throw FormatError(kReader, rc.used(), "LZMA: more output than the header says");
        for (std::uint32_t k = 0; k < len; ++k) out.push_back(out[out.size() - rep0]);
        previous = out.back();
    }
    if (out.size() != out_len) throw FormatError(kReader, rc.used(), std::format("LZMA: {} bytes out, the header says {}", out.size(), out_len));
    if (2 + rc.used() != src.size()) throw FormatError(kReader, rc.used(), std::format("LZMA: the stream ends with {} bytes left over", src.size() - 2 - rc.used()));
    return out;
}

Bytes decompress(ByteView file, const PackHeader& header) {
    if (header.method != kNrv2bLe32 && header.method != kNrv2dLe32 && header.method != kNrv2eLe32 && header.method != kLzma)
        throw FormatError(kReader, header.at, std::format("UPX method {} is not one this reads (NRV2B 2, NRV2D 5, NRV2E 8, LZMA 14)", header.method));
    const std::size_t at = header.at + kHeaderSize;
    need(at, header.c_len, file.size(), at);
    const ByteView stream = file.subspan(at, header.c_len);
    if (crypto::adler32(stream) != header.c_adler) throw FormatError(kReader, at, "the packed data's checksum is not the header's");
    return header.method == kLzma ? lzma_decompress(stream, header.u_len) : nrv_decompress(stream, header.u_len, header.method);
}

void unfilter(std::span<std::uint8_t> code, std::uint8_t id, std::uint8_t cto, std::uint32_t addvalue) {
    if (id == 0) return;
    // the families a Windows file can carry: ct32 (0x11-0x16: no marker; 0x14-0x16 big-endian), cto32 (0x24-0x26: big-endian,
    // the operand's first byte the marker), ctok (0x46, 0x49: cto32 with jumps, and 0x49 conditional jumps too)
    bool e8 = false, e9 = false, jcc = false, big = false, marked = false;
    switch (id) {
        case 0x11: case 0x14: e8 = true; break;
        case 0x12: case 0x15: e9 = true; break;
        case 0x13: case 0x16: e8 = e9 = true; break;
        case 0x24: e8 = marked = true; break;
        case 0x25: e9 = marked = true; break;
        case 0x26: case 0x46: e8 = e9 = marked = true; break;
        case 0x49: e8 = e9 = jcc = marked = true; break;
        default: throw FormatError(kReader, 0, std::format("UPX filter {:#04x} is not one this undoes yet (0x11-0x16, 0x24-0x26, 0x46, 0x49)", id));
    }
    big = id >= 0x14;
    if (code.size() < 6) return;
    const std::size_t size5 = code.size() - 5;
    const std::uint32_t marker = marked ? static_cast<std::uint32_t>(cto) << 24 : 0;
    std::size_t lastcall = 0;
    for (std::size_t ic = 0; ic < size5; ++ic) {
        const bool call = (e8 && code[ic] == 0xE8) || (e9 && code[ic] == 0xE9);
        const bool cond_jump = jcc && lastcall != ic && ic >= 1 && code[ic - 1] == 0x0F && code[ic] >= 0x80 && code[ic] <= 0x8F;
        if (!call && !cond_jump) continue;
        if (marked && code[ic + 1] != cto) continue;
        const std::uint32_t jc = big ? be32(code, ic + 1) : le32(code, ic + 1);
        put32(code, ic + 1, jc - static_cast<std::uint32_t>(ic) - 1 - addvalue - marker);
        ic += 4;
        lastcall = ic + 1;
    }
}

std::vector<std::uint32_t> unoptimize_relocs(ByteView stream, std::span<std::uint8_t> image, int bits, std::size_t* used) {
    std::vector<std::uint32_t> out;
    std::size_t at = 0;
    std::uint32_t pc = static_cast<std::uint32_t>(-4);
    const std::size_t width = bits == 64 ? 8 : 4;
    for (;;) {
        need(at, 1, stream.size(), at);
        if (stream[at] == 0) break;
        std::uint32_t delta = 0;
        if (stream[at] < 0xF0) {
            delta = stream[at++];
        } else {
            need(at, 3, stream.size(), at);
            delta = static_cast<std::uint32_t>(stream[at] & 0x0F) * 0x10000 + le16(stream, at + 1);
            at += 3;
            if (delta == 0) {
                need(at, 4, stream.size(), at);
                delta = le32(stream, at);
                at += 4;
            }
        }
        if (static_cast<std::int32_t>(delta) < 4) throw FormatError(kReader, at, "UPX relocations: overlapping fixups");
        pc += delta;
        if (static_cast<std::uint64_t>(pc) + width > image.size()) throw FormatError(kReader, at, std::format("UPX relocations: {:#x} is outside the image", pc));
        out.push_back(pc);
        std::reverse(image.begin() + pc, image.begin() + pc + static_cast<std::ptrdiff_t>(width));   // (big-endian back to little-endian)
    }
    if (used != nullptr) *used = at + 1;
    return out;
}

Unpacked unpack(ByteView file) {
    const std::optional<PackHeader> found = find_pack_header(file);
    if (!found) throw FormatError(kReader, 0, "not packed by UPX: no pack header");
    const PackHeader& ph = *found;
    // the packed file's own headers
    need(0x3C, 4, file.size(), 0x3C);
    const std::size_t pe = le32(file, 0x3C);
    need(pe, 24 + 2, file.size(), pe);
    if (le32(file, pe) != 0x00004550) throw FormatError(kReader, pe, "not a PE file");
    PeHeader ht;
    ht.plus = le16(file, pe + 24) == 0x20B;
    need(pe, ht.size(), file.size(), pe);
    const unsigned iobjs = le16(file, pe + PeHeader::kObjects);
    const std::size_t isec_at = pe + 24 + le16(file, pe + 20);
    need(isec_at, static_cast<std::size_t>(iobjs) * 40, file.size(), isec_at);
    std::vector<Section> isection;
    for (unsigned k = 0; k < iobjs; ++k) isection.push_back(section_at(file, isec_at + 40 * k));
    if (iobjs < 2) throw FormatError(kReader, isec_at, "a UPX-packed program has at least two sections");
    const std::uint32_t ifilealign = le32(file, pe + PeHeader::kFileAlign);
    if (ifilealign == 0) throw FormatError(kReader, pe, "unexpected value in the PE header (file alignment 0)");
    const auto idir = [&](std::size_t d) { return le32(file, pe + ht.dirs() + 8 * d); };
    const std::uint16_t iflags = le16(file, pe + PeHeader::kFlags);
    const std::uint64_t file_end = align_up(isection.back().rawptr + isection.back().size, ifilealign);
    const std::uint64_t overlay = file.size() > file_end ? file.size() - file_end : 0;

    // the program
    Bytes obuf = decompress(file, ph);
    need(ph.u_len - 4, 4, obuf.size(), 0);
    std::size_t extra = le32(obuf, ph.u_len - 4);
    need(extra, ht.size(), obuf.size(), extra);
    Bytes oh(obuf.begin() + static_cast<std::ptrdiff_t>(extra), obuf.begin() + static_cast<std::ptrdiff_t>(extra + ht.size()));
    extra += ht.size();
    const unsigned objs = le16(oh, PeHeader::kObjects);
    if (objs == 0 || (iobjs > 2 && isection[2].size == 0)) throw FormatError(kReader, extra, "unexpected value in the PE header");
    need(extra, static_cast<std::size_t>(objs) * 40, obuf.size(), extra);
    const Bytes osection_raw(obuf.begin() + static_cast<std::ptrdiff_t>(extra), obuf.begin() + static_cast<std::ptrdiff_t>(extra + objs * 40));
    std::vector<Section> osection;
    for (unsigned k = 0; k < objs; ++k) osection.push_back(section_at(osection_raw, 40 * k));
    extra += static_cast<std::size_t>(objs) * 40;
    const std::uint32_t rvamin = osection[0].vaddr;
    const auto odir_at = [&](std::size_t d) { return ht.dirs() + 8 * d; };
    const auto odaddr = [&](std::size_t d) { return le32(oh, odir_at(d)); };
    const auto odsize = [&](std::size_t d) { return le32(oh, odir_at(d) + 4); };
    const auto set_dir = [&](std::size_t d, std::uint32_t addr, std::uint32_t size) {
        put32(oh, odir_at(d), addr);
        put32(oh, odir_at(d) + 4, size);
    };
    // the section UPX keeps uncompressed (its loader's imports, and the names the program's imports take)
    ByteView keep;
    if (iobjs > 2) {
        need(isection[2].rawptr, isection[2].size, file.size(), isec_at + 80);
        keep = file.subspan(isection[2].rawptr, isection[2].size);
    }

    // the code, unfiltered
    if (ph.filter != 0) {
        const std::uint32_t codebase = le32(oh, PeHeader::kCodeBase), codesize = le32(oh, PeHeader::kCodeSize);
        if (codebase < rvamin) throw FormatError(kReader, extra, "the code begins before the first section");
        need(codebase - rvamin, codesize, obuf.size(), extra);
        unfilter(std::span(obuf).subspan(codebase - rvamin, codesize), ph.filter, ph.filter_cto, codebase - rvamin);
    }
    if ((iflags & kRelocsStripped) != 0) {
        put_le(oh, PeHeader::kFlags, le16(oh, PeHeader::kFlags) | kRelocsStripped, 2);
        set_dir(kDirBaseReloc, 0, 0);
    }
    const auto obuf_at = [&](std::uint32_t rva, std::size_t n) -> std::size_t {
        if (rva < rvamin) throw FormatError(kReader, rva, "an address before the first section");
        need(rva - rvamin, n, obuf.size(), rva);
        return rva - rvamin;
    };

    // the imports
    const int width = ht.plus ? 8 : 4;
    const std::uint64_t ord_mask = ht.plus ? 1ull << 63 : 1ull << 31;
    if (odaddr(kDirImport) != 0 && odsize(kDirImport) > 20) {
        need(extra, 8, obuf.size(), extra);
        const std::size_t imdata = le32(obuf, extra);
        const std::uint32_t inamespos = le32(obuf, extra + 4);
        extra += 8;
        if (iobjs <= 2) throw FormatError(kReader, isec_at, "the imports' names should be in the third section");
        if (idir(kDirImport) < isection[2].vaddr) throw FormatError(kReader, pe, "the loader's imports are not in the third section");
        const std::size_t import = idir(kDirImport) - isection[2].vaddr;
        const auto dll_name = [&](std::uint32_t offset) {
            const std::size_t at = import + offset;
            const std::size_t n = c_strlen(keep, at, at);
            return std::pair{at, n};
        };
        // the length of the DLL names, for where the imported names follow them
        std::uint32_t sdllnames = 0;
        std::size_t p = imdata;
        for (;; ++p) {
            need(p, 4, obuf.size(), p);
            if (le32(obuf, p) == 0) break;
            sdllnames += static_cast<std::uint32_t>(dll_name(le32(obuf, p)).second + 1);
            for (p += 8;;) {
                need(p, 1, obuf.size(), p);
                if (obuf[p] == 0) break;
                if (obuf[p] == 1) p += 1 + c_strlen(obuf, p + 1, p) + 1;
                else if (obuf[p] == 0xFF) p += 3;
                else p += 5;
            }
        }
        sdllnames = align_up(sdllnames, 2);
        std::size_t im = obuf_at(odaddr(kDirImport), 20);
        std::size_t dllnames = inamespos != 0 ? obuf_at(inamespos, 0) : 0;
        const std::size_t names_start = dllnames + sdllnames;
        std::size_t names = names_start;
        for (p = imdata; le32(obuf, p) != 0; ++p) {
            const auto [dname, dlen] = dll_name(le32(obuf, p));
            const std::uint32_t iatoffs = le32(obuf, p + 4) + rvamin;
            need(im, 20, obuf.size(), im);
            if (inamespos != 0) {
                need(dllnames, dlen + 1, obuf.size(), dllnames);
                std::memcpy(obuf.data() + dllnames, keep.data() + dname, dlen + 1);
                put32(obuf, im + 12, static_cast<std::uint32_t>(dllnames) + rvamin);
                dllnames += dlen + 1;
            } else {
                const std::size_t to = obuf_at(le32(obuf, im + 12), dlen + 1);
                std::memcpy(obuf.data() + to, keep.data() + dname, dlen + 1);
            }
            put32(obuf, im + 16, iatoffs);
            std::size_t slot = obuf_at(iatoffs, static_cast<std::size_t>(width));
            for (p += 8; obuf[p] != 0; slot += static_cast<std::size_t>(width)) {
                need(slot, static_cast<std::size_t>(width), obuf.size(), slot);
                if (obuf[p] == 1) {
                    const std::size_t ilen = c_strlen(obuf, p + 1, p) + 1;
                    ++p;
                    if (inamespos != 0) {
                        if (((names - names_start) & 1) != 0) names -= 1;
                        need(names + 2, ilen, obuf.size(), names);
                        std::memmove(obuf.data() + names + 2, obuf.data() + p, ilen);
                        put_le(obuf, slot, static_cast<std::uint64_t>(names) + rvamin, width);
                        names += 2 + ilen;
                    } else {
                        const std::uint64_t hint = width == 8 ? le64(obuf, slot) : le32(obuf, slot);
                        const std::size_t to = obuf_at(static_cast<std::uint32_t>(hint + 2), ilen);
                        std::memmove(obuf.data() + to, obuf.data() + p, ilen);
                    }
                    p += ilen;
                } else if (obuf[p] == 0xFF) {
                    need(p, 3, obuf.size(), p);
                    put_le(obuf, slot, le16(obuf, p + 1) + ord_mask, width);
                    p += 3;
                } else {
                    need(p, 5, obuf.size(), p);
                    const std::size_t from = import + le32(obuf, p + 1);
                    need(from, static_cast<std::size_t>(width), keep.size(), from);
                    put_le(obuf, slot, width == 8 ? le64(keep, from) : le32(keep, from), width);
                    p += 5;
                }
                need(p, 1, obuf.size(), p);
            }
            need(slot, static_cast<std::size_t>(width), obuf.size(), slot);
            put_le(obuf, slot, 0, width);
            im += 20;
        }
    }

    // the relocations
    if (odaddr(kDirBaseReloc) != 0 && odsize(kDirBaseReloc) != 0 && (le16(oh, PeHeader::kFlags) & kRelocsStripped) == 0) {
        if (odsize(kDirBaseReloc) == 8) {
            const std::size_t at = obuf_at(odaddr(kDirBaseReloc), 8);
            put32(obuf, at, 0);
            put32(obuf, at + 4, 8);
        } else {
            need(extra, 5, obuf.size(), extra);
            const std::size_t crelocs = le32(obuf, extra);
            const std::uint8_t big = obuf[extra + 4];
            extra += 5;
            need(crelocs, 1, obuf.size(), crelocs);
            std::size_t used = 0;
            const Bytes stream(obuf.begin() + static_cast<std::ptrdiff_t>(crelocs), obuf.end());
            const std::vector<std::uint32_t> positions = unoptimize_relocs(stream, obuf, ht.plus ? 64 : 32, &used);
            std::map<std::uint32_t, unsigned> rel;
            if ((big & 6) != 0) {   // 16-bit relocations, zero-ended lists of 32-bit addresses after the packed ones
                std::size_t q = crelocs + used;
                for (; (need(q, 4, obuf.size(), q), le32(obuf, q)) != 0; q += 4) rel[le32(obuf, q) + rvamin] = (big & 4) != 0 ? 2 : 1;
                if ((big & 6) == 6)
                    for (q += 4; (need(q, 4, obuf.size(), q), le32(obuf, q)) != 0; q += 4) rel[le32(obuf, q) + rvamin] = 1;
            }
            const std::uint64_t image_base = ht.plus ? le64(oh, ht.image_base()) : le32(oh, ht.image_base());
            for (const std::uint32_t pos : positions) {
                if (ht.plus) put_le(obuf, pos, le64(obuf, pos) + image_base + rvamin, 8);
                else put_le(obuf, pos, le32(obuf, pos) + image_base + rvamin, 4);
                rel[rvamin + pos] = ht.plus ? 10 : 3;
            }
            const Bytes table = reloc_table(rel);
            const std::size_t at = obuf_at(odaddr(kDirBaseReloc), table.size());
            std::copy(table.begin(), table.end(), obuf.begin() + static_cast<std::ptrdiff_t>(at));
            put32(oh, odir_at(kDirBaseReloc) + 4, static_cast<std::uint32_t>(table.size()));
        }
    }
    // (thread-local storage needs nothing)
    // the exports a DLL's packing moved into the third section, written back where they were
    if (odsize(kDirExport) != 0 && odaddr(kDirExport) != idir(kDirExport)) {
        if (iobjs <= 2 || idir(kDirExport) < isection[2].vaddr) throw FormatError(kReader, pe, "the moved exports should be in the third section");
        const Bytes table = build_exports(keep, isection[2].vaddr, idir(kDirExport), le32(file, pe + ht.dirs() + 8 * kDirExport + 4), odaddr(kDirExport));
        const std::size_t at = obuf_at(odaddr(kDirExport), table.size());
        std::copy(table.begin(), table.end(), obuf.begin() + static_cast<std::ptrdiff_t>(at));
    }
    // the resources UPX kept uncompressed (after its own copy of the directory, each after its original address), back
    // where they were, and the directory written again when UPX cleared it
    if (odsize(kDirResource) != 0 && le32(file, pe + ht.dirs() + 8 * kDirResource + 4) != 0) {
        need(extra, 2, obuf.size(), extra);
        std::uint16_t icondir_count = le16(obuf, extra);
        extra += 2;
        // (as UPX reads it: the fourth section's bytes when there is one, else the third's, addressed from the last section's)
        if (iobjs <= 2) throw FormatError(kReader, isec_at, "the resources should be in the third or fourth section");
        const Section& held = isection[iobjs > 3 ? 3 : 2];
        Section last = isection.back();
        need(held.rawptr, held.size, file.size(), isec_at);
        const ByteView rsrc = file.subspan(held.rawptr, held.size);
        const std::uint32_t vaddr = idir(kDirResource);
        if (vaddr < last.vaddr || vaddr - last.vaddr > rsrc.size()) throw FormatError(kReader, pe, "corrupted PE header (resources)");
        ResTree tree(rsrc, vaddr - last.vaddr);
        for (ResNode* leaf : tree.leaves()) {
            const std::uint32_t offs = le32(leaf->header, 0);
            if (offs <= vaddr) continue;
            const std::uint32_t size = align_up(le32(leaf->header, 4), 4);
            need(offs - last.vaddr - 4, 4 + static_cast<std::uint64_t>(size), rsrc.size(), offs);
            const std::uint32_t origoffs = le32(rsrc, offs - last.vaddr - 4);
            leaf->newoffset = origoffs;
            const std::size_t to = obuf_at(origoffs, size);
            std::copy(rsrc.begin() + (offs - last.vaddr), rsrc.begin() + (offs - last.vaddr) + size, obuf.begin() + static_cast<std::ptrdiff_t>(to));
            if (icondir_count != 0 && ResTree::type_of(*leaf) == 14) {   // (RT_GROUP_ICON: UPX had cut its count to one)
                put_le(obuf, to + 4, icondir_count, 2);
                icondir_count = 0;
            }
        }
        if (tree.dirsize() != 0) {
            const Bytes dir = tree.build();
            const std::size_t at = obuf_at(odaddr(kDirResource), 16);
            if (le32(obuf, at + 12) == 0) {
                need(at, dir.size(), obuf.size(), at);
                std::copy(dir.begin(), dir.end(), obuf.begin() + static_cast<std::ptrdiff_t>(at));
            }
        }
    }

    set_dir(kDirDebug, 0, 0);
    set_dir(kDirIat, 0, 0);
    set_dir(kDirBoundImport, 0, 0);
    const std::uint32_t filealign = le32(oh, PeHeader::kFileAlign);
    put32(oh, PeHeader::kHeaderSize, align_up(static_cast<std::uint32_t>(pe + ht.size() + objs * 40), filealign));
    put32(oh, PeHeader::kChecksum, 0);

    // the file: the stub, the headers, the sections, the overlay
    Unpacked u;
    u.header = ph;
    Bytes& out = u.file;
    out.assign(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(pe));
    out.insert(out.end(), oh.begin(), oh.end());
    out.insert(out.end(), osection_raw.begin(), osection_raw.end());
    unsigned first = 0;
    while (first < objs && osection[first].rawptr == 0) ++first;
    {   // the offsets and sizes are the packed file's record of the original's headers: what they add up to is checked before it is made
        std::uint64_t total = out.size() + overlay;
        if (first < objs) total = std::max<std::uint64_t>(total, std::uint64_t{osection[first].rawptr} + overlay);
        for (const Section& s : osection)
            if (s.rawptr != 0) total += align_up(s.size, filealign);   // (as the copy below counts them)
        formats::claimed_size(total, file.size(), 0, kReader, isec_at);
    }
    if (first < objs && osection[first].rawptr > out.size()) out.resize(osection[first].rawptr, 0);
    for (const Section& s : osection) {
        if (s.rawptr == 0) continue;
        const std::uint32_t n = align_up(s.size, filealign);
        const std::size_t from = s.vaddr - rvamin;
        for (std::uint32_t k = 0; k < n; ++k) out.push_back(from + k < obuf.size() ? obuf[from + k] : 0);
    }
    out.insert(out.end(), file.end() - static_cast<std::ptrdiff_t>(overlay), file.end());
    return u;
}

}  // namespace cb::formats::upx

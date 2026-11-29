// formats/upx.cpp -- see upx.hpp.
#include "formats/upx.hpp"

#include <algorithm>
#include <format>
#include <string_view>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "formats/pe.hpp"

namespace cb::formats::upx {

namespace {

constexpr std::string_view kReader = "upx";
constexpr std::size_t kHeaderSize = 32;

std::uint32_t le32(ByteView b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 | static_cast<std::uint32_t>(b[at + 2]) << 16 |
           static_cast<std::uint32_t>(b[at + 3]) << 24;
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

Bytes nrv2b_decompress(ByteView src, std::size_t out_len) {
    Bytes out;
    out.reserve(out_len);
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
    std::uint32_t last_offset = 1;
    for (;;) {
        while (bit() != 0) {
            if (out.size() >= out_len) throw FormatError(kReader, in, "NRV2B: more output than the header says");
            out.push_back(byte());
        }
        std::uint32_t offset = 1;
        do {
            offset = offset * 2 + bit();
            if (offset > 0x1000002) throw FormatError(kReader, in, "NRV2B: a match offset too large");
        } while (bit() == 0);
        if (offset == 2) {
            offset = last_offset;
        } else {
            offset = (offset - 3) * 256 + byte();
            if (offset == 0xFFFFFFFF) break;
            last_offset = ++offset;
        }
        std::uint32_t length = bit();
        length = length * 2 + bit();
        if (length == 0) {
            length = 1;
            do {
                length = length * 2 + bit();
                if (length > out_len) throw FormatError(kReader, in, "NRV2B: a match longer than the output");
            } while (bit() == 0);
            length += 2;
        }
        length += offset > 0xD00 ? 1 : 0;
        if (offset > out.size()) throw FormatError(kReader, in, "NRV2B: a match reaching before the output's start");
        if (out.size() + length + 1 > out_len) throw FormatError(kReader, in, "NRV2B: more output than the header says");
        const std::size_t from = out.size() - offset;
        for (std::uint32_t k = 0; k <= length; ++k) out.push_back(out[from + k]);
    }
    if (out.size() != out_len) throw FormatError(kReader, in, std::format("NRV2B: {} bytes out, the header says {}", out.size(), out_len));
    if (in != src.size()) throw FormatError(kReader, in, std::format("NRV2B: the stream ends with {} bytes left over", src.size() - in));
    return out;
}

Bytes decompress(ByteView file, const PackHeader& header) {
    if (header.method != kNrv2bLe32)
        throw FormatError(kReader, header.at, std::format("UPX method {} is not one this reads yet (NRV2B, method 2)", header.method));
    const pe::Image image = pe::Image::parse(file, "upx");
    const pe::Section* packed = nullptr;
    for (const pe::Section& s : image.sections())
        if (s.raw_size > 0) {
            packed = &s;
            break;
        }
    if (packed == nullptr) throw FormatError(kReader, 0, "no section holds the packed data");
    if (header.c_len > packed->raw_size || static_cast<std::uint64_t>(packed->raw_ptr) + header.c_len > file.size())
        throw TruncatedError(kReader, packed->raw_ptr, header.c_len, std::min<std::uint64_t>(packed->raw_size, file.size() - packed->raw_ptr));
    const ByteView stream = file.subspan(packed->raw_ptr, header.c_len);
    if (crypto::adler32(stream) != header.c_adler)
        throw FormatError(kReader, packed->raw_ptr, std::format("the packed data's checksum is not the header's (section {})", packed->name));
    return nrv2b_decompress(stream, header.u_len);
}

}  // namespace cb::formats::upx

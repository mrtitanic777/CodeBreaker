// Texture fetch decode, guest layout and the untile shader (see texture.h). Spec: analysis/xenos/05a (fetch constant),
// 05b §1 (formats, signs, endian), §2 (tiling, strides, packed mips, extents). Xenia (BSD-3, texture_util.cc,
// texture_load*.xesli) was read for behaviour; the XDK's XG library generated the layout test cases
// (tools/xdk_texture_ref). The code is our own.

#include "gpu/texture.h"

#include "gpu/resolve.h"

#include <algorithm>
#include <bit>
#include <format>
#include <map>
#include <tuple>

namespace gpu
{
    namespace
    {
        const char* const kTextureFormatNames[64] = {
            "1_REVERSE", "1", "8", "1_5_5_5", "5_6_5", "6_5_5", "8_8_8_8", "2_10_10_10", "8_A", "8_B", "8_8",
            "Cr_Y1_Cb_Y0_REP", "Y1_Cr_Y0_Cb_REP", "16_16_EDRAM", "8_8_8_8_A", "4_4_4_4", "10_11_11", "11_11_10",
            "DXT1", "DXT2_3", "DXT4_5", "16_16_16_16_EDRAM", "24_8", "24_8_FLOAT", "16", "16_16", "16_16_16_16",
            "16_EXPAND", "16_16_EXPAND", "16_16_16_16_EXPAND", "16_FLOAT", "16_16_FLOAT", "16_16_16_16_FLOAT", "32",
            "32_32", "32_32_32_32", "32_FLOAT", "32_32_FLOAT", "32_32_32_32_FLOAT", "32_AS_8", "32_AS_8_8",
            "16_MPEG", "16_16_MPEG", "8_INTERLACED", "32_AS_8_INTERLACED", "32_AS_8_8_INTERLACED", "16_INTERLACED",
            "16_MPEG_INTERLACED", "16_16_MPEG_INTERLACED", "DXN", "8_8_8_8_AS_16_16_16_16", "DXT1_AS_16_16_16_16",
            "DXT2_3_AS_16_16_16_16", "DXT4_5_AS_16_16_16_16", "2_10_10_10_AS_16_16_16_16", "10_11_11_AS_16_16_16_16",
            "11_11_10_AS_16_16_16_16", "32_32_32_FLOAT", "DXT3A", "DXT5A", "CTX1", "DXT3A_AS_1_1_1_1",
            "8_8_8_8_GAMMA_EDRAM", "2_10_10_10_FLOAT_EDRAM",
        };

        int32_t SignExtend(uint32_t value, uint32_t bits)
        {
            const uint32_t shift = 32 - bits;
            return int32_t(value << shift) >> shift;
        }

        uint32_t Log2Ceil(uint32_t v) { return v <= 1 ? 0 : 32 - std::countl_zero(v - 1); }
        uint32_t Log2Floor(uint32_t v) { return 31 - std::countl_zero(v); }
        uint32_t NextPow2(uint32_t v) { return 1u << Log2Ceil(v); }
        uint32_t Align(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }

        constexpr uint32_t kNotPacked = ~0u;

        // First packed level (05b §2.5): the level whose smaller side is 16 texels or less.
        uint32_t PackedLevel(const TextureFetch& f)
        {
            if (!f.packedMips)
                return kNotPacked;
            const uint32_t size = Log2Ceil(std::min(f.width, f.height));
            return size > 4 ? size - 4 : 0;
        }

        // Position of packed level `level` inside its tail, in texels (= blocks for the implemented formats).
        void PackedOffset(uint32_t width, uint32_t height, uint32_t level, uint32_t& x, uint32_t& y)
        {
            const uint32_t lw = Log2Ceil(width), lh = Log2Ceil(height);
            const uint32_t smaller = std::min(lw, lh);
            const uint32_t first = smaller > 4 ? smaller - 4 : 0;
            const uint32_t p = level - first;
            x = y = 0;
            if (p < 3)
            {
                if (lw > lh)
                    y = 16u >> p; // wider than tall: the first three packed levels stack vertically
                else
                    x = 16u >> p;
            }
            else if (lw > lh)
                x = (1u << (lw - first)) >> (p - 2);
            else
                y = (1u << (lh - first)) >> (p - 2);
        }

        struct Storage
        {
            uint32_t pitchBlocks, rowBytes, rows;
        };

        // Strides of the base level's storage or of mip storage `level` (05b §2.4).
        // Strides in blocks: a texel, or a 4x4 block of a DXT format.
        Storage StorageOf(const TextureFetch& f, bool base, uint32_t level)
        {
            const uint32_t bytes = TextureBytesPerTexel(f.format), block = TextureBlockSize(f.format);
            const uint32_t rowTexels = base ? f.pitch : std::max(NextPow2(f.width) >> level, 1u);
            const uint32_t rowsTexels = base ? f.height : std::max(NextPow2(f.height) >> level, 1u);
            Storage s;
            s.pitchBlocks = Align((rowTexels + block - 1) / block, 32);
            s.rowBytes = s.pitchBlocks * bytes;
            if (!f.tiled && !base)
                s.rowBytes = Align(s.rowBytes, 256);
            s.rows = Align((rowsTexels + block - 1) / block, 32);
            return s;
        }
    }

    const char* TextureFormatName(uint32_t format) { return kTextureFormatNames[format & 63]; }

    uint32_t TextureBytesPerTexel(uint32_t format)
    {
        switch (format)
        {
        case 2: case 8: case 9: return 1;                // k_8, k_8_A, k_8_B
        case 10: case 3: case 4: case 15: return 2;      // k_8_8, k_1_5_5_5, k_5_6_5, k_4_4_4_4
        case 18: case 51: return 8;                      // DXT1: per 4x4 block
        case 19: case 20: case 52: case 53: case 49: return 16; // DXT2_3, DXT4_5, DXN: per 4x4 block
        case 30: return 2;                               // k_16_FLOAT
        case 26: return 8;                               // k_16_16_16_16
        case 37: case 29: case 32: return 8;             // k_32_32_FLOAT, k_16_16_16_16_EXPAND / _FLOAT (four halves)
        case 38: return 16;                              // k_32_32_32_32_FLOAT
        default: return 4;
        }
    }

    uint32_t TextureComponents(uint32_t format)
    {
        switch (format)
        {
        case 2: case 8: case 9: return 1;
        case 10: case 25: case 37: return 2;
        case 22: case 23: case 36: return 1;
        case 4: return 3;                                // k_5_6_5: no W
        default: return 4;
        }
    }

    uint32_t TextureBlockSize(uint32_t format)
    {
        const uint32_t kind = TextureUntileKind(format);
        return (kind >= kUntileDxt1 && kind <= kUntileDxt4_5) || kind == kUntileDxn ? 4 : 1;
    }

    uint32_t TextureUntileKind(uint32_t format)
    {
        switch (format)
        {
        case 3: case 4: case 15: return kUntilePacked16;
        case 18: case 51: return kUntileDxt1;
        case 19: case 52: return kUntileDxt2_3;
        case 20: case 53: return kUntileDxt4_5;
        case 22: return kUntileDepth24;
        case 23: return kUntileDepth24Float;
        case 36: case 37: case 38: return kUntileFloat32;
        case 29: case 32: return kUntileHalf4;
        case 28: case 30: case 31: return kUntileHalf2;
        case 26: return kUntile16x4;
        case 49: return kUntileDxn;
        case 7: case 54: return kUntile2_10_10_10;
        default: return kUntilePlain;
        }
    }

    uint32_t TexturePackedWidths(uint32_t format)
    {
        // The packed 16-bit formats' component widths, X first (lowest bits), one nibble each.
        switch (format)
        {
        case 3: return 0x1555;   // k_1_5_5_5: X 5, Y 5, Z 5, W 1
        case 4: return 0x0565;   // k_5_6_5: X 5, Y 6, Z 5
        case 15: return 0x4444;  // k_4_4_4_4
        default: return 0;
        }
    }

    std::string DescribeTextureTuple(const uint32_t d[6])
    {
        auto swizzle = [](uint32_t s) {
            std::string text;
            for (uint32_t i = 0; i < 4; i++)
                text += "XYZW01??"[(s >> (3 * i)) & 7];
            return text;
        };
        static const char* const kEndian[] = { "none", "8in16", "8in32", "16in32" };
        static const char* const kDimension[] = { "1D", "2D", "3D", "cube" };
        return std::format(
            "type {} {} {} {}x{}{} {} pitch {} endian {} {} levels {}-{}{} signs {}{}{}{} {} swizzle {} exp {} "
            "filter mag {} min {} mip {} aniso {} clamp {}/{}/{} border colour {}{}{} lod bias {} grad exp {}/{} "
            "vol filter {}/{}{}{}",
            d[0] & 3, TextureFormatName(d[1] & 0x3F), kDimension[(d[5] >> 9) & 3], (d[2] & 0x1FFF) + 1,
            ((d[2] >> 13) & 0x1FFF) + 1, ((d[1] >> 10) & 1) ? std::format(" stacked {}", (d[2] >> 26) + 1) : "",
            (d[0] >> 31) ? "tiled" : "linear", ((d[0] >> 22) & 0x1FF) * 32, kEndian[(d[1] >> 6) & 3],
            ((d[5] >> 11) & 1) ? "packed" : "not packed", (d[4] >> 2) & 0xF, (d[4] >> 6) & 0xF,
            (d[5] >> 12) ? " with mip address" : (d[1] >> 12) ? "" : " no base address", (d[0] >> 2) & 3,
            (d[0] >> 4) & 3, (d[0] >> 6) & 3, (d[0] >> 8) & 3, (d[3] & 1) ? "integer" : "fraction",
            swizzle((d[3] >> 1) & 0xFFF), SignExtend((d[3] >> 13) & 0x3F, 6), (d[3] >> 19) & 3, (d[3] >> 21) & 3,
            (d[3] >> 23) & 3, (d[3] >> 25) & 7, (d[0] >> 10) & 7, (d[0] >> 13) & 7, (d[0] >> 16) & 7, d[5] & 3,
            ((d[5] >> 2) & 1) ? " force W" : "", ((d[1] >> 11) & 1) ? " clamp policy OGL" : "",
            SignExtend((d[4] >> 12) & 0x3FF, 10), SignExtend((d[4] >> 22) & 0x1F, 5), SignExtend(d[4] >> 27, 5),
            d[4] & 1, (d[4] >> 1) & 1, (d[3] >> 31) ? " border texels" : "",
            ((d[3] >> 28) & 7) ? std::format(" arbitrary filter {}", (d[3] >> 28) & 7) : "");
    }

    std::string DecodeTextureFetch(const uint32_t d[6], TextureFetch& f)
    {
        f = {};
        if ((d[0] & 3) != 2)
            return std::format("fetch constant type {} is not a texture", d[0] & 3);
        f.format = d[1] & 0x3F;
        // k_8_8_8_8_AS_16_16_16_16 is k_8_8_8_8's memory layout with the texture unit returning the 16-bit expanded values:
        // the sampled colour is the same unorm (or gamma) value (Forza Motorsport 4's gamma-sampled scene buffer).
        if (f.format == 50)
            f.format = 6;
        switch (f.format)
        {
        case 2: case 6: case 8: case 9: case 10: case 14: case 25: case 26:  // 8 / 16 bits per component
        case 3: case 4: case 15:                                             // packed 16-bit texels
        case 18: case 19: case 20: case 51: case 52: case 53: case 49:       // DXT blocks, DXN (two alpha-style blocks)
        case 7: case 54:                                                     // 2_10_10_10 (also sampled as 16_16_16_16)
        case 22: case 23:                                                    // 24-bit depth (unorm or 20e4 float), 8-bit stencil
        case 36: case 37: case 38:                                           // 32-bit floats
        case 29: case 32:                                                    // four 16-bit floats (EXPAND is the same data)
        case 28: case 30: case 31:                                           // one or two 16-bit floats (28: EXPAND)
            break;
        default:
            return std::format("format k_{}", TextureFormatName(f.format));
        }
        const uint32_t dimension = (d[5] >> 9) & 3;
        f.volume = dimension == 2;
        f.stacked = dimension == 1 && ((d[1] >> 10) & 1);
        f.faces = dimension == 3 ? 6 : 1;
        if (d[3] >> 31)
            return "border texels (BorderSize 1)";
        f.endian = (d[1] >> 6) & 3;
        f.tiled = d[0] >> 31;
        f.packedMips = (d[5] >> 11) & 1;
        f.width = (d[2] & 0x1FFF) + 1;
        f.height = ((d[2] >> 13) & 0x1FFF) + 1;
        f.pitch = ((d[0] >> 22) & 0x1FF) * 32;
        if (f.volume)
        {
            // 3D: width, height (11 bits each) and depth (10) in the size dword. Only the base level is read (the host
            // texture has one level: the mips of a volume are sampled as its base, which a volume used as a lookup
            // table, the common use, never notices); a base level inside a packed mip tail is not implemented.
            f.width = (d[2] & 0x7FF) + 1;
            f.height = ((d[2] >> 11) & 0x7FF) + 1;
            f.depth = ((d[2] >> 22) & 0x3FF) + 1;
            if (f.packedMips && std::min(f.width, f.height) <= 16)
                return "3D texture whose base level is in a packed mip tail";
            f.packedMips = false;
        }
        if (f.stacked)
        {
            // Width and height as a 2D texture's, then the slices (6 bits). Only the base level is read, as a volume's.
            f.volume = true;
            f.depth = (d[2] >> 26) + 1;
        }
        if (dimension == 0)
        {
            // 1D: the size is one 24-bit width. It is a one-row linear texture to the host (the shader samples the
            // middle of the row); the row's pitch is its width to the 32-texel alignment of linear rows.
            if (f.tiled)
                return "tiled 1D texture";
            f.width = (d[2] & 0xFFFFFF) + 1;
            f.height = 1;
            f.pitch = (f.width + 31) & ~31u;
        }
        if (f.pitch < f.width)
            return std::format("pitch {} smaller than the width {}", f.pitch, f.width);

        // Levels (05a §3).
        uint32_t basePage = (d[1] >> 12) & 0x1FFFF, mipPage = (d[5] >> 12) & 0x1FFFF;
        const uint32_t sizeMaxLevel = Log2Floor(std::max(f.width, f.height));
        f.minLevel = f.volume ? 0 : std::min((d[4] >> 2) & 0xF, sizeMaxLevel);
        f.maxLevel = f.volume ? 0 : std::max(std::min((d[4] >> 6) & 0xF, sizeMaxLevel), f.minLevel);
        const uint32_t originalBase = basePage;
        if (f.maxLevel != 0 && basePage == 0)
            f.minLevel = std::max(f.minLevel, 1u);
        if (f.minLevel != 0)
            basePage = 0; // the base level is never sampled
        if (f.maxLevel == 0)
            mipPage = 0;
        f.baseAddress = basePage << 12;
        if (f.maxLevel != 0)
        {
            // Mip address 0: the mips are at the base address (texture.h), which only works inside one packed tail.
            if (mipPage == 0 && !(f.packedMips && PackedLevel(f) == 0))
                return "mips without a mip address outside a packed tail";
            f.mipAddress = (mipPage ? mipPage : originalBase) << 12;
        }
        if (f.baseAddress == 0 && f.mipAddress == 0)
            return "no texture data (base and mip addresses 0)";

        // Signs and number format (05b §1.2). Components the format lacks repeat the last one, sign included.
        const uint32_t components = TextureComponents(f.format);
        f.signs = (d[0] >> 2) & 0xFF;
        // k_8 with a gamma sign (Gears of War 2: signs 3330, swizzle XXX1): held as RGBA8, as no host format has gamma on one
        // component. Its W is linear there, so only one whose swizzle never reads W.
        bool readsW = false;
        for (uint32_t c = 0; c < 4; c++)
            readsW |= ((d[3] >> (1 + 3 * c)) & 7) == 3;
        const bool gamma8 = components == 1 && TextureUntileKind(f.format) == kUntilePlain && !readsW &&
                            (f.signs & 0x3F) == 0x3F;
        bool anyGamma = false, anySigned = false, anyUnsigned = false, anyBias = false;
        for (uint32_t c = 0; c < 4; c++)
        {
            const uint32_t sign = (f.signs >> (2 * c)) & 3;
            if (c >= components && !gamma8 && sign != ((f.signs >> (2 * (components - 1))) & 3))
                return std::format("sign of component {}, which the format lacks, differs from component {}'s", c,
                                   components - 1);
            anyGamma |= sign == 3;
            anySigned |= sign == 1;
            anyUnsigned |= sign == 0;
            anyBias |= sign == 2;
        }
        if (anyGamma)
        {
            // Gamma (PWL degamma, 05b §1.3): red, green and blue gamma with alpha unsigned, on a format the host holds as
            // 8-bit RGBA (8_8_8_8, DXT after decoding): the host's sRGB view of it (the hardware's piecewise-linear
            // curve approximates sRGB; Xenia uses the same views).
            const uint32_t kind = TextureUntileKind(f.format);
            const bool rgba8 = f.format == 6 || kind == kUntileDxt1 || kind == kUntileDxt2_3 || kind == kUntileDxt4_5;
            if (!gamma8 && (!rgba8 || (f.signs & 0xFF) != 0x3F))
                return "gamma sign (PWL degamma, 05b §1.3) other than red, green and blue of an 8-bit texture";
            f.gamma = true;
            f.numbers = TextureNumbers::kUnsigned;
        }
        else if (d[3] & 1)
        {
            if (anyBias)
                return "bias sign with integer numbers";
            f.numbers = TextureNumbers::kInteger;
        }
        else if (anySigned && (anyUnsigned || anyBias))
            return "signed and unsigned components in one texture";
        else
            f.numbers = anySigned ? TextureNumbers::kSigned : TextureNumbers::kUnsigned;
        if (TextureUntileKind(f.format) == kUntileFloat32 || TextureUntileKind(f.format) == kUntileDepth24Float ||
            TextureUntileKind(f.format) == kUntileHalf4 || TextureUntileKind(f.format) == kUntileHalf2 ||
            TextureUntileKind(f.format) == kUntile2_10_10_10)
            f.numbers = TextureNumbers::kInteger; // floats are what they are: no sign or number format applies
                                                  // (a float depth texture's fetch constant has the integer bit set)
        else if (TextureUntileKind(f.format) == kUntile16x4 && f.numbers != TextureNumbers::kInteger)
            f.numbers = TextureNumbers::kInteger; // to the host as floats, converted by the untile pass from the signs
        else if (TextureUntileKind(f.format) != kUntilePlain && f.numbers != TextureNumbers::kUnsigned)
            return std::format("k_{} with signed or integer components", TextureFormatName(f.format));
        return {};
    }

    TextureLayout ComputeTextureLayout(const TextureFetch& f)
    {
        TextureLayout layout;
        layout.levelCount = f.maxLevel + 1;
        const uint32_t packed = PackedLevel(f);
        const uint32_t lastStored = std::min(f.maxLevel, packed);
        // Offsets of the stored mip levels from the mip address (level 1 at 0; the tail is stored like its level).
        uint32_t mipOffset[kTextureMaxLevels + 1] = {};
        for (uint32_t level = 1; level < lastStored && level < kTextureMaxLevels; level++)
        {
            const Storage s = StorageOf(f, false, level);
            mipOffset[level + 1] = mipOffset[level] + Align(s.rowBytes * s.rows, 4096) * f.faces;
        }
        // Per storage (address and strides: a packed base tail and the mip tail can share the address, 05b §2.5): the
        // block extent of the levels it holds (05b §2.6).
        struct Extent
        {
            Storage storage;
            uint32_t right = 0, bottom = 0;
        };
        std::map<std::tuple<uint32_t, uint32_t, uint32_t>, Extent> extents;
        for (uint32_t level = f.minLevel; level <= f.maxLevel; level++)
        {
            TextureLevelSource& out = layout.levels[level];
            out.width = std::max(f.width >> level, 1u);
            out.height = std::max(f.height >> level, 1u);
            const bool inTail = packed != kNotPacked && level >= packed;
            const uint32_t storageLevel = inTail ? packed : level;
            Storage s;
            if (level == 0)
            {
                s = StorageOf(f, true, 0);
                out.storage = f.baseAddress;
            }
            else
            {
                s = StorageOf(f, false, storageLevel);
                out.storage = f.mipAddress + (storageLevel == 0 ? 0 : mipOffset[storageLevel]);
            }
            out.pitchBlocks = s.pitchBlocks;
            out.rowBytes = s.rowBytes;
            out.faceStride = f.faces > 1 || f.stacked ? Align(s.rowBytes * s.rows, 4096) : 0;
            const uint32_t block = TextureBlockSize(f.format);
            if (inTail)
            {
                PackedOffset(f.width, f.height, level, out.offsetX, out.offsetY);
                out.offsetX /= block; // texels to blocks
                out.offsetY /= block;
            }
            out.present = true;
            Extent& e = extents[{ out.storage, s.pitchBlocks, s.rowBytes }];
            e.storage = s;
            e.right = std::max(e.right, out.offsetX + (out.width + block - 1) / block);
            e.bottom = std::max(e.bottom, out.offsetY + (out.height + block - 1) / block);
        }
        const uint32_t bytes = TextureBytesPerTexel(f.format), bytesLog2 = std::countr_zero(bytes);
        for (const auto& [key, e] : extents)
        {
            const uint32_t start = std::get<0>(key);
            uint32_t size;
            if (f.tiled)
            {
                const uint32_t tile = bytesLog2 == 0 ? 0xA00 : bytesLog2 == 1 ? 0xC00 : 0x400u << bytesLog2;
                size = TiledOffset2D((e.right - 1) & ~31u, (e.bottom - 1) & ~31u, e.storage.pitchBlocks / 32, bytesLog2) +
                       tile;
            }
            else
                size = e.storage.rowBytes * (e.bottom - 1) + bytes * e.right;
            if (f.faces > 1)  // the last face's storage after the others
                size += (f.faces - 1) * Align(e.storage.rowBytes * e.storage.rows, 4096);
            layout.extents.emplace_back(start, start + size);
        }
        if (f.volume)
        {
            // Every slice: the row pitch of the (32-aligned) rows times the rows of a slice aligned to 32, a multiple of
            // four slices (the console's volume tile is 32 x 32 x 4).
            const TextureLevelSource& base = layout.levels[0];
            const uint32_t bytes0 = TextureBytesPerTexel(f.format);
            const uint32_t rowBytes = f.tiled ? base.pitchBlocks * bytes0 : base.rowBytes;
            const uint32_t total = f.stacked ? base.faceStride * f.depth : rowBytes * Align(f.height, 32) * Align(f.depth, 4);
            layout.extents.clear();
            layout.extents.emplace_back(f.baseAddress, f.baseAddress + total);
        }
        return layout;
    }

    TextureUntileConstants UntileConstants(const TextureFetch& f, const TextureLevelSource& level)
    {
        TextureUntileConstants c = {};
        c.storage = level.storage;
        c.pitch = f.tiled ? level.pitchBlocks : level.rowBytes;
        c.tiled = f.tiled ? (f.stacked ? 2 : 1) : 0; // 2: a volume's slices each tiled as a 2D texture
        c.endian = f.endian;
        c.offsetX = level.offsetX;
        c.offsetY = level.offsetY;
        c.width = level.width;
        c.height = level.height;
        c.bytesLog2 = std::countr_zero(TextureBytesPerTexel(f.format));
        c.components = TextureComponents(f.format);
        c.numbers = uint32_t(f.numbers);
        c.signs = f.signs;
        c.kind = TextureUntileKind(f.format);
        c.packedWidths = TexturePackedWidths(f.format);
        if (f.volume)
        {
            c.zStride = f.stacked ? level.faceStride : level.rowBytes * Align(f.height, 32);
            c.depth = f.depth;
        }
        return c;
    }

    const char kTextureUntileHlsl[] = R"HLSL(
cbuffer XeUntileConstants : register(b0)
{
    uint4 xe_un_layout;  // storage address, pitch (tiled: blocks, linear: row bytes), tiled, endian
    uint4 xe_un_rect;    // position in the packed tail (blocks), level width, height
    uint4 xe_un_format;  // log2 bytes per texel (per block), components, numbers (0 unsigned, 1 signed, 2 integer), signs
    uint4 xe_un_kind;    // kind (0 plain, 1 packed 16-bit, 2 DXT1, 3 DXT2_3, 4 DXT4_5, 5 depth 24_8, 6 32-bit floats), packed widths (nibbles, X first)
};
ByteAddressBuffer xe_memory : register(t0);
#ifdef XE_UNTILE_3D
#ifdef XE_UNTILE_FLOAT
RWTexture3D<float4> xe_untile_dest : register(u0);
#else
RWTexture3D<uint4> xe_untile_dest : register(u0);
#endif
#else
#ifdef XE_UNTILE_FLOAT
RWTexture2DArray<float4> xe_untile_dest : register(u0);
#else
RWTexture2DArray<uint4> xe_untile_dest : register(u0);
#endif
#endif

// 3D tiled byte offset of block p (a volume's 32 x 32 x 4 tiles; XGRAPHICS::TileVolume as Xenia's GetTiledOffset3D).
uint xe_un_tiled3d(uint3 p, uint pitchBlocks, uint heightBlocks, uint bytesLog2)
{
    uint height = (heightBlocks + 31u) & ~31u;
    uint macroOuter = ((p.y >> 4) + (p.z >> 2) * (height >> 4)) * (pitchBlocks >> 5);
    uint macro = ((((p.x >> 5) + macroOuter) << (bytesLog2 + 6u)) & 0xFFFFFFFu) << 1;
    uint micro = (((p.x & 7u) + ((p.y & 6u) << 2)) << (bytesLog2 + 6u)) >> 6;
    uint offsetOuter = ((p.y >> 3) + (p.z >> 2)) & 1u;
    uint offset1 = offsetOuter + ((((p.x >> 3) + (offsetOuter << 1)) & 3u) << 1);
    uint offset2 = ((macro + (micro & ~15u)) << 1) + (micro & 15u) + ((p.z & 3u) << (bytesLog2 + 6u)) + ((p.y & 1u) << 4);
    uint address = (offset1 & 1u) << 3;
    address += (offset2 >> 6) & 7u;
    address <<= 3;
    address += offset1 & ~1u;
    address <<= 2;
    address += offset2 & ~511u;
    address <<= 3;
    address += offset2 & 63u;
    return address;
}

// 2D tiled byte offset of block p (05b §2.2).
uint xe_un_tiled(uint2 p, uint pitchMacro, uint bytesLog2)
{
    uint outer = ((p.y >> 5) * pitchMacro + (p.x >> 5)) << 6;
    uint inner = (((p.y >> 1) & 7u) << 3) | (p.x & 7u);
    uint oi = (outer | inner) << bytesLog2;
    uint bank = (p.y >> 4) & 1u;
    uint pipe = ((p.x >> 3) & 3u) ^ (((p.y >> 3) & 1u) << 1);
    return ((p.y & 1u) << 4) | (pipe << 6) | (bank << 11) | (oi & 15u) | (((oi >> 4) & 1u) << 5) |
           (((oi >> 5) & 7u) << 8) | ((oi >> 8) << 12);
}

uint xe_un_swap(uint v, uint endian)
{
    if (endian == 1u || endian == 2u)
        v = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
    if (endian == 2u || endian == 3u)
        v = (v << 16) | (v >> 16);
    return v;
}

// A 16-bit component of `bits` bits (5 or 6 of RGB565) as 8 bits.
uint xe_un_expand(uint v, uint bits)
{
    uint maxv = (1u << bits) - 1u;
    return (v * 255u + (maxv >> 1)) / maxv;
}

uint3 xe_un_565(uint c)
{
    return uint3(xe_un_expand(c >> 11, 5u), xe_un_expand((c >> 5) & 63u, 6u), xe_un_expand(c & 31u, 5u));
}

uint xe_un_word(uint address)
{
    return xe_un_swap(xe_memory.Load(address & ~3u), xe_un_layout.w);
}

// One texel of a DXT block (block bytes at `address`, texel `t` of 16, row-major).
uint4 xe_un_dxt(uint address, uint t, uint kind)
{
    uint colorAt = kind == 2u ? address : address + 8u;
    uint colors = xe_un_word(colorAt), indices = xe_un_word(colorAt + 4u);
    uint c0 = colors & 0xFFFFu, c1 = colors >> 16;
    uint3 e0 = xe_un_565(c0), e1 = xe_un_565(c1);
    uint index = (indices >> (2u * t)) & 3u;
    bool fourColors = kind != 2u || c0 > c1;
    uint3 rgb = index == 0u ? e0 : index == 1u ? e1 :
                fourColors ? (index == 2u ? (2u * e0 + e1 + 1u) / 3u : (e0 + 2u * e1 + 1u) / 3u)
                           : (index == 2u ? (e0 + e1) / 2u : uint3(0u, 0u, 0u));
    uint a = 255u;
    if (kind == 2u)
        a = (!fourColors && index == 3u) ? 0u : 255u;
    else if (kind == 3u)
    {
        uint word = xe_un_word(address + (t >= 8u ? 4u : 0u));
        a = ((word >> (4u * (t & 7u))) & 15u) * 17u;
    }
    else
    {
        uint lo = xe_un_word(address), hi = xe_un_word(address + 4u);
        uint a0 = lo & 255u, a1 = (lo >> 8) & 255u;
        uint bit = 16u + 3u * t;    // 3-bit indices from bit 16 of the 64-bit alpha block
        uint ai = bit + 3u <= 32u ? (lo >> bit) & 7u
                : bit >= 32u ? (hi >> (bit - 32u)) & 7u
                : ((lo >> bit) | (hi << (32u - bit))) & 7u;
        if (ai == 0u) a = a0;
        else if (ai == 1u) a = a1;
        else if (a0 > a1) a = ((8u - ai) * a0 + (ai - 1u) * a1 + 3u) / 7u;
        else if (ai == 6u) a = 0u;
        else if (ai == 7u) a = 255u;
        else a = ((6u - ai) * a0 + (ai - 1u) * a1 + 2u) / 5u;
    }
    return uint4(rgb, a);
}

// The alpha-style block (BC4: two end points, 3-bit indices) at `address`, texel t of 16 (DXT4_5's alpha; DXN's X and Y).
uint xe_un_bc4(uint address, uint t)
{
    uint lo = xe_un_word(address), hi = xe_un_word(address + 4u);
    uint a0 = lo & 255u, a1 = (lo >> 8) & 255u;
    uint bit = 16u + 3u * t;
    uint ai = bit + 3u <= 32u ? (lo >> bit) & 7u
            : bit >= 32u ? (hi >> (bit - 32u)) & 7u
            : ((lo >> bit) | (hi << (32u - bit))) & 7u;
    if (ai == 0u) return a0;
    if (ai == 1u) return a1;
    if (a0 > a1) return ((8u - ai) * a0 + (ai - 1u) * a1 + 3u) / 7u;
    if (ai == 6u) return 0u;
    if (ai == 7u) return 255u;
    return ((6u - ai) * a0 + (ai - 1u) * a1 + 2u) / 5u;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= xe_un_rect.z || id.y >= xe_un_rect.w)
        return;
#ifdef XE_UNTILE_3D
    if (id.z >= xe_un_kind.w)
        return;
    uint zslice = id.z;
#else
    uint zslice = 0u;
#endif
    uint kind = xe_un_kind.x;
    if ((kind >= 2u && kind <= 4u) || kind == 9u)
    {
        // DXT / DXN: the 4x4 block holding the texel, at its block position (the packed offset is in blocks)
        uint2 b = (id.xy >> 2) + xe_un_rect.xy;
        uint blockOffset = xe_un_layout.z != 0u ? xe_un_tiled(b, xe_un_layout.y >> 5, xe_un_format.x)
                                                : b.y * xe_un_layout.y + (b.x << xe_un_format.x);
#ifdef XE_UNTILE_3D
        if (xe_un_layout.z == 1u)
            blockOffset = xe_un_tiled3d(uint3(b, zslice), xe_un_layout.y, (xe_un_rect.w + 3u) >> 2, xe_un_format.x);
        else
            blockOffset += zslice * xe_un_kind.z;
#endif
        uint t = (id.y & 3u) * 4u + (id.x & 3u);
        if (kind == 9u)
            xe_untile_dest[uint3(id.xy, zslice)] = uint4(xe_un_bc4(xe_un_layout.x + blockOffset, t), xe_un_bc4(xe_un_layout.x + blockOffset + 8u, t), 0u, 255u);
        else
            xe_untile_dest[uint3(id.xy, zslice)] = xe_un_dxt(xe_un_layout.x + blockOffset, t, kind);
        return;
    }
    uint2 p = id.xy + xe_un_rect.xy;
    uint bytesLog2 = xe_un_format.x;
#ifdef XE_UNTILE_3D
    uint offset = xe_un_layout.z == 1u ? xe_un_tiled3d(uint3(p, zslice), xe_un_layout.y, xe_un_rect.w, bytesLog2)
                : xe_un_layout.z == 2u ? zslice * xe_un_kind.z + xe_un_tiled(p, xe_un_layout.y >> 5, bytesLog2)
                                       : zslice * xe_un_kind.z + p.y * xe_un_layout.y + (p.x << bytesLog2);
#else
    uint offset = xe_un_layout.z != 0u ? xe_un_tiled(p, xe_un_layout.y >> 5, bytesLog2)
                                       : p.y * xe_un_layout.y + (p.x << bytesLog2);
#endif
    uint address = xe_un_layout.x + offset;
    // The endian swap works on 32-bit words of memory; the texel is then read little-endian from its word.
    uint word = xe_un_swap(xe_memory.Load(address & ~3u), xe_un_layout.w);
    uint texel = bytesLog2 == 2u ? word : (word >> ((address & 3u) << 3)) & (bytesLog2 == 1u ? 0xFFFFu : 0xFFu);
    if (kind == 1u)
    {
        // packed 16-bit texel: each component expanded to 8 bits (components it lacks repeat the last one)
        uint widths = xe_un_kind.y, shift = 0u;
        uint4 e = uint4(0u, 0u, 0u, 0u);
        [unroll] for (uint i = 0u; i < 4u; i++)
        {
            uint w = (widths >> (4u * i)) & 15u;
            e[i] = w != 0u ? xe_un_expand((texel >> shift) & ((1u << w) - 1u), w) : e[i == 0u ? 0u : i - 1u];
            shift += w;
        }
        xe_untile_dest[uint3(id.xy, zslice)] = e;
        return;
    }
#ifdef XE_UNTILE_FLOAT
    if (kind == 5u)
    {
        // k_24_8: depth in the upper 24 bits (unorm), stencil in the low 8; the texture reads the depth
        xe_untile_dest[uint3(id.xy, zslice)] = (float(texel >> 8) / 16777215.0).xxxx;
        return;
    }
    if (kind == 7u)
    {
        // k_24_8_FLOAT: the upper 24 bits are the depth as a 20e4 float (4-bit exponent, 20-bit mantissa, bias 1),
        // converted to a 32-bit float as Xenia's Float20e4To32 does; a zero exponent is a denormal, normalized.
        uint f24 = texel >> 8;
        uint mant = f24 & 0xFFFFFu;
        int expo = int(f24 >> 20);
        float depth = 0.0;
        if (f24 != 0u)
        {
            if (expo == 0)
            {
                int shift = 31 - int(firstbithigh(mant)) - 12;
                expo = 1 - shift;
                mant = (mant << uint(shift)) & 0xFFFFFu;
            }
            depth = asfloat((uint(expo + 112) << 23) | (mant << 3));
        }
        xe_untile_dest[uint3(id.xy, zslice)] = depth.xxxx;
        return;
    }
    if (kind == 10u)
    {
        // k_2_10_10_10: R, G, B 10-bit unorm (bits 0-9, 10-19, 20-29), A 2-bit unorm; to the host as floats
        xe_untile_dest[uint3(id.xy, zslice)] = float4(float(word & 0x3FFu) / 1023.0, float((word >> 10) & 0x3FFu) / 1023.0,
                                                      float((word >> 20) & 0x3FFu) / 1023.0, float(word >> 30) / 3.0);
        return;
    }
    if (kind == 8u)
    {
        // k_16_16_16_16_FLOAT / _EXPAND: eight bytes, four half floats (the first two in the first word)
        uint w1 = xe_un_swap(xe_memory.Load((address + 4u) & ~3u), xe_un_layout.w);
        xe_untile_dest[uint3(id.xy, zslice)] = float4(f16tof32(word & 0xFFFFu), f16tof32(word >> 16),
                                                  f16tof32(w1 & 0xFFFFu), f16tof32(w1 >> 16));
        return;
    }
    if (kind == 12u)
    {
        // k_16_16_16_16: eight bytes, four 16-bit fractions, unsigned or signed each by its sign
        uint w1 = xe_un_swap(xe_memory.Load((address + 4u) & ~3u), xe_un_layout.w);
        uint4 c = uint4(word & 0xFFFFu, word >> 16, w1 & 0xFFFFu, w1 >> 16);
        uint4 signs = (xe_un_format.wwww >> uint4(0u, 2u, 4u, 6u)) & 3u;
        float4 u = float4(c) / 65535.0;
        float4 s = max(float4(int4(c << 16u) >> 16) / 32767.0, -1.0);
        xe_untile_dest[uint3(id.xy, zslice)] = float4(signs.x == 1u ? s.x : u.x, signs.y == 1u ? s.y : u.y,
                                                      signs.z == 1u ? s.z : u.z, signs.w == 1u ? s.w : u.w);
        return;
    }
    if (kind == 11u)
    {
        // k_16_16_FLOAT (two half floats in a word, the first in the low half) or k_16_FLOAT (one): components the format lacks
        // repeat its last
        float x = f16tof32(texel & 0xFFFFu);
        float y = bytesLog2 == 2u ? f16tof32(word >> 16) : x;
        xe_untile_dest[uint3(id.xy, zslice)] = float4(x, y, y, y);
        return;
    }
    if (kind == 6u)
    {
        // 32-bit floats, 1, 2 or 4 per texel: the words as they are (components a format lacks repeat the last)
        uint n = xe_un_format.y;
        float4 f;
        f.x = asfloat(word);
        f.y = n > 1u ? asfloat(xe_un_word(address + 4u)) : f.x;
        f.z = n > 2u ? asfloat(xe_un_word(address + 8u)) : f.y;
        f.w = n > 2u ? asfloat(xe_un_word(address + 12u)) : f.z;
        xe_untile_dest[uint3(id.xy, zslice)] = f;
        return;
    }
#endif
    uint components = xe_un_format.y;
    uint bits = (components == 2u && bytesLog2 == 2u) ? 16u : 8u;
    uint mask = (1u << bits) - 1u;
    uint4 c;
    c.x = texel & mask;
    c.y = components > 1u ? (texel >> bits) & mask : c.x;
    c.z = components > 2u ? (texel >> (2u * bits)) & mask : c.y;
    c.w = components > 3u ? (texel >> (3u * bits)) & mask : c.z;
#ifdef XE_UNTILE_FLOAT
    // Integers: the value of each component (two's complement when signed) as a float.
    uint4 signs = (xe_un_format.wwww >> uint4(0u, 2u, 4u, 6u)) & 3u;
    int4 extended = int4(c << (32u - bits)) >> int(32u - bits);
    uint4 m = signs == 1u ? 0xFFFFFFFFu : 0u; // a bit-mask select (host compilers rewrite float selects)
    xe_untile_dest[uint3(id.xy, zslice)] = asfloat((asuint(float4(extended)) & m) | (asuint(float4(c)) & ~m));
#else
    xe_untile_dest[uint3(id.xy, zslice)] = c;
#endif
}
)HLSL";
}

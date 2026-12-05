#include "xex.h"

#include "log.h"
#include "memory.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <utility>

// The runtime reads no XEX (docs/xbox360/runtime.md, 2.5): a game's modules are compiled into the program (xex.h's Image), and
// a system module's data comes from a module image file (formats/x360_module_image.hpp, the .x3m layout) this file reads.
namespace xex
{
    namespace
    {
        constexpr char kMagic[8] = { 'C', 'B', 'X', '3', 'M', 'O', 'D', '\0' };
        constexpr uint32_t kVersion = 1;

        struct Reader
        {
            const std::string& path;
            const std::vector<uint8_t>& in;
            size_t at = 0;
            void Need(size_t n) const
            {
                if (in.size() - at < n)
                    Fatal("{}: the module image ends early (at {:X}); convert the game again", path, at);
            }
            uint32_t U8() { Need(1); return in[at++]; }
            uint32_t U16() { Need(2); const uint32_t v = in[at] | uint32_t(in[at + 1]) << 8; at += 2; return v; }
            uint32_t U32()
            {
                Need(4);
                const uint32_t v = in[at] | uint32_t(in[at + 1]) << 8 | uint32_t(in[at + 2]) << 16 | uint32_t(in[at + 3]) << 24;
                at += 4;
                return v;
            }
            const uint8_t* Bytes(size_t n) { Need(n); const uint8_t* p = in.data() + at; at += n; return p; }
        };

        struct Parsed
        {
            Module module;
            std::map<std::string, std::pair<uint32_t, uint32_t>> resources;
            size_t imageOffset = 0;
        };

        std::vector<uint8_t> ReadFile(const std::string& path)
        {
            std::ifstream in(path, std::ios::binary);
            if (!in)
                Fatal("Cannot open {}", path);
            return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }

        Parsed Parse(const std::string& path, const std::vector<uint8_t>& data)
        {
            Reader r{ path, data };
            if (std::memcmp(r.Bytes(sizeof kMagic), kMagic, sizeof kMagic) != 0)
                Fatal("{} is not a module image (.x3m written by CodeBreaker)", path);
            if (const uint32_t version = r.U32(); version != kVersion)
                Fatal("{}: module image version {}, and this runtime reads version {}; convert the game again", path, version,
                    kVersion);
            Parsed p;
            Module& m = p.module;
            m.imageBase = r.U32();
            m.imageSize = r.U32();
            m.entryPoint = r.U32();
            m.defaultStackSize = r.U32();
            m.titleId = r.U32();
            m.tls.slotCount = r.U32();
            m.tls.rawDataAddress = r.U32();
            m.tls.dataSize = r.U32();
            m.tls.rawDataSize = r.U32();
            const uint32_t headerSize = r.U32(), imports = r.U32(), exports = r.U32(), resources = r.U32();
            const uint8_t* header = r.Bytes(headerSize);
            m.header.assign(header, header + headerSize);
            for (uint32_t i = 0; i < imports; i++)
            {
                Import imp;
                const uint32_t length = r.U8();
                const uint8_t* name = r.Bytes(length);
                imp.library.assign(reinterpret_cast<const char*>(name), length);
                imp.ordinal = uint16_t(r.U16());
                imp.slot = r.U32();
                imp.thunk = r.U32();
                m.imports.push_back(std::move(imp));
            }
            for (uint32_t i = 0; i < exports; i++)
            {
                const uint16_t ordinal = uint16_t(r.U16());
                m.exports[ordinal] = r.U32();
            }
            for (uint32_t i = 0; i < resources; i++)
            {
                const char* name = reinterpret_cast<const char*>(r.Bytes(8));
                const uint32_t address = r.U32(), size = r.U32();
                p.resources[std::string(name, strnlen(name, 8))] = { address, size };
            }
            if (m.imageBase == 0)
                Fatal("{}: a module image with no image base", path);
            r.Need(m.imageSize);
            p.imageOffset = r.at;
            if (r.at + m.imageSize != data.size())
                Fatal("{}: bytes after the module's image; convert the game again", path);
            return p;
        }
    }

    Module Load(const Image& image, const std::string& name)
    {
        Module m;
        m.header.assign(image.header, image.header + image.headerSize);
        m.imageBase = image.imageBase;
        m.imageSize = image.imageSize;
        m.entryPoint = image.entryPoint;
        m.defaultStackSize = image.defaultStackSize;
        m.titleId = image.titleId;
        m.tls = image.tls;
        for (uint32_t i = 0; i < image.importCount; i++)
            m.imports.push_back({ image.imports[i].library, image.imports[i].ordinal, image.imports[i].slot, image.imports[i].thunk });
        for (uint32_t i = 0; i < image.exportCount; i++)
            m.exports[image.exports[i].ordinal] = image.exports[i].address;
        if (m.imageBase == 0)
            Fatal("{}: a module image with no image base", name);
        auto& mem = guest::g_memory;
        mem.HostCommit(m.imageBase, m.imageSize);
        memcpy(mem.Translate(m.imageBase), image.bytes, m.imageSize);
        Log("Loaded {}: base {:08X} size {:X} entry {:08X} title {:08X} stack {:X} tls slots {} imports {} exports {}",
            name, m.imageBase, m.imageSize, m.entryPoint, m.titleId, m.defaultStackSize, m.tls.slotCount, m.imports.size(),
            m.exports.size());
        return m;
    }

    HostImage ReadImage(const std::string& path)
    {
        const std::vector<uint8_t> data = ReadFile(path);
        Parsed p = Parse(path, data);
        HostImage image;
        image.base = p.module.imageBase;
        image.bytes.assign(data.begin() + p.imageOffset, data.end());
        image.resources = std::move(p.resources);
        return image;
    }

    Module Load(const std::string& path)
    {
        const std::vector<uint8_t> data = ReadFile(path);
        Parsed p = Parse(path, data);
        Module& m = p.module;
        // The whole image is written: it can replace an unloaded one at the same address (XAM's app slot, 0x90100000).
        auto& mem = guest::g_memory;
        mem.HostCommit(m.imageBase, m.imageSize);
        memcpy(mem.Translate(m.imageBase), data.data() + p.imageOffset, m.imageSize);
        Log("Loaded {}: base {:08X} size {:X} entry {:08X} title {:08X} stack {:X} tls slots {} imports {} exports {}",
            path, m.imageBase, m.imageSize, m.entryPoint, m.titleId, m.defaultStackSize, m.tls.slotCount, m.imports.size(),
            m.exports.size());
        return std::move(m);
    }
}

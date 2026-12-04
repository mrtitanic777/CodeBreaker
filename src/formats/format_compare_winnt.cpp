// formats/format_compare_winnt.cpp -- the engine's tree of an MZ, PE, NE or LE file against a reader that shares nothing with
// it: Microsoft's own layouts of those headers (winnt.h: IMAGE_DOS_HEADER, IMAGE_NT_HEADERS, IMAGE_SECTION_HEADER,
// IMAGE_EXPORT_DIRECTORY, IMAGE_IMPORT_DESCRIPTOR, IMAGE_OS2_HEADER, IMAGE_VXD_HEADER), copied out of the file's bytes.
//
// The hand-written readers (dos.cpp, pe.cpp, ne.cpp, le.cpp) read through the same .fmt descriptions as the engine, so a field
// both of them place wrongly agrees with itself there. Here every offset comes from the structures Windows' headers declare.
#include <cstring>
#include <format>
#include <optional>
#include <string>
#include <type_traits>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/error.hpp"
#include "formats/format_compare_kit.hpp"

namespace cb::formats::engine {

namespace {

// A structure of the file at `at`, when the file holds all of it.
template <class T>
std::optional<T> at(ByteView data, std::uint64_t offset) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (offset > data.size() || data.size() - offset < sizeof(T)) return std::nullopt;
    T t;
    std::memcpy(&t, data.data() + offset, sizeof(T));
    return t;
}

// The NUL-ended text at `offset` (at most `limit` bytes), when the file holds its end.
std::optional<std::string> c_string(ByteView data, std::uint64_t offset, std::size_t limit = 4096) {
    if (offset >= data.size()) return std::nullopt;
    const std::size_t end = static_cast<std::size_t>(std::min<std::uint64_t>(data.size(), offset + limit));
    for (std::size_t i = static_cast<std::size_t>(offset); i < end; ++i)
        if (data[i] == 0) return std::string(reinterpret_cast<const char*>(data.data() + offset), i - static_cast<std::size_t>(offset));
    return std::nullopt;
}

const Node* path(const Node& n, std::string_view p) {
    try {
        return &n.get(p);
    } catch (const Error&) {
        return nullptr;
    }
}

// A tree value at `p` against the structure's: a path the tree does not have is a mismatch too.
void eq_at(Checker& k, const Node& tree, std::string_view p, std::uint64_t theirs) {
    if (const Node* n = path(tree, p)) k.eq(std::string("winnt: ") + std::string(p), n->value, theirs);
    else k.add(std::string("winnt: ") + std::string(p), "(not in the tree)", std::format("{}", theirs));
}

std::string node_text(const Node& n) {
    const std::size_t z = n.text.find('\0');
    return z == std::string::npos ? n.text : n.text.substr(0, z);
}

// ---- MZ ----

void winnt_mz(Checker& k, const Tree& t, ByteView data) {
    const Node& d = t.root;
    // (an MZ header may end after e_ovno, 28 bytes: the fields the format has; the rest of the structure stays zeros)
    if (data.size() < 28) return;
    IMAGE_DOS_HEADER x{};
    std::memcpy(&x, data.data(), std::min<std::size_t>(data.size(), sizeof x));
    eq_at(k, d, "header.last_page_bytes", x.e_cblp);
    eq_at(k, d, "header.pages", x.e_cp);
    eq_at(k, d, "header.reloc_count", x.e_crlc);
    eq_at(k, d, "header.header_paragraphs", x.e_cparhdr);
    eq_at(k, d, "header.min_alloc", x.e_minalloc);
    eq_at(k, d, "header.max_alloc", x.e_maxalloc);
    eq_at(k, d, "header.ss", x.e_ss);
    eq_at(k, d, "header.sp", x.e_sp);
    eq_at(k, d, "header.checksum", x.e_csum);
    eq_at(k, d, "header.ip", x.e_ip);
    eq_at(k, d, "header.cs", x.e_cs);
    eq_at(k, d, "header.reloc_offset", x.e_lfarlc);
    eq_at(k, d, "header.overlay_number", x.e_ovno);
    // the relocation table: (offset, segment) words at e_lfarlc
    if (const Node* relocs = path(d, "header.relocs")) {
        k.eq("winnt: relocation count", relocs->children.size(), x.e_crlc);
        for (std::size_t i = 0; i < std::min<std::size_t>(relocs->children.size(), x.e_crlc); ++i) {
            const auto r = at<std::uint32_t>(data, x.e_lfarlc + 4ull * i);
            if (!r) break;
            k.eq(std::format("winnt: relocation[{}].offset", i), relocs->children[i].u("offset"), *r & 0xFFFF);
            k.eq(std::format("winnt: relocation[{}].segment", i), relocs->children[i].u("segment"), *r >> 16);
        }
    }
}

// ---- PE ----

struct Pe {
    std::uint64_t nt = 0, sections_at = 0;
    IMAGE_FILE_HEADER file{};
    bool plus = false;
    IMAGE_OPTIONAL_HEADER32 o32{};
    IMAGE_OPTIONAL_HEADER64 o64{};
    std::vector<IMAGE_SECTION_HEADER> sections;

    std::uint32_t directories() const { return plus ? o64.NumberOfRvaAndSizes : o32.NumberOfRvaAndSizes; }
    IMAGE_DATA_DIRECTORY directory(std::size_t i) const { return plus ? o64.DataDirectory[i] : o32.DataDirectory[i]; }
    std::uint32_t headers_size() const { return plus ? o64.SizeOfHeaders : o32.SizeOfHeaders; }
    std::uint32_t file_alignment() const { return plus ? o64.FileAlignment : o32.FileAlignment; }

    // Where the loader finds an RVA in the file: in the headers, or in the section that holds it (a section's file start
    // rounded down to 512 bytes when the file alignment is at least that, as the loader does).
    std::optional<std::uint64_t> offset(std::uint64_t rva) const {
        for (const IMAGE_SECTION_HEADER& s : sections) {
            const std::uint64_t size = std::max<std::uint64_t>(s.Misc.VirtualSize, s.SizeOfRawData);
            if (s.VirtualAddress <= rva && rva < s.VirtualAddress + size) {
                const std::uint64_t raw = file_alignment() >= 0x200 ? (s.PointerToRawData & ~0x1FFull) : s.PointerToRawData;
                if (rva - s.VirtualAddress >= s.SizeOfRawData) return std::nullopt;   // past the section's bytes in the file
                return raw + (rva - s.VirtualAddress);
            }
        }
        if (rva < headers_size()) return rva;
        return std::nullopt;
    }
};

std::optional<Pe> read_pe(ByteView data) {
    const auto dos = at<IMAGE_DOS_HEADER>(data, 0);
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE) return std::nullopt;
    Pe p;
    p.nt = static_cast<std::uint32_t>(dos->e_lfanew);
    const auto sig = at<std::uint32_t>(data, p.nt);
    const auto file = at<IMAGE_FILE_HEADER>(data, p.nt + 4);
    if (!sig || *sig != IMAGE_NT_SIGNATURE || !file) return std::nullopt;
    p.file = *file;
    const std::uint64_t opt = p.nt + 4 + sizeof(IMAGE_FILE_HEADER);
    const auto magic = at<WORD>(data, opt);
    if (!magic) return std::nullopt;
    p.plus = *magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    // (an optional header shorter than the structure: the fields the file holds, the rest zeros)
    const std::size_t want = p.plus ? sizeof p.o64 : sizeof p.o32;
    const std::size_t have = static_cast<std::size_t>(std::min<std::uint64_t>({want, p.file.SizeOfOptionalHeader, data.size() > opt ? data.size() - opt : 0}));
    std::memcpy(p.plus ? static_cast<void*>(&p.o64) : static_cast<void*>(&p.o32), data.data() + opt, have);
    p.sections_at = opt + p.file.SizeOfOptionalHeader;
    for (std::size_t i = 0; i < p.file.NumberOfSections; ++i) {
        const auto s = at<IMAGE_SECTION_HEADER>(data, p.sections_at + i * sizeof(IMAGE_SECTION_HEADER));
        if (!s) break;
        p.sections.push_back(*s);
    }
    return p;
}

template <class O>
void winnt_pe_optional(Checker& k, const Node& d, const O& o) {
    const std::string at = "nt.optional.";
    eq_at(k, d, at + "magic", o.Magic);
    eq_at(k, d, at + "linker_major", o.MajorLinkerVersion);
    eq_at(k, d, at + "linker_minor", o.MinorLinkerVersion);
    eq_at(k, d, at + "code_size", o.SizeOfCode);
    eq_at(k, d, at + "initialized_data_size", o.SizeOfInitializedData);
    eq_at(k, d, at + "uninitialized_data_size", o.SizeOfUninitializedData);
    eq_at(k, d, at + "entry_point", o.AddressOfEntryPoint);
    eq_at(k, d, at + "code_base", o.BaseOfCode);
    eq_at(k, d, at + "image_base", o.ImageBase);
    eq_at(k, d, at + "section_alignment", o.SectionAlignment);
    eq_at(k, d, at + "file_alignment", o.FileAlignment);
    eq_at(k, d, at + "os_major", o.MajorOperatingSystemVersion);
    eq_at(k, d, at + "os_minor", o.MinorOperatingSystemVersion);
    eq_at(k, d, at + "image_major", o.MajorImageVersion);
    eq_at(k, d, at + "image_minor", o.MinorImageVersion);
    eq_at(k, d, at + "subsystem_major", o.MajorSubsystemVersion);
    eq_at(k, d, at + "subsystem_minor", o.MinorSubsystemVersion);
    eq_at(k, d, at + "image_size", o.SizeOfImage);
    eq_at(k, d, at + "headers_size", o.SizeOfHeaders);
    eq_at(k, d, at + "checksum", o.CheckSum);
    eq_at(k, d, at + "subsystem", o.Subsystem);
    eq_at(k, d, at + "dll_characteristics", o.DllCharacteristics);
    eq_at(k, d, at + "n_directories", o.NumberOfRvaAndSizes);
}

void winnt_pe_exports(Checker& k, const Node& d, ByteView data, const Pe& p) {
    if (p.directories() == 0) return;
    const IMAGE_DATA_DIRECTORY dir = p.directory(IMAGE_DIRECTORY_ENTRY_EXPORT);
    const Node* ex = d.find("exports");
    if (dir.VirtualAddress == 0 || dir.Size == 0) return;
    const auto off = p.offset(dir.VirtualAddress);
    const auto e = off ? at<IMAGE_EXPORT_DIRECTORY>(data, *off) : std::nullopt;
    if (!e) return;   // (a table the file does not hold: nothing to compare)
    if (!ex) {
        k.add("winnt: exports", "(not in the tree)", std::format("{} functions", e->NumberOfFunctions));
        return;
    }
    k.eq("winnt: exports.ordinal_base", ex->u("ordinal_base"), e->Base);
    k.eq("winnt: exports.n_functions", ex->u("n_functions"), e->NumberOfFunctions);
    k.eq("winnt: exports.n_names", ex->u("n_names"), e->NumberOfNames);
    k.eq("winnt: exports.timestamp", ex->u("timestamp"), e->TimeDateStamp);
    if (const auto name_at = p.offset(e->Name); name_at)
        if (const auto name = c_string(data, *name_at); name)
            if (const Node* n = ex->child("name")) k.eq_text("winnt: exports.name", node_text(*n), *name);
    if (const Node* funcs = ex->child("functions"); funcs && e->NumberOfFunctions <= 0x10000) {
        const auto table = p.offset(e->AddressOfFunctions);
        for (std::size_t i = 0; table && i < std::min<std::size_t>(funcs->children.size(), e->NumberOfFunctions); ++i) {
            const auto rva = at<DWORD>(data, *table + 4 * i);
            if (!rva) break;
            k.eq(std::format("winnt: export function[{}]", i), funcs->children[i].u("rva"), *rva);
        }
    }
    const Node* names = ex->child("names");
    const Node* ords = ex->child("ordinals");
    if (names && ords && e->NumberOfNames <= 0x10000) {
        const auto name_table = p.offset(e->AddressOfNames), ord_table = p.offset(e->AddressOfNameOrdinals);
        const std::size_t n = std::min<std::size_t>({names->children.size(), ords->children.size(), e->NumberOfNames});
        for (std::size_t i = 0; name_table && ord_table && i < n; ++i) {
            const auto ord = at<WORD>(data, *ord_table + 2 * i);
            const auto name_rva = at<DWORD>(data, *name_table + 4 * i);
            if (!ord || !name_rva) break;
            k.eq(std::format("winnt: export ordinal[{}]", i), ords->children[i].value, *ord);
            const auto name_at = p.offset(*name_rva);
            const auto name = name_at ? c_string(data, *name_at) : std::nullopt;
            const Node* mine = names->children[i].child("name");
            if (name && mine) k.eq_text(std::format("winnt: export name[{}]", i), node_text(*mine), *name);
        }
    }
}

void winnt_pe_imports(Checker& k, const Node& d, ByteView data, const Pe& p) {
    if (p.directories() <= IMAGE_DIRECTORY_ENTRY_IMPORT) return;
    const IMAGE_DATA_DIRECTORY dir = p.directory(IMAGE_DIRECTORY_ENTRY_IMPORT);
    if (dir.VirtualAddress == 0) return;
    const auto off = p.offset(dir.VirtualAddress);
    const Node* imports = d.find("imports");
    if (!off || !imports) return;
    const std::uint64_t width = p.plus ? 8 : 4;
    const std::uint64_t by_ordinal = p.plus ? IMAGE_ORDINAL_FLAG64 : IMAGE_ORDINAL_FLAG32;
    for (std::size_t i = 0; i < std::min<std::size_t>(imports->children.size(), 4096); ++i) {
        const auto desc = at<IMAGE_IMPORT_DESCRIPTOR>(data, *off + i * sizeof(IMAGE_IMPORT_DESCRIPTOR));
        if (!desc) break;
        const Node& mine = imports->children[i];
        if (desc->OriginalFirstThunk == 0 && desc->FirstThunk == 0) break;   // the table's end
        const std::string p_ = std::format("winnt: import[{}].", i);
        if (const Node* lookup = mine.child("lookup")) k.eq(p_ + "lookup", lookup->value, desc->OriginalFirstThunk);
        if (const Node* iat = mine.child("iat")) k.eq(p_ + "iat", iat->value, desc->FirstThunk);
        if (const auto name_at = p.offset(desc->Name); name_at)
            if (const auto name = c_string(data, *name_at); name)
                if (const Node* n = mine.child("name")) k.eq_text(p_ + "name", node_text(*n), *name);
        // the lookup table (or, without one, the import address table): ordinals, and hint/name entries
        const Node* thunks = mine.child("thunks");
        const auto table = p.offset(desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk);
        if (!thunks || !table) continue;
        for (std::size_t j = 0; j < std::min<std::size_t>(thunks->children.size(), 0x10000); ++j) {
            std::optional<std::uint64_t> v;
            if (p.plus) v = at<std::uint64_t>(data, *table + j * width);
            else if (const auto v32 = at<std::uint32_t>(data, *table + j * width)) v = *v32;
            if (!v || *v == 0) break;
            const Node& t = thunks->children[j];
            const std::string q = std::format("{}thunk[{}].", p_, j);
            k.eq(q + "value", t.u("value"), *v);
            if (*v & by_ordinal) {
                k.eq(q + "ordinal", t.u("ordinal"), *v & 0xFFFF);
            } else if (const auto hn = p.offset(*v & 0x7FFFFFFF); hn) {
                const auto hint = at<WORD>(data, *hn);
                const auto name = c_string(data, *hn + 2);
                const Node* mine_hn = t.child("hint_name");
                if (!hint || !name || !mine_hn) continue;
                k.eq(q + "hint", mine_hn->u("hint"), *hint);
                if (const Node* n = mine_hn->child("name")) k.eq_text(q + "name", node_text(*n), *name);
            }
        }
    }
}

void winnt_pe(Checker& k, const Tree& t, ByteView data) {
    const auto p = read_pe(data);
    if (!p) {
        k.add("winnt: the NT headers", "(read)", "(not read)");
        return;
    }
    const Node& d = t.root;
    eq_at(k, d, "lfanew", p->nt);
    eq_at(k, d, "nt.coff.machine", p->file.Machine);
    eq_at(k, d, "nt.coff.n_sections", p->file.NumberOfSections);
    eq_at(k, d, "nt.coff.timestamp", p->file.TimeDateStamp);
    eq_at(k, d, "nt.coff.opt_size", p->file.SizeOfOptionalHeader);
    eq_at(k, d, "nt.coff.characteristics", p->file.Characteristics);
    if (p->plus) winnt_pe_optional(k, d, p->o64);
    else winnt_pe_optional(k, d, p->o32);

    if (const Node* dirs = path(d, "nt.optional.directories")) {
        const std::size_t n = std::min<std::size_t>({dirs->children.size(), p->directories(), IMAGE_NUMBEROF_DIRECTORY_ENTRIES});
        for (std::size_t i = 0; i < n; ++i) {
            k.eq(std::format("winnt: directory[{}].rva", i), dirs->children[i].u("rva"), p->directory(i).VirtualAddress);
            k.eq(std::format("winnt: directory[{}].size", i), dirs->children[i].u("size"), p->directory(i).Size);
        }
    }
    if (const Node* secs = path(d, "nt.sections")) {
        k.eq("winnt: section count", secs->children.size(), p->sections.size());
        for (std::size_t i = 0; i < std::min(secs->children.size(), p->sections.size()); ++i) {
            const Node& s = secs->children[i];
            const IMAGE_SECTION_HEADER& r = p->sections[i];
            const std::string q = std::format("winnt: section[{}].", i);
            const char* raw = reinterpret_cast<const char*>(r.Name);
            k.eq_text(q + "name", node_text(s.get("name")), std::string(raw, strnlen(raw, IMAGE_SIZEOF_SHORT_NAME)));
            k.eq(q + "virtual_size", s.u("virtual_size"), r.Misc.VirtualSize);
            k.eq(q + "virtual_address", s.u("virtual_address"), r.VirtualAddress);
            k.eq(q + "raw_size", s.u("raw_size"), r.SizeOfRawData);
            k.eq(q + "raw_ptr", s.u("raw_ptr"), r.PointerToRawData);
            k.eq(q + "characteristics", s.u("characteristics"), r.Characteristics);
        }
    }
    winnt_pe_exports(k, d, data, *p);
    winnt_pe_imports(k, d, data, *p);
}

// ---- NE ----

void winnt_ne(Checker& k, const Tree& t, ByteView data) {
    const Node& d = t.root;
    const auto dos = at<IMAGE_DOS_HEADER>(data, 0);
    if (!dos) return;
    const std::uint64_t nt = static_cast<std::uint32_t>(dos->e_lfanew);
    const auto h = at<IMAGE_OS2_HEADER>(data, nt);
    if (!h) return;   // (a header cut short: ne.fmt reads its `try` fields as absent)
    const std::string a = "ne.";
    eq_at(k, d, "lfanew", nt);
    eq_at(k, d, a + "linker_version", static_cast<std::uint8_t>(h->ne_ver));
    eq_at(k, d, a + "linker_revision", static_cast<std::uint8_t>(h->ne_rev));
    eq_at(k, d, a + "entry_table_offset", h->ne_enttab);
    eq_at(k, d, a + "entry_table_length", h->ne_cbenttab);
    eq_at(k, d, a + "crc", static_cast<std::uint32_t>(h->ne_crc));
    eq_at(k, d, a + "flags", h->ne_flags);
    eq_at(k, d, a + "autodata_segment", h->ne_autodata);
    eq_at(k, d, a + "heap_size", h->ne_heap);
    eq_at(k, d, a + "stack_size", h->ne_stack);
    eq_at(k, d, a + "cs_ip", static_cast<std::uint32_t>(h->ne_csip));
    eq_at(k, d, a + "ss_sp", static_cast<std::uint32_t>(h->ne_sssp));
    eq_at(k, d, a + "segment_count", h->ne_cseg);
    eq_at(k, d, a + "module_ref_count", h->ne_cmod);
    eq_at(k, d, a + "nonresident_size", h->ne_cbnrestab);
    eq_at(k, d, a + "segment_table_offset", h->ne_segtab);
    eq_at(k, d, a + "resource_table_offset", h->ne_rsrctab);
    eq_at(k, d, a + "resident_names_offset", h->ne_restab);
    eq_at(k, d, a + "module_ref_offset", h->ne_modtab);
    eq_at(k, d, a + "imported_names_offset", h->ne_imptab);
    eq_at(k, d, a + "nonresident_offset", static_cast<std::uint32_t>(h->ne_nrestab));
    eq_at(k, d, a + "movable_entries", h->ne_cmovent);
    eq_at(k, d, a + "alignment_shift", h->ne_align);
    eq_at(k, d, a + "resource_segments", h->ne_cres);
    eq_at(k, d, a + "target_os", h->ne_exetyp);
    eq_at(k, d, a + "os2_flags", h->ne_flagsothers);
    eq_at(k, d, a + "gangload_offset", h->ne_pretthunks);
    eq_at(k, d, a + "gangload_length", h->ne_psegrefbytes);
    eq_at(k, d, a + "min_code_swap", h->ne_swaparea);
    eq_at(k, d, a + "expected_windows_version", h->ne_expver);

    // the segment table: (sector, length, flags, minimum allocation) words, ne_cseg of them at ne_segtab
    if (const Node* segs = path(d, "ne.segments")) {
        k.eq("winnt: segment table entries", segs->children.size(), h->ne_cseg);
        for (std::size_t i = 0; i < std::min<std::size_t>(segs->children.size(), h->ne_cseg); ++i) {
            const std::uint64_t e = nt + h->ne_segtab + 8ull * i;
            const auto sector = at<WORD>(data, e), length = at<WORD>(data, e + 2), flags = at<WORD>(data, e + 4), min_alloc = at<WORD>(data, e + 6);
            if (!min_alloc) break;
            const Node& s = segs->children[i];
            const std::string q = std::format("winnt: segment[{}].", i);
            k.eq(q + "sector", s.u("sector"), *sector);
            k.eq(q + "length", s.u("length"), *length);
            k.eq(q + "flags", s.u("flags"), *flags);
            k.eq(q + "min_alloc", s.u("min_alloc"), *min_alloc);
        }
    }
}

// ---- LE ----

void winnt_le(Checker& k, const Tree& t, ByteView data) {
    const Node& d = t.root;
    const auto dos = at<IMAGE_DOS_HEADER>(data, 0);
    if (!dos) return;
    const std::uint64_t nt = static_cast<std::uint32_t>(dos->e_lfanew);
    const auto h = at<IMAGE_VXD_HEADER>(data, nt);
    if (!h) return;   // (a header cut short: le.fmt reads its `try` fields as absent)
    const std::string a = "le.";
    eq_at(k, d, "lfanew", nt);
    eq_at(k, d, a + "byte_order", h->e32_border);
    eq_at(k, d, a + "word_order", h->e32_worder);
    eq_at(k, d, a + "level", h->e32_level);
    eq_at(k, d, a + "cpu", h->e32_cpu);
    eq_at(k, d, a + "os", h->e32_os);
    eq_at(k, d, a + "version", h->e32_ver);
    eq_at(k, d, a + "module_flags", h->e32_mflags);
    eq_at(k, d, a + "pages", h->e32_mpages);
    eq_at(k, d, a + "eip_object", h->e32_startobj);
    eq_at(k, d, a + "eip", h->e32_eip);
    eq_at(k, d, a + "esp_object", h->e32_stackobj);
    eq_at(k, d, a + "esp", h->e32_esp);
    eq_at(k, d, a + "page_size", h->e32_pagesize);
    eq_at(k, d, a + "last_page_bytes", h->e32_lastpagesize);
    eq_at(k, d, a + "fixup_size", h->e32_fixupsize);
    eq_at(k, d, a + "fixup_checksum", h->e32_fixupsum);
    eq_at(k, d, a + "loader_size", h->e32_ldrsize);
    eq_at(k, d, a + "loader_checksum", h->e32_ldrsum);
    eq_at(k, d, a + "object_table", h->e32_objtab);
    eq_at(k, d, a + "objects", h->e32_objcnt);
    eq_at(k, d, a + "page_map", h->e32_objmap);
    eq_at(k, d, a + "iterated_pages", h->e32_itermap);
    eq_at(k, d, a + "resources", h->e32_rsrctab);
    eq_at(k, d, a + "resource_count", h->e32_rsrccnt);
    eq_at(k, d, a + "resident_names", h->e32_restab);
    eq_at(k, d, a + "entry_table", h->e32_enttab);
    eq_at(k, d, a + "module_directives", h->e32_dirtab);
    eq_at(k, d, a + "module_directive_count", h->e32_dircnt);
    eq_at(k, d, a + "fixup_pages", h->e32_fpagetab);
    eq_at(k, d, a + "fixup_records", h->e32_frectab);
    eq_at(k, d, a + "import_modules", h->e32_impmod);
    eq_at(k, d, a + "import_module_count", h->e32_impmodcnt);
    eq_at(k, d, a + "import_names", h->e32_impproc);
    eq_at(k, d, a + "page_checksums", h->e32_pagesum);
    eq_at(k, d, a + "data_pages", h->e32_datapage);
    eq_at(k, d, a + "preload_pages", h->e32_preload);
    eq_at(k, d, a + "nonresident_names", h->e32_nrestab);
    eq_at(k, d, a + "nonresident_size", h->e32_cbnrestab);
    eq_at(k, d, a + "nonresident_checksum", h->e32_nressum);
    eq_at(k, d, a + "auto_data_object", h->e32_autodata);
    eq_at(k, d, a + "debug_info", h->e32_debuginfo);
    eq_at(k, d, a + "debug_size", h->e32_debuglen);
    eq_at(k, d, a + "instance_preload", h->e32_instpreload);
    eq_at(k, d, a + "instance_demand", h->e32_instdemand);
    eq_at(k, d, a + "heap_size", h->e32_heapsize);
    DWORD stack = 0;   // (winnt.h keeps the stack size in the first 4 of its 12 reserved bytes)
    std::memcpy(&stack, h->e32_res3, sizeof stack);
    eq_at(k, d, a + "stack_size", stack);
    eq_at(k, d, a + "resource_data", h->e32_winresoff);
    eq_at(k, d, a + "resource_size", h->e32_winreslen);
    eq_at(k, d, a + "device_id", h->e32_devid);
    eq_at(k, d, a + "kit_version", h->e32_ddkver);

    // the object table: (size, base, flags, first page, page count, reserved) dwords, e32_objcnt of them
    if (const Node* objects = path(d, "le.object_entries")) {
        k.eq("winnt: object table entries", objects->children.size(), h->e32_objcnt);
        for (std::size_t i = 0; i < std::min<std::size_t>(objects->children.size(), h->e32_objcnt); ++i) {
            const std::uint64_t e = nt + h->e32_objtab + 24ull * i;
            const auto vsize = at<DWORD>(data, e), base = at<DWORD>(data, e + 4), flags = at<DWORD>(data, e + 8),
                       first = at<DWORD>(data, e + 12), count = at<DWORD>(data, e + 16);
            if (!count) break;
            const Node& o = objects->children[i];
            const std::string q = std::format("winnt: object[{}].", i);
            k.eq(q + "vsize", o.u("vsize"), *vsize);
            k.eq(q + "base", o.u("base"), *base);
            k.eq(q + "flags", o.u("flags"), *flags);
            k.eq(q + "first_page", o.u("first_page"), *first);
            k.eq(q + "page_count", o.u("page_count"), *count);
        }
    }
}

}  // namespace

void compare_winnt(Checker& k, std::string_view format, const Tree& tree, ByteView data) {
    if (format == "mz") winnt_mz(k, tree, data);
    else if (format == "pe") winnt_pe(k, tree, data);
    else if (format == "ne") winnt_ne(k, tree, data);
    else if (format == "le") winnt_le(k, tree, data);
}

}  // namespace cb::formats::engine

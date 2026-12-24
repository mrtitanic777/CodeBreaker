// files/describe.cpp -- a file's description, by an added driver's answers or by CodeBreaker's own readers.
#include <algorithm>
#include <format>
#include <map>
#include <optional>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "files/files.hpp"
#include "files/kernel.hpp"

namespace cb::files {
namespace {

namespace inspect = formats::inspect;

// Every item of an enumeration, until its driver says there are no more (or has no such request).
template <class Info, class Request>
std::vector<Info> all(Request request) {
    std::vector<Info> out;
    for (std::uint32_t i = 0;; ++i) {
        Info info{};
        info.size = sizeof info;
        if (request(i, &info) != CB_STATUS_SUCCESS) return out;
        out.push_back(info);
    }
}

// The processor by the disassembler's names where the driver gives the family's.
std::string machine_name(const CbImageInfo& image) {
    const std::string machine = image.machine;
    if (machine == "x64") return "x86-64";
    return machine == "x86" ? std::format("x86-{}", image.addressBits) : machine;
}

std::vector<std::string> section_flags(std::uint32_t flags) {
    std::vector<std::string> out;
    for (const auto& [bit, name] : {std::pair{CB_SECTION_CODE, "code"}, std::pair{CB_SECTION_DATA, "data"}, std::pair{CB_SECTION_READABLE, "readable"},
                                    std::pair{CB_SECTION_WRITABLE, "writable"}, std::pair{CB_SECTION_EXECUTABLE, "executable"}})
        if ((flags & bit) != 0) out.emplace_back(name);
    return out;
}

// What the driver of an open module answers, as a description (path, name and size are the caller's).
void ask_driver(const Handle& module, const std::string& driver, inspect::Description& d) {
    const Kernel& kernel = module.kernel();
    CbImageInfo image{};
    image.size = sizeof image;
    if (CB_FAILED(kernel.QueryImage(module.get(), &image))) {
        d.notes.push_back(std::format("{} opened the file but does not say what it is", driver));
        return;
    }
    const auto address = [&](std::uint64_t at) -> inspect::Address {
        if (image.addressBits != 16) return at;
        return inspect::SegmentAddress{static_cast<std::uint32_t>(at >> 16), static_cast<std::uint32_t>(at & 0xFFFF), inspect::SegmentAddress::Style::NeSegment};
    };
    inspect::Summary s;
    s.format = image.format;
    s.type = "program";
    s.machine = machine_name(image);
    s.module = image.moduleName;
    s.image_base = image.imageBase;
    if (image.entryPoint != 0) s.entry = address(image.entryPoint);
    for (const CbSectionInfo& section : all<CbSectionInfo>([&](std::uint32_t i, CbSectionInfo* p) { return kernel.EnumerateSections(module.get(), i, p); })) {
        const bool code = (section.flags & CB_SECTION_CODE) != 0;
        d.sections.push_back({.name = section.name, .address = address(section.address), .size = section.memorySize, .file_offset = section.fileOffset,
                              .file_size = section.fileSize, .flags = section_flags(section.flags), .code = code});
        if (code) s.code_bytes += section.memorySize;
    }
    d.exports.module = image.moduleName;
    for (const CbFunctionInfo& f : all<CbFunctionInfo>([&](std::uint32_t i, CbFunctionInfo* p) { return kernel.EnumerateFunctions(module.get(), i, p); })) {
        if ((f.flags & CB_FUNCTION_EXPORTED) == 0) continue;
        inspect::ExportSymbol symbol;
        if (f.name[0] != '\0') symbol.name = f.name;
        symbol.ordinal = f.ordinal;
        symbol.address = address(f.address);
        d.exports.symbols.push_back(std::move(symbol));
    }
    for (const CbImportInfo& i : all<CbImportInfo>([&](std::uint32_t n, CbImportInfo* p) { return kernel.EnumerateImports(module.get(), n, p); })) {
        const bool delay = (i.flags & CB_IMPORT_DELAY_LOADED) != 0;
        auto group = std::ranges::find_if(d.imports, [&](const inspect::ImportModule& m) { return m.module == i.module && m.delay == delay; });
        if (group == d.imports.end()) group = d.imports.insert(d.imports.end(), {.module = i.module, .delay = delay, .symbols = {}});
        inspect::ImportSymbol symbol;
        if (i.name[0] != '\0') symbol.name = i.name;
        if ((i.flags & CB_IMPORT_BY_ORDINAL) != 0) symbol.ordinal = i.ordinal;
        if (i.address >= image.imageBase && image.addressBits != 16 && i.address != 0) symbol.slot = i.address - image.imageBase;
        group->symbols.push_back(std::move(symbol));
        ++s.imports;
    }
    for (const CbResourceInfo& r : all<CbResourceInfo>([&](std::uint32_t i, CbResourceInfo* p) { return kernel.EnumerateResources(module.get(), i, p); })) {
        const std::string_view known = inspect::resource_type_name(r.typeId);
        const std::string type = r.type[0] != '\0' ? std::string(r.type) : known.empty() ? std::format("#{}", r.typeId) : std::string(known);
        auto group = std::ranges::find_if(d.resources.types, [&](const inspect::ResourceType& t) { return t.type == type; });
        if (group == d.resources.types.end()) {
            group = d.resources.types.insert(d.resources.types.end(), inspect::ResourceType{});
            group->type = type;
            if (r.typeId != 0) group->id = static_cast<std::int32_t>(r.typeId);
        }
        inspect::ResourceItem item;
        if (r.name[0] != '\0') item.name = r.name;
        else item.id = r.nameId;
        item.language = r.language;
        if (r.fileOffset != 0) item.offset = r.fileOffset;
        item.size = r.fileSize;
        item.type_id = r.typeId != 0 ? static_cast<std::int32_t>(r.typeId) : -1;
        group->items.push_back(std::move(item));
    }
    s.sections = d.sections.size();
    s.exports = d.exports.symbols.size();
    s.import_modules = d.imports.size();
    s.resources = d.resources.count();
    d.format = image.format;
    d.kind = driver;
    d.summary = std::move(s);
    d.notes.push_back(std::format("read by {}", driver));
    d.ok = true;
}

// Whether a driver CodeBreaker does not ship is loaded. Without one nobody but the own readers can claim a file, and the kernel is not asked.
bool any_added(const Kernel& kernel) {
    return std::ranges::any_of(kernel.driver_names(), [](const std::string& name) { return !is_own_driver(name); });
}

// The description by the added driver that `open` finds for the file; nullopt when it is not an added driver's.
template <class Open>
std::optional<inspect::Description> by_added_driver(Open open) {
    const Kernel* kernel = Kernel::get();
    if (kernel == nullptr || !any_added(*kernel)) return std::nullopt;
    CbHandle opened = CB_INVALID_HANDLE;
    if (CB_FAILED(open(*kernel, &opened))) return std::nullopt;
    const Handle module(*kernel, opened);
    const std::string driver = kernel->driver_of(module.get());
    if (is_own_driver(driver)) return std::nullopt;
    inspect::Description d;
    ask_driver(module, driver, d);
    return d;
}

}  // namespace

std::vector<std::string> drivers() {
    const Kernel* kernel = Kernel::get();
    return kernel == nullptr ? std::vector<std::string>{} : kernel->driver_names();
}

inspect::Description describe(const std::filesystem::path& path, const inspect::DescribeHooks& hooks) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec)) {
        try {
            const std::string text = fs::to_text(path);
            if (auto d = by_added_driver([&](const Kernel& k, CbHandle* h) { return k.OpenImage(text.c_str(), CB_OBJECT_UNIQUE_NAME, h); })) {
                d->path = text;
                d->name = text::lower(fs::to_text(path.filename()));
                d->size = fs::file_size(path);
                return std::move(*d);
            }
        } catch (const std::exception&) {   // (describe never throws: the own readers say what is wrong with the file)
        }
    }
    return inspect::describe(path, hooks);
}

inspect::Description describe(Bytes data, std::string_view name) {
    try {
        const std::string text(name.empty() ? std::string_view("memory") : name);
        if (auto d = by_added_driver([&](const Kernel& k, CbHandle* h) { return k.OpenImageBytes(text.c_str(), data.data(), data.size(), CB_OBJECT_UNIQUE_NAME, h); })) {
            d->path = std::string(name);
            d->name = text::lower(name);
            d->size = data.size();
            return std::move(*d);
        }
    } catch (const std::exception&) {
    }
    return inspect::describe(std::move(data), name);
}

}  // namespace cb::files

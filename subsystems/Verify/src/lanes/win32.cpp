// cb-unity: alone
// verify/lanes/win32.cpp -- the 32-bit judge lane as a Kind: its profile, the module prepared and built, and the verdict of one function
// (see win32.hpp).

#include "verify/lanes/win32.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <functional>
#include <iterator>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "decompile/decompiler.hpp"
#include "formats/pe_functions.hpp"
#include "jobs/workers.hpp"
#include "verify/lanes/win32_internal.hpp"
#include "base/stage_timer.hpp"

namespace cb::verify::lanes {

namespace stdfs = std::filesystem;

namespace {

std::uint32_t dword_at(const Bytes& b, std::size_t at) { return std::uint32_t(b.at(at)) | std::uint32_t(b.at(at + 1)) << 8 | std::uint32_t(b.at(at + 2)) << 16 | std::uint32_t(b.at(at + 3)) << 24; }
void put_dword(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b.at(at + i) = static_cast<std::uint8_t>(v >> (8 * i));
}

// Adds a section of code at the end of a 32-bit program's file: what `make` gives for the address it gets. Its address, or none where the headers have no
// room for one more.
std::optional<std::uint32_t> add_code(Bytes& file, const std::function<Bytes(std::uint32_t)>& make) {
    const std::size_t pe = dword_at(file, 0x3C), optional = pe + 24;
    const std::size_t count = file.at(pe + 6) | std::size_t(file.at(pe + 7)) << 8, table = optional + (file.at(pe + 20) | std::size_t(file.at(pe + 21)) << 8);
    const std::size_t row = table + 40 * count;
    const std::uint32_t align = dword_at(file, optional + 32), file_align = dword_at(file, optional + 36);
    if (align == 0 || file_align == 0 || row + 40 > dword_at(file, optional + 60)) return std::nullopt;
    for (std::size_t i = row; i < row + 40; ++i)
        if (file.at(i) != 0) return std::nullopt;
    const auto up = [](std::uint64_t n, std::uint32_t to) { return static_cast<std::uint32_t>((n + to - 1) / to * to); };
    const std::uint32_t rva = up(dword_at(file, optional + 56), align), at = dword_at(file, optional + 28) + rva;
    const Bytes code = make(at);
    const std::uint32_t raw = up(file.size(), file_align), size = up(code.size(), file_align);
    file.resize(std::size_t(raw) + size);
    std::ranges::copy(code, file.begin() + raw);
    std::ranges::copy(std::string_view(".judge"), file.begin() + static_cast<std::ptrdiff_t>(row));
    put_dword(file, row + 8, static_cast<std::uint32_t>(code.size()));
    put_dword(file, row + 12, rva);
    put_dword(file, row + 16, size);
    put_dword(file, row + 20, raw);
    put_dword(file, row + 36, 0x60000020);   // code, may be read and run
    file[pe + 6] = static_cast<std::uint8_t>(count + 1);
    file[pe + 7] = static_cast<std::uint8_t>((count + 1) >> 8);
    put_dword(file, optional + 56, up(std::uint64_t(rva) + code.size(), align));
    return at;
}

// The file's size and modification time: what tells one build of a tool from another.
std::string file_stamp(const stdfs::path& file) {
    std::error_code ec;
    const auto size = stdfs::file_size(file, ec);
    if (ec) return "";
    const auto time = cb::fs::last_write_time(file, ec);
    return std::format("{}:{}:{}", file.filename().string(), size, ec ? 0 : time.time_since_epoch().count());
}

// A build as its judge needs it: the thunk compiler's stubs, and where each function is in the original and in the rebuild.
std::string handed_over(const Win32Stubs& stubs, const std::map<std::uint64_t, std::int64_t>& pointer_calls, const std::map<std::string, Win32Lane::Item>& items) {
    jobs::TokenWriter out;
    out.integer(static_cast<std::int64_t>(stubs.at.size()));
    for (const auto& [va, name] : stubs.at) {
        const auto argc = stubs.argc.find(name);
        const bool known = argc != stubs.argc.end();   // (no `ret` was found, or one that removes no whole number of arguments: they differ)
        out.integer(static_cast<std::int64_t>(va)).text(name).integer(!known ? -2 : argc->second.value_or(-1));
    }
    out.integer(static_cast<std::int64_t>(pointer_calls.size()));
    for (const auto& [site, dwords] : pointer_calls) out.integer(static_cast<std::int64_t>(site)).integer(dwords);
    out.integer(static_cast<std::int64_t>(items.size()));
    for (const auto& [name, item] : items) {
        out.text(name).text(item.key).integer(item.va).text(fs::to_text(item.dll)).integer(static_cast<std::int64_t>(item.entry)).integer(item.regs)
            .integer(static_cast<std::int64_t>(item.given)).integer(static_cast<std::int64_t>(item.result));
    }
    return out.str();
}

}  // namespace

Win32Lane::Win32Lane(Services services) : services_(std::move(services)) {}
Win32Lane::~Win32Lane() = default;

const std::string& Win32Lane::name() const {
    static const std::string kName = "pe";
    return kName;
}

reconstruct::KindTraits Win32Lane::traits() {
    reconstruct::KindTraits t;
    t.per_function = true;   // a verdict holds while the function and what it reaches are unchanged
    return t;
}

std::vector<std::uint32_t> Win32Lane::functions(const stdfs::path& module_path) {
    const formats::pe_functions::PeCarve carve = formats::pe_functions::PeCarve::open(module_path);
    std::vector<std::uint32_t> out;
    for (const auto& [start, function] : carve.functions()) out.push_back(start);   // (the map's order: ascending)
    return out;
}

// ---- the profile -----------------------------------------------------------------------------------------------------------------

Profile Win32Lane::profile(const stdfs::path&) const {
    // Everything OTHER than a body's own source that a verdict depends on: the pipeline and oracle revisions, the inputs each body is run on, the
    // compiler and its flags. The digest is part of every body's signature, so changing any of these re-verifies the corpus without anyone having to
    // remember to bump a number; the settings are stored beside it.
    emulate::pcode::Lifter* lifter = services_.lifters != nullptr ? services_.lifters->get(emulate::pcode::Mode::X86Flat32) : nullptr;
    const bool paths = lane_common::guided_on() && lane_common::concolic_on() && lifter != nullptr;
    std::string settings = std::format("win32 rev {} compare {} max_calls {} max_support {} directed {} {} guided {} {}", kRev, compare::kRevision, kMaxCalls,
                                       kMaxSupport, kMaxDirected, kHarvestDepth, lane_common::kGuidedBudget, lane_common::kMaxGuided);
    // (and whether the paths are explored, and with what: the lifter and its specification)
    settings += std::format(" paths {} {} {} {} {} {}", paths ? concolic::kRevision : 0, lane_common::kPathBudget, lane_common::kMaxPaths, lane_common::kGuidedRest, concolic::kSolverSteps,
                            paths && services_.lifters != nullptr ? file_stamp(services_.lifters->config().exe) : std::string());
    settings += " inputs";
    for (const Vector& v : vectors()) settings += " [" + win32::vector_text(v) + "]";
    settings += " confirm";
    for (const Vector& v : confirm_vectors()) settings += " [" + win32::vector_text(v) + "]";
    settings += " cflags";
    for (const std::string& flag : build::functions::cflags32()) settings += std::format(" {}", flag);
    // (not the decompiler's revision: a verdict is for a text, whichever revision wrote it)
    settings += std::format(" compiler {}{}{}", file_stamp(services_.tools.compiler.exe), build::functions::made_by(), build::functions::linked_by());
    return {crypto::to_hex(crypto::sha1(as_bytes(settings))).substr(0, 12), settings};
}

// ---- the module as source --------------------------------------------------------------------------------------------------------

std::unique_ptr<Prepared> Win32Lane::prepare(const stdfs::path& module_path, const stdfs::path& work) const {
    if (!services_.compilable) throw UsageError("the 32-bit lane has no way to make a module compilable");
    auto p = std::make_unique<PreparedModule>();
    const std::vector<std::uint32_t> addresses = functions(module_path);
    const std::vector<decompile::c_text::Va> starts(addresses.begin(), addresses.end());
    p->module = services_.compilable(module_path, starts, work);
    const decompile::c_text::Compilable32& m = p->module;
    p->header = m.preamble;
    p->order = m.order;
    for (const auto& [name, text] : m.texts) p->texts[name] = text;
    for (const auto& [va, name] : m.by_va) {
        p->va[name] = va;
        p->key[name] = text::hex(static_cast<std::uint64_t>(va));
    }
    for (const std::uint32_t va : addresses) p->all_keys.push_back(text::hex(va));
    std::ranges::sort(p->all_keys);
    // The module is one translation unit: any change to it may change any function's build.
    std::string all = std::to_string(decompile::decompiler::kRevision);
    all += '\0';
    all += p->header;
    all += '\0';
    for (const std::string& name : p->order) {
        if (const auto text = p->texts.find(name); text != p->texts.end()) all += text->second;
    }
    p->sig = crypto::to_hex(crypto::sha1(as_bytes(all)));
    return p;
}

// ---- the build -------------------------------------------------------------------------------------------------------------------

Built Win32Lane::build(const Prepared& prepared, const stdfs::path& module_path, const stdfs::path& work) const {
    if (!services_.build_dll) throw UsageError("the 32-bit lane has no way to build the functions");
    const auto& p = static_cast<const PreparedModule&>(prepared);
    const decompile::c_text::Compilable32& m = p.module;
    auto ctx = std::make_shared<Context>(services_, module_path);
    if (services_.pointer_calls) ctx->pointer_calls = services_.pointer_calls(module_path);
    std::set<std::uint64_t> read;   // the functions whose result a caller reads
    if (services_.results_read)
        for (const std::uint64_t va : services_.results_read(module_path)) read.insert(va);

    // A flat thunk's stubs are the thunk compiler's, not C: not rebuilt, so a call to one goes to the original's (build32: a jump to it), which the
    // judge enters as an import.
    std::set<std::uint64_t> stub_addresses;
    if (services_.flat_thunk_stubs) {
        const formats::pe_functions::PeCarve carve = formats::pe_functions::PeCarve::open(module_path);
        for (const std::uint64_t va : services_.flat_thunk_stubs(module_path)) {
            stub_addresses.insert(va);
            const std::string stub_name = std::format("stub_{:x}", va);
            ctx->stubs.at[va] = stub_name;
            ctx->stubs.argc[stub_name] = thunk_arguments(carve, ctx->decoder(), static_cast<std::uint32_t>(va));
        }
    }

    // Nor is KERNEL32's way into the drivers C: what lies behind it is not there, and takes off as many arguments as each call has.
    if (services_.hand_on)
        for (const std::uint64_t va : services_.hand_on(module_path))
            if (stub_addresses.insert(va).second) ctx->stubs.at[va] = std::format("{}_{:x}", kHandsOn, va);

    // Only functions with a known address are built. The rest are library routines recognised by signature (__allshl, _memcpy): they belong to the
    // C runtime, which is linked.
    std::vector<std::string> placed;
    for (const std::string& name : p.order) {
        const auto va = p.va.find(name);
        if (va != p.va.end() && !stub_addresses.contains(static_cast<std::uint64_t>(va->second))) placed.push_back(name);
    }
    const build::functions::Built32 b = services_.build_dll(module_path, m, placed, work);

    Built built;
    std::map<std::string, Item> items;
    for (const auto& [name, why] : b.dropped) built.missing[name] = why;
    for (const std::string& name : placed) {
        if (built.missing.contains(name)) continue;
        const auto where = b.where.find(name);
        if (!b.dll || where == b.where.end()) {
            built.missing[name] = "not in the build";
            continue;
        }
        Item item;
        item.key = p.key.at(name);
        item.va = static_cast<std::uint32_t>(p.va.at(name));
        item.dll = *b.dll;
        item.entry = where->second;
        item.regs = m.in_edx.contains(name) ? 2 : m.in_ecx.contains(name) ? 1 : 0;
        const auto declared = m.declarations.find(name);
        if (declared != m.declarations.end()) item.result = result_of(declared->second);
        item.given = registers_given(m.preamble, declared != m.declarations.end() ? std::string_view(declared->second) : std::string_view(), name);
        if (const std::string* const t = m.texts.find(name); t != nullptr && item.result == Result::Word && gives_nothing(*t))
            item.result = read.contains(item.va) ? Result::Lost : Result::Nothing;
        built.items.push_back(name);
        items[name] = std::move(item);
    }
    for (const auto& [name, code] : b.objects) {   // (what its declaration tells the judge goes with its code)
        const auto item = items.find(name);
        built.objects[name] = item == items.end() ? code : std::format("{} {} {}", code, item->second.regs, static_cast<int>(item->second.result));
    }
    if (const Win32Footprints* all = ctx->footprints())
        for (const auto& [name, item] : items)
            if (const std::string& digest = all->of(item.va).digest; !digest.empty()) built.footprints[name] = digest;
    built.handed = handed_over(ctx->stubs, ctx->pointer_calls, items);
    place_originals(*ctx, items);
    built.judge = [ctx, items = std::move(items)](const std::string& name) { return judge_function(*ctx, items.at(name)); };
    return built;
}

void Win32Lane::place_originals(Context& context, const std::map<std::string, Item>& items) {
    if (items.empty()) return;
    const std::uint64_t base = context.image_span(items.begin()->second.dll).first;
    for (const auto& [name, item] : items) {
        const std::uint64_t at = item.entry < base ? base + item.entry : item.entry;
        context.original_of[at] = item.va;
        context.rebuilt_of[item.va] = static_cast<std::uint32_t>(at);
    }
}

std::map<std::string, Win32Lane::Item> Win32Lane::read_handed(const std::string& handed, Context& context, std::vector<std::string>& order) {
    Context* const ctx = &context;
    jobs::TokenReader in(handed);
    for (std::int64_t n = in.integer(); n > 0; --n) {
        const auto va = static_cast<std::uint64_t>(in.integer());
        const std::string name = in.text();
        const std::int64_t argc = in.integer();
        ctx->stubs.at[va] = name;
        if (argc != -2) ctx->stubs.argc[name] = argc == -1 ? std::nullopt : std::optional<std::int64_t>(argc);
    }
    for (std::int64_t n = in.integer(); n > 0; --n) {
        const auto site = static_cast<std::uint64_t>(in.integer());
        ctx->pointer_calls[site] = in.integer();
    }
    std::map<std::string, Item> items;
    for (std::int64_t n = in.integer(); n > 0; --n) {
        std::string name = in.text();
        Item item;
        item.key = in.text();
        item.va = static_cast<std::uint32_t>(in.integer());
        item.dll = fs::from_text(in.text());
        item.entry = static_cast<std::uint64_t>(in.integer());
        item.regs = static_cast<int>(in.integer());
        item.given = static_cast<std::uint32_t>(in.integer());
        item.result = static_cast<Result>(in.integer());
        order.push_back(name);
        items.emplace(std::move(name), std::move(item));
    }
    return items;
}

Built Win32Lane::reopen(const std::string& handed, const stdfs::path& module_path) const {
    auto ctx = std::make_shared<Context>(services_, module_path);
    Built built;
    std::map<std::string, Item> items = read_handed(handed, *ctx, built.items);
    built.handed = handed;
    place_originals(*ctx, items);
    built.judge = [ctx, items = std::move(items)](const std::string& name) { return judge_function(*ctx, items.at(name)); };
    return built;
}

std::optional<Built> Win32Lane::with_originals(const Built& made, const std::set<std::string>& names, const stdfs::path& module_path) const {
    if (made.handed.empty()) return std::nullopt;
    auto ctx = std::make_shared<Context>(services_, module_path);
    Built built;
    std::map<std::string, Item> items = read_handed(made.handed, *ctx, built.items);
    if (items.empty()) return std::nullopt;
    const stdfs::path dll = items.begin()->second.dll;
    const formats::pe::Image image = formats::pe::Image::open(dll);
    const std::uint64_t base = image.header().image_base;
    std::map<std::uint32_t, std::uint32_t> original_of;   // of `names`: where a function is in the rebuild -> in the original
    std::set<std::uint32_t> entries;
    std::map<std::uint32_t, std::uint32_t> given;   // the registers that hold arguments of it
    for (const auto& [name, item] : items) {
        const auto at = static_cast<std::uint32_t>(item.entry < base ? base + item.entry : item.entry);
        entries.insert(at);
        if (names.contains(name)) original_of[at] = item.va, given[at] = item.given;
    }
    if (original_of.empty()) return std::nullopt;
    // Each `call` and `jmp` of the code whose target is the first byte of one of them, but in the function itself. (Four bytes of anything else
    // that read as such a target are one chance in millions; a run they spoilt would differ, and the function stay as it is.)
    Bytes bytes(image.data().begin(), image.data().end());
    // What C calls gets nothing in EAX, ECX and EDX but its own arguments: the calls go there by way of code that fills these with values of no
    // meaning. (KERNEL32's bff7426d gives back the EAX it was called with. C that returns "its result" was right wherever the compiler had left that in EAX.)
    std::map<std::uint32_t, std::uint32_t> by_way_of;
    const bool filled = add_code(bytes, [&](std::uint32_t start) {
        Bytes code;
        for (const auto& [at, original] : original_of) {
            by_way_of[at] = start + static_cast<std::uint32_t>(code.size());
            const auto fill = [&](std::uint8_t mov, std::uint32_t value) {
                code.push_back(mov);
                code.resize(code.size() + 4);
                put_dword(code, code.size() - 4, value);
            };
            const std::uint32_t held = given.at(at);
            if ((held & kInEax) == 0) fill(0xB8, 0x5EA5C0DE);     // mov eax, ...
            if ((held & kInEcx) == 0) fill(0xB9, 0x6EA5C0DE);     // mov ecx, ...
            if ((held & kInEdx) == 0) fill(0xBA, 0x7EA5C0DE);     // mov edx, ...
            fill(0xE9, original - (start + static_cast<std::uint32_t>(code.size()) + 5));   // jmp
        }
        return code;
    }).has_value();
    if (!filled) return std::nullopt;
    for (const formats::pe::Section& section : image.sections()) {
        if (!section.is_code() || section.raw_ptr >= bytes.size()) continue;
        const std::size_t size = std::min<std::size_t>(section.raw_size, bytes.size() - section.raw_ptr);
        const auto start = static_cast<std::uint32_t>(base + section.virtual_address);
        for (std::size_t i = 0; i + 5 <= size; ++i) {
            std::uint8_t* const p = bytes.data() + section.raw_ptr + i;
            if (p[0] != 0xE8 && p[0] != 0xE9) continue;
            const std::uint32_t next = start + static_cast<std::uint32_t>(i) + 5;
            const std::uint32_t target = next + (std::uint32_t(p[1]) | std::uint32_t(p[2]) << 8 | std::uint32_t(p[3]) << 16 | std::uint32_t(p[4]) << 24);
            const auto there = original_of.find(target);
            if (there == original_of.end()) continue;
            const auto after = entries.upper_bound(next - 5);
            if (after != entries.begin() && *std::prev(after) == target) continue;   // (its own)
            put_dword(bytes, section.raw_ptr + i + 1, by_way_of.at(target) - next);
            i += 4;
        }
    }
    stdfs::path beside = dll;
    beside.replace_filename(dll.stem().native() + stdfs::path(".originals").native() + dll.extension().native());
    fs::write_file(beside, bytes);
    for (auto& [name, item] : items) item.dll = beside;
    place_originals(*ctx, items);
    built.handed = handed_over(ctx->stubs, ctx->pointer_calls, items);
    built.judge = [ctx, items = std::move(items)](const std::string& name) { return judge_function(*ctx, items.at(name)); };
    return built;
}

// ---- one function ----------------------------------------------------------------------------------------------------------------

store::Judgement Win32Lane::judge_function(const Context& context, const Item& item) {
    const base::StageTimer total("judge.function (total)");
    const struct KeepRuns {
        const Context& context;
        std::uint64_t function;
        ~KeepRuns() { context.keep_runs(function); }
    } keep_runs{context, item.va};
    const store::Judgement made = lane_common::judged([&]() -> store::Judgement {
        const Shape shape = item.regs == 2 ? Shape(&Win32Lane::in_ecx_edx) : item.regs == 1 ? Shape(&Win32Lane::in_ecx) : Shape();
        const auto shaped = [&](const Vector& v) {
            Vector s = shape ? shape(v) : v;
            s.result = item.result;
            return s;
        };

        const RunOriginal original = [&](const Vector& v) { return win32::fingerprint(context, context.original, item.va, shaped(v)); };
        // The original gives EBX, ESI, EDI and EBP back as they were, or C cannot say what it does. Where it comes back without them, most often one of its calls
        // was given a wrong count of arguments, the same for both builds, which nothing else shows (KERNEL32's BFF86EAE called a driver with one too few).
        bool lost = false;
        std::size_t left_out = 0;   // inputs on which the original follows what is left on the stack
        constexpr std::size_t kLogged = 48;
        std::vector<win32::Logged> alike;                  // the inputs on which both do the same, one for each way through the original
        std::set<std::vector<std::int64_t>> ways;
        std::string further;        // where the larger limit told the two apart: how
        const bool gives_none = item.result == Result::Nothing || item.result == Result::Lost;
        const auto rebuilt_as = [&](const Vector& v, bool own_functions) {
            // A rebuild may spend many more instructions than the original on the same work -- a C loop where the original filled memory with one
            // `rep stosd` (dnr.exe's memset over 64 KB: 16,418 steps for the original, 229,414 for the loop, the same 16,387 writes) -- and stop at
            // the step limit where the original returned. Such a run is tried again with room before it counts as different -- also where the
            // original itself stopped at the limit: the rebuild must reach every call the original made by then. Or where it came to a fault: it is
            // compared by the place it ends at, and a run that was cut off has none.
            const compare::Fingerprint a = win32::fingerprint(context, context.original, item.va, shaped(v));   // (kept: made once)
            if (!a.err && a.saved && !*a.saved && !v.given_back && v.answers.empty()) lost = true;
            Vector given = shaped(v);
            given.own_functions = own_functions;
            given.pads = win32::pads_called(a);
            compare::Fingerprint b = win32::fingerprint(context, item.dll, item.entry, given, item.va);
            const bool does_all = !a.err && !b.err && a.truncated && compare::first_difference(a, b) == compare::Difference::None;   // (cut off both, and ours has done what the original had by then)
            if (b.truncated && !does_all && b.exit != compare::kExitWildCall && a.exit != compare::kExitWildCall) {
                Vector roomy = given;
                roomy.room = kRoom;
                b = win32::fingerprint(context, item.dll, item.entry, roomy, item.va);
            }
            if (!a.err && !b.err && a.exit == compare::kExitTruncated && b.exit != compare::kExitTruncated) {   // (what the calls take that the original comes to later)
                Vector roomy = shaped(v);
                roomy.room = kRoom;
                const compare::Fingerprint on = win32::fingerprint(context, context.original, item.va, roomy);
                if (auto pads = win32::pads_called(on); !on.err && pads.size() > given.pads->size()) {
                    given.pads = std::move(pads);
                    Vector longer = given;   // (it may have needed the room itself)
                    longer.room = kRoom;
                    b = win32::fingerprint(context, item.dll, item.entry, longer, item.va);
                }
            }
            const RunOriginal again = [&](const Vector& w) {   // (the same run asked for more: with room, which changes nothing of a run that ended)
                Vector roomy = shaped(w);
                roomy.pads = given.pads;
                roomy.own_functions = own_functions;
                roomy.room = kRoom;
                return win32::fingerprint(context, item.dll, item.entry, roomy, item.va);
            };
            if (std::optional<compare::Fingerprint> own = ended_past_the_limit(original, v, a, b, gives_none ? 0xFFFFFFFFu : 0u, again, further.empty() ? &further : nullptr)) b = std::move(*own);
            if (std::optional<compare::Fingerprint> own = without_leftover_arguments(original, v, a, b)) b = std::move(*own);
            // (a call that fills nothing leaves the original with a buffer of its own that nobody wrote, and a count that a call was made to give back can lead
            // it past the end of one: what it finds there each compiler lays out its own way. Of a result alone that is said only in the second case: the
            // upper half of EAX is often left over, and the rest is right or wrong all the same. Of memory it is said on any input, for it is said place by
            // place: COMCTL32's BFEEAD15 has UnionRect and DrawText fill rectangles of its callees, a run fills none, and what they held went into its caller's)
            if (!a.err && !b.err) {
                const compare::Difference d = compare::first_difference(a, b);
                const bool by_way = d == compare::Difference::Exit || d == compare::Difference::Deps || d == compare::Difference::Writes, given_something = v.given_back || !v.answers.empty();
                const bool left_over = d != compare::Difference::None && (by_way || given_something) && follows_leftovers(original, v, a, b, d, again);
                if (left_over) b.err = kLeftOut;
            }
            if (!a.err && !b.err && alike.size() < kLogged && compare::first_difference(a, b) == compare::Difference::None && ways.insert(a.reach).second) {
                Vector roomy = given;
                roomy.room = kRoom;
                alike.push_back({shaped(v), std::move(roomy)});
            }
            return b;
        };
        // An input with the address of one of the module's functions is most often that function, and the rebuild's own is somewhere else. It may be a number all
        // the same -- COMCTL32's BFEFBB6D multiplies the one an input has there by chance -- or go to the original's own code, which a rebuild calls where its C
        // is wrong (GDI32's BFF4946C, whose BFF493B2 compares it). So it is the same for both first, and the rebuild's own only where they differ then.
        const RunOriginal rebuilt = [&](const Vector& v) {
            const std::string before = further;
            compare::Fingerprint b = rebuilt_as(v, false);
            if (win32::holds_a_function(shaped(v), context.rebuilt_of)) {
                const compare::Fingerprint a = original(v);
                if (!a.err && (b.err || compare::first_difference(a, b) != compare::Difference::None))
                    if (compare::Fingerprint own = rebuilt_as(v, true); !own.err && compare::first_difference(a, own) == compare::Difference::None) {
                        b = std::move(own);
                        further = before;
                    }
            }
            if (b.err == kLeftOut) ++left_out;
            return b;
        };

        bool leaves = false;   // (the original came back with a value its C does not give)
        std::shared_ptr<concolic::Stats> found;
        const std::vector<Vector> fixed = vectors();
        const std::vector<Vector> confirm = confirm_vectors();
        const compare::Outcome outcome = compare::compare<Vector>(
            original, rebuilt, fixed, confirm, {.insns = context.insn_count(item.va), .cut_off_counts_for_new_code = true, .only_ended = true,
             .meant_end = [](const compare::Fingerprint& a) { return !a.deps.empty() && never_returns(std::string_view(a.deps.back()).substr(0, a.deps.back().find('('))); }},
            [&](const std::set<std::int64_t>&, const std::set<std::int64_t>& reached) { return win32::directed_and_guided(context, item.va, reached, shape, &found); },
            [&](const RunOriginal& retail, const Vector& v, const compare::Fingerprint& a) {
                if (const std::uint32_t bits = undefined_ret_bits(retail, v, a); bits != 0 || !gives_none) return bits;
                leaves = true;
                return 0xFFFFFFFFu;
            });
        std::vector<std::string> limits = outcome.limit_codes();
        if (left_out != 0) limits.push_back(std::format("{}={}", kLeftOutInputs, left_out));
        // (also where the build left the right value there: by chance, and only as this compiler builds it)
        const auto gives = [&](const Vector& v) {
            const compare::Fingerprint a = original(v);
            if (a.err || !a.ret) return false;
            if (undefined_ret_bits(original, v, a) == 0) return true;
            // (EAX as it was at the call is a result as well where a caller goes on with it, and no C gives that back: KERNEL32's BFF7426D)
            Vector other = v;
            other.eax = 0x5A5A1234;
            return original(other).ret == other.eax;
        };
        if (item.result == Result::Lost && outcome.verdict != store::Verdict::Divergent && (leaves || std::ranges::any_of(fixed, gives)))
            return {store::Verdict::Divergent, "result-lost", limits, "a caller reads the original's result, and its C gives none", false};
        if (lost && outcome.verdict != store::Verdict::Divergent) return {store::Verdict::Divergent, "registers-lost", limits, "the original comes back with EBX, ESI, EDI or EBP changed", false};
        // The stack is all zeros here and never in Windows: C that reads a variable nothing gave a value looks right on zeros. (NOTEPAD's Find: a field of the
        // structure its frame was made into, whose value the original has from elsewhere.)
        if (outcome.verdict != store::Verdict::Divergent) {
            std::vector<Vector> inputs = fixed;
            inputs.insert(inputs.end(), confirm.begin(), confirm.end());
            for (const Vector& v : inputs) {
                const Vector other = with_leftovers(v);
                const compare::Fingerprint a = original(v), again = original(other);
                if (a.err || again.err || compare::first_difference(a, again) != compare::Difference::None) continue;   // (the original follows them itself)
                const compare::Fingerprint b = rebuilt(other);
                const std::uint32_t no_result = gives_none ? 0xFFFFFFFFu : undefined_ret_bits(original, v, a);
                if (const compare::Difference d = b.err ? compare::Difference::None : compare::first_difference(again, b, no_result); d != compare::Difference::None)
                    return {store::Verdict::Divergent, "reads-what-nothing-gave", limits, std::format("with other values on the stack: {}", compare::reason(d)), false};
            }
        }
        if (outcome.verdict != store::Verdict::Divergent)
            if (const std::string other = win32::records(context, item, alike); !other.empty()) return {store::Verdict::Divergent, "record-differs", limits, other, false};
        if (outcome.verdict != store::Verdict::Divergent)
            if (const auto handled = win32::handlers(context, item)) {
                if (!handled->difference.empty()) return {store::Verdict::Divergent, "exception-handler", limits, handled->difference, false};
                if (!handled->ran) limits.emplace_back(kNoHandler);
            }
        if (leaves && outcome.verdict != store::Verdict::Divergent) limits.emplace_back(kLeaves);
        if (outcome.verdict != store::Verdict::Divergent) {
            const std::vector<std::string> paths = lane_common::path_limits(found.get());
            limits.insert(limits.end(), paths.begin(), paths.end());
        }
        const bool by_further = outcome.verdict == store::Verdict::Divergent && !further.empty() && outcome.detail.starts_with(std::format("exit {} ", compare::kExitTruncated));
        return {outcome.verdict, outcome.reason, limits, by_further ? std::format("{}; with more steps: {}", outcome.detail, further) : outcome.detail, !context.strayed(item.va)};
    });
    return made;
}

bool Win32Lane::gives_nothing(std::string_view text) {
    bool any = false;
    for (std::size_t at = text.find("return"); at != std::string_view::npos; at = text.find("return", at + 6)) {
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
        if ((at > 0 && word(text[at - 1])) || (at + 6 < text.size() && word(text[at + 6]))) continue;
        if (at + 6 >= text.size() || text[at + 6] != ';') return false;
        any = true;
    }
    return any;   // (the decompiler ends each function with one)
}

std::uint32_t Win32Lane::registers_given(std::string_view header, std::string_view declaration, std::string_view name) {
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    const auto kind = [](std::string_view reg) -> std::uint32_t {
        if (reg == "eax" || reg == "ax" || reg == "al" || reg == "ah") return kInEax;
        if (reg == "ecx" || reg == "cx" || reg == "cl" || reg == "ch") return kInEcx;
        if (reg == "edx" || reg == "dx" || reg == "dl" || reg == "dh") return kInEdx;
        return 0;   // (the others are kept as they are)
    };
    // `parm caller [eax] [edx ecx] value [eax] modify exact [..]`: the brackets directly after `parm` and its words
    const std::string start = std::format("#pragma aux {} ", name);
    for (std::size_t at = header.find(start); at != std::string_view::npos; at = header.find(start, at + 1)) {
        const std::string_view line = header.substr(at, header.find('\n', at) - at);
        std::size_t i = line.find(" parm");
        if ((at > 0 && header[at - 1] != '\n') || i == std::string_view::npos || (i + 5 < line.size() && word(line[i + 5]))) continue;
        std::uint32_t held = 0;
        for (i += 5; i < line.size();) {
            if (line[i] == '[') {
                const std::size_t end = std::min(line.find(']', i), line.size());
                for (const std::string_view reg : text::split(line.substr(i + 1, end - i - 1), ' ')) held |= kind(reg);
                i = end + 1;
            } else if (word(line[i])) {
                std::size_t end = i;
                while (end < line.size() && word(line[end])) ++end;
                const std::string_view said = line.substr(i, end - i);
                if (said != "caller" && said != "routine" && said != "reverse" && said != "nomemory") break;
                i = end;
            } else ++i;
        }
        return held;
    }
    // __fastcall: the first two arguments of 32 bits or fewer
    const std::size_t open = declaration.find('('), close = declaration.rfind(')');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open || declaration.substr(0, open).find("__fastcall") == std::string_view::npos) return 0;
    std::uint32_t held = 0;
    for (std::string_view one : text::split(declaration.substr(open + 1, close - open - 1), ',')) {
        one = text::trim(one);
        if (one.empty() || one == "void" || one == "...") continue;
        if (const Result r = result_of(std::format("{}(", one)); r == Result::Pair || r == Result::Float) continue;
        if (held != 0) return held | kInEdx;
        held = kInEcx;
    }
    return held;
}

Win32Lane::Result Win32Lane::result_of(std::string_view declaration) {
    const std::size_t open = declaration.find('(');
    if (open == std::string_view::npos) return Result::Word;
    std::string_view head = declaration.substr(0, open);
    if (head.find('*') != std::string_view::npos) return Result::Word;   // a pointer (or a pointer to a function) is 32 bits
    std::vector<std::string_view> words;
    for (std::string_view w : text::split(head, ' ')) {
        if (!w.empty()) words.push_back(w);
    }
    if (!words.empty()) words.pop_back();   // the function's name
    int longs = 0;
    for (std::string_view w : words) {
        if (w == "long") ++longs;
        else if (w == "double" || w == "float" || w == "float4" || w == "float8" || w == "float10") return Result::Float;
        else if (w == "int8" || w == "uint8" || w == "undefined8" || w == "unkint8" || w == "unkuint8" || w == "unkbyte8" || w == "__int64" ||
                 w == "int64_t" || w == "uint64_t" || w == "longlong" || w == "ulonglong")
            return Result::Pair;
    }
    return longs >= 2 ? Result::Pair : Result::Word;   // "long long", "unsigned long long" ("long double" was Float above)
}

}  // namespace cb::verify::lanes

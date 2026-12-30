#include "recompile/discover.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>

#include "core/bytes_read.hpp"
#include "core/cli.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"

namespace cb::recompile::discover {
namespace {

constexpr std::uint32_t kWord = 4;
constexpr std::uint32_t kExecutable = 0x20000000;   // section characteristics: contains code
constexpr std::uint32_t kBlr = 0x4E800020, kBctr = 0x4E800420;
constexpr std::uint32_t kMaxRunWithoutRecord = 0x4000;   // how far to read a function that has no .pdata record

// What a function's first instruction plausibly is.
constexpr auto kPrologue = std::to_array<std::string_view>({"mflr", "stwu", "stw", "std", "mr", "li", "lis", "or", "addi", "stmw", "b", "clrlwi", "rlwinm",
                                                            "cmpwi", "cmplwi", "lwz", "add"});

// the extended opcodes (opcode 19) that end a run: bclr, bcctr, rfid
constexpr auto kRunEnders = std::to_array<std::uint32_t>({16, 528, 18});

// Whether an address lies strictly inside a function of known size (not at its start).
bool inside_known(const Functions& known, std::uint32_t address) {
    auto next = known.upper_bound(address);   // the first start after `address`
    if (next == known.begin()) return false;
    const auto& [start, size] = *std::prev(next);
    return start < address && address - start < size;
}

// Whether `address` is a candidate worth the disassembler: aligned, in the code, and not already a function or in one.
bool unclaimed(const Image& image, const Functions& known, std::uint32_t address) {
    return !(address & (kWord - 1)) && address >= image.code_begin && address < image.code_end && !known.contains(address) && !inside_known(known, address);
}

bool is_data_section(const Image::Section& s) { return !(s.characteristics & kExecutable) && s.name != ".text"; }

}  // namespace

bool plausible_start(Disassembler& dis, const Image& image, std::uint32_t address) {
    if (address < image.code_begin) return false;
    const std::size_t offset = address - image.code_begin;
    const std::vector<disassemble::Row> rows = dis.listing(image.code, image.code_begin, offset, 1);
    if (rows.empty() || rows.front().mnemonic == ".long") return false;
    if (std::ranges::find(kPrologue, rows.front().mnemonic) != kPrologue.end()) return true;
    if (offset >= kWord) {
        // the word before ends a function: blr, bctr, padding, or a plain branch
        const std::uint32_t before = endian::be32(image.code, offset - kWord);
        return before == 0 || before == kBlr || before == kBctr || (before >> 26 == 18 && !(before & 3));
    }
    return false;
}

std::vector<std::uint32_t> from_pointers(const Image& image, Disassembler& dis, const Functions& known) {
    std::set<std::uint32_t> found;
    for (const Image::Section& section : image.sections) {
        if (!is_data_section(section)) continue;
        for (std::size_t o = 0; o + kWord <= section.bytes.size(); o += kWord) {
            const std::uint32_t address = endian::be32(section.bytes, o);
            if (unclaimed(image, known, address) && plausible_start(dis, image, address)) found.insert(address);
        }
    }
    return {found.begin(), found.end()};
}

std::vector<std::uint32_t> from_constants(const Image& image, Disassembler& dis, const Functions& known) {
    std::array<std::optional<std::uint32_t>, 32> high;   // register -> the value its last lis gave it
    std::set<std::uint32_t> found;
    for (std::size_t o = 0; o + kWord <= image.code.size(); o += kWord) {
        const std::uint32_t w = endian::be32(image.code, o);
        const std::uint32_t op = w >> 26, rd = (w >> 21) & 31, ra = (w >> 16) & 31, imm = w & 0xFFFF;
        std::uint32_t address;
        if (op == 15 && ra == 0) {   // lis rD, imm
            high[rd] = imm << 16;
            continue;
        }
        if (op == 14 && high[ra]) {   // addi rD, rA, simm
            address = *high[ra] + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(imm)));
        } else if (op == 24 && high[rd]) {   // ori rA, rS, uimm (rS is bits 21-25)
            address = *high[rd] | imm;
        } else {
            continue;
        }
        if (unclaimed(image, known, address) && !found.contains(address) && plausible_start(dis, image, address)) found.insert(address);
    }
    return {found.begin(), found.end()};
}

Discovery discover(const Image& image, Disassembler& dis, const Options& options) {
    Discovery out;
    Functions& funcs = out.functions;
    Sources& sources = out.sources;
    for (const std::uint32_t a : options.seeds) {
        if (funcs.emplace(a, 0).second) ++sources.seed;
    }
    for (const auto& [start, size] : image.extents) funcs[start] = size;
    sources.pdata = image.extents.size();
    if (image.entry != 0 && !funcs.contains(image.entry)) {
        funcs[image.entry] = 0;
        sources.entry = 1;
    }
    auto sized = [&funcs] {
        Functions known;
        for (const auto& [start, size] : funcs) {
            if (size != 0) known.emplace(start, size);
        }
        return known;
    };
    if (options.pointer_scan) {
        for (const std::uint32_t a : from_pointers(image, dis, sized())) {
            if (funcs.emplace(a, 0).second) ++sources.pointers;
        }
        for (const std::uint32_t a : from_constants(image, dis, sized())) {
            if (funcs.emplace(a, 0).second) ++sources.constants;
        }
    }

    // follow every bl from every function to a fixed point (raw opcode bits: a bl is opcode 18 with LK)
    const std::uint32_t lo = image.code_begin, hi = image.code_end;
    std::vector<std::uint32_t> work;
    std::set<std::uint32_t> seen;
    for (const auto& entry : funcs) {
        work.push_back(entry.first);
        seen.insert(entry.first);
    }
    while (!work.empty()) {
        const std::uint32_t start = work.back();
        work.pop_back();
        if (start < lo || start >= hi) continue;
        const std::uint32_t size = funcs[start];
        const std::uint64_t end = size ? std::min<std::uint64_t>(std::uint64_t{start} + size, hi) : std::min<std::uint64_t>(hi, std::uint64_t{start} + kMaxRunWithoutRecord);
        for (std::uint64_t at = start; at + kWord <= end && at - lo + kWord <= image.code.size(); at += kWord) {
            const std::uint32_t w = endian::be32(image.code, static_cast<std::size_t>(at - lo));
            const std::uint32_t op = w >> 26;
            if (op == 18) {
                std::int64_t displacement = w & 0x03FFFFFC;
                if (displacement & 0x02000000) displacement -= 0x04000000;
                if (w & 2) continue;   // absolute: not followed
                const std::int64_t target = static_cast<std::int64_t>(at) + displacement;
                if (w & 1) {
                    if (target >= lo && target < hi && !seen.contains(static_cast<std::uint32_t>(target)) && !image.imports.contains(static_cast<std::uint32_t>(target))) {
                        const std::uint32_t t = static_cast<std::uint32_t>(target);
                        seen.insert(t);
                        funcs.emplace(t, 0);
                        work.push_back(t);
                        ++sources.calls;
                    }
                } else if (!size) {
                    break;   // a plain branch ends a run with no record
                }
            } else if (!size && op == 19 && std::ranges::find(kRunEnders, (w >> 1) & 0x3FF) != kRunEnders.end()) {
                break;
            }
        }
    }
    return out;
}

// ---- the recompiler's function list ----------------------------------------------------------------------------------------

namespace {

// The fields of an instruction word the analysis reads.
constexpr std::uint32_t op_of(std::uint32_t w) { return (w >> 26) & 0x3F; }
constexpr std::uint32_t xop_of(std::uint32_t w) { return (w >> 1) & 0x3FF; }
constexpr bool links_of(std::uint32_t w) { return (w & 1) != 0; }
constexpr std::int64_t bd_of(std::uint32_t w) { return static_cast<std::int32_t>(((w & 0xFFFC) ^ 0x8000) - 0x8000); }          // bc
constexpr std::int64_t li_of(std::uint32_t w) { return static_cast<std::int32_t>(((w & 0x3FFFFFC) ^ 0x2000000) - 0x2000000); }   // b
constexpr std::uint32_t bo_of(std::uint32_t w) { return (w >> 21) & 0x1F; }
constexpr std::uint32_t kOpBc = 0x10, kOpB = 0x12, kOpCtr = 0x13;
constexpr std::uint32_t kMflrR12 = 0x7D8802A6;
constexpr std::uint32_t kNone = 0xFFFFFFFFu;   // (a block's projected size: none)

// One block of a function being sized, by offsets from the function's start.
struct Block {
    std::uint32_t base = 0;
    std::uint32_t size = 0;
    std::uint32_t projected = kNone;   // the size it can reach before it falls into the next block
};

// The block holding the offset (a fresh block, of size 0, holds its start alone); kNone when none does.
std::uint32_t block_holding(const std::vector<Block>& blocks, std::int64_t offset) {
    if (offset < 0) return kNone;
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        const Block& b = blocks[i];
        if (b.size != 0 ? (offset >= b.base && offset < std::int64_t{b.base} + b.size) : offset == b.base) return static_cast<std::uint32_t>(i);
    }
    return kNone;
}

std::string helper_name(std::string_view stem, std::uint32_t registers, const std::string& suffix) { return std::format("{}{}{}", stem, registers, suffix); }
std::string sub_name(std::uint32_t address, const std::string& suffix) { return std::format("sub_{:X}{}", address, suffix); }

// The functions known so far by range, [begin, end), sorted.
using Ranges = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
Ranges ranges_of(const std::vector<ListedFunction>& functions) {
    Ranges out;
    out.reserve(functions.size());
    for (const ListedFunction& f : functions) out.emplace_back(f.base, std::uint64_t{f.base} + f.size);
    std::sort(out.begin(), out.end());
    return out;
}
// The last range that starts at or before `address`, or nullptr.
const std::pair<std::uint64_t, std::uint64_t>* last_starting_by(const Ranges& ranges, std::uint64_t address) {
    const auto it = std::upper_bound(ranges.begin(), ranges.end(), std::make_pair(address, ~std::uint64_t{0}));
    return it == ranges.begin() ? nullptr : &*std::prev(it);
}

// The .pdata entries, {begin, packed data}, as the section holds them.
std::vector<std::pair<std::uint32_t, std::uint32_t>> pdata_entries(const Memory& image) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
    const Memory::Section* pdata = image.section(".pdata");
    if (pdata == nullptr) return out;
    for (std::uint32_t i = 0; i < pdata->size / 8; ++i) {
        out.emplace_back(image.word(std::uint64_t{pdata->va} + 8 * i), image.word(std::uint64_t{pdata->va} + 8 * i + 4));
    }
    return out;
}
constexpr std::uint32_t length_of(std::uint32_t packed) { return ((packed >> 8) & 0x3FFFFF) * 4; }
constexpr bool has_handler(std::uint32_t packed) { return (packed >> 31) != 0; }

// The filters a .pdata function's __C_specific_handler scope table names: the handler data word before the function points at a
// count, then {Begin, End, Filter, JumpTarget} records.
template <typename Each>
void scope_filters(const Memory& image, std::uint32_t begin, Each each) {
    if (!image.holds(std::uint64_t{begin} - 4, 4)) return;
    const std::uint32_t scopes = image.word(std::uint64_t{begin} - 4);
    if (!image.holds(scopes, 4)) return;
    const std::uint32_t records = image.word(scopes);
    if (records > 256) return;
    for (std::uint32_t r = 0; r < records; ++r) {
        const std::uint64_t at = std::uint64_t{scopes} + 4 + std::uint64_t{r} * 16 + 8;
        if (image.holds(at, 4)) each(image.word(at));
    }
}

}  // namespace

std::uint32_t analyze_size(const Memory& image, std::uint32_t base, std::uint32_t limit, const Decodes& decodes) {
    if (image.word(std::uint64_t{base} + 4) == 0x48000004) return 8;   // a shifted pointer's tail call
    std::vector<Block> blocks(1);
    std::vector<std::uint32_t> stack{0};
    const std::uint32_t words = limit / 4;
    // the next word read is the one after the end of the block on top of the stack
    const auto resume = [&](std::uint32_t& index) {
        if (!stack.empty()) index = (blocks[stack.back()].base + blocks[stack.back()].size) / 4 - 1;   // (the loop adds one)
    };
    for (std::uint32_t index = 0; index <= words; ++index) {
        if (stack.empty()) break;
        const std::uint64_t addr = std::uint64_t{base} + std::uint64_t{index} * 4;
        const std::uint32_t top = stack.back();
        const std::uint32_t w = image.word(addr);
        const std::uint32_t op = op_of(w);
        if (blocks[top].projected != kNone && blocks[top].size >= blocks[top].projected) {   // it falls into the next block
            stack.pop_back();
            resume(index);
            continue;
        }
        blocks[top].size += 4;
        if (op == kOpBc) {
            if (links_of(w)) continue;   // a conditional call
            blocks[top].projected = kNone;
            stack.pop_back();
            const std::int64_t dest = static_cast<std::int64_t>(addr) + bd_of(w);
            const std::int64_t false_at = static_cast<std::int64_t>(addr - base) + 4;
            const std::int64_t true_at = dest - std::int64_t{base};
            if (block_holding(blocks, false_at) == kNone) {
                // the false path runs up to the branch's target; a branch to the next instruction (`bne cr6,$+4`) gives no such bound
                blocks.push_back({static_cast<std::uint32_t>(false_at), 0, true_at == false_at ? kNone : static_cast<std::uint32_t>(true_at - false_at)});
                stack.push_back(static_cast<std::uint32_t>(blocks.size() - 1));
            }
            // a conditional branch out of the region is a conditional tail call: no block for it
            const bool outside = dest < std::int64_t{base} || dest >= std::int64_t{base} + limit;
            if (!outside && block_holding(blocks, true_at) == kNone) {
                blocks.push_back({static_cast<std::uint32_t>(true_at), 0, kNone});
                stack.push_back(static_cast<std::uint32_t>(blocks.size() - 1));
            }
            resume(index);
        } else if (op == kOpB || w == 0 || (op == kOpCtr && (xop_of(w) == 16 || xop_of(w) == 528))) {   // b, blr, bctr, padding
            if (links_of(w)) continue;
            stack.pop_back();
            if (op == kOpB) {
                const std::int64_t dest = static_cast<std::int64_t>(addr) + li_of(w);
                if (dest < std::int64_t{base}) {   // a tail call backwards
                    resume(index);
                    continue;
                }
                const std::int64_t at = dest - std::int64_t{base};
                if (block_holding(blocks, at) == kNone) {
                    // the projection carries over to a block that continues this one
                    const Block cur = blocks[top];
                    const bool continuous = at == std::int64_t{cur.base} + cur.size;
                    const std::uint32_t projected = cur.projected != kNone && continuous ? cur.projected - cur.size : kNone;
                    blocks.push_back({static_cast<std::uint32_t>(at), 0, projected});
                    stack.push_back(static_cast<std::uint32_t>(blocks.size() - 1));
                    resume(index);
                    continue;
                }
            } else if (op == kOpCtr && (bo_of(w) & 0x14) != 0x14) {
                // a conditional blr/bctr (bdzlr, beqlr): the function goes on after it
                const std::int64_t next = static_cast<std::int64_t>(addr - base) + 4;
                if (block_holding(blocks, next) == kNone) {
                    blocks.push_back({static_cast<std::uint32_t>(next), 0, kNone});
                    stack.push_back(static_cast<std::uint32_t>(blocks.size() - 1));
                    resume(index);
                    continue;
                }
            }
            resume(index);
        } else if (!decodes(w)) {
            stack.pop_back();
            resume(index);
        }
    }
    // the blocks that run on from the start without a hole
    if (blocks.size() > 1) {
        std::sort(blocks.begin(), blocks.end(), [](const Block& a, const Block& b) { return a.base < b.base; });
        for (std::size_t i = 0; i + 1 < blocks.size(); ++i) {
            if (std::uint64_t{blocks[i].base} + blocks[i].size < blocks[i + 1].base) {
                blocks.erase(blocks.begin() + static_cast<std::ptrdiff_t>(i + 1), blocks.end());
                break;
            }
        }
    }
    std::uint32_t size = 0;
    for (const Block& b : blocks) size = std::max(size, b.base + b.size);
    return size;
}

FunctionList function_list(const Memory& image, Symbols symbols, const ListOptions& options) {
    FunctionList out;
    out.symbols = std::move(symbols);
    std::vector<ListedFunction>& functions = out.functions;
    Symbols& names = out.symbols;
    const auto add = [&](std::uint32_t base, std::uint32_t size, std::string name) {
        functions.push_back({base, size});
        names.add(base, size, std::move(name));
    };

    // the save/restore helpers: an entry for each register count
    const Helpers& h = options.helpers;
    const std::string& suffix = options.symbol_suffix;
    for (std::uint32_t i = 14; i < 128; ++i) {
        if (i < 32) {
            if (h.restgprlr_14) add(h.restgprlr_14 + (i - 14) * 4, (32 - i) * 4 + 12, helper_name("__restgprlr_", i, suffix));
            if (h.savegprlr_14) add(h.savegprlr_14 + (i - 14) * 4, (32 - i) * 4 + 8, helper_name("__savegprlr_", i, suffix));
            if (h.restfpr_14) add(h.restfpr_14 + (i - 14) * 4, (32 - i) * 4 + 4, helper_name("__restfpr_", i, suffix));
            if (h.savefpr_14) add(h.savefpr_14 + (i - 14) * 4, (32 - i) * 4 + 4, helper_name("__savefpr_", i, suffix));
            if (h.restvmx_14) add(h.restvmx_14 + (i - 14) * 8, (32 - i) * 8 + 4, helper_name("__restvmx_", i, suffix));
            if (h.savevmx_14) add(h.savevmx_14 + (i - 14) * 8, (32 - i) * 8 + 4, helper_name("__savevmx_", i, suffix));
        }
        if (i >= 64) {
            if (h.restvmx_64) add(h.restvmx_64 + (i - 64) * 8, (128 - i) * 8 + 4, helper_name("__restvmx_", i, suffix));
            if (h.savevmx_64) add(h.savevmx_64 + (i - 64) * 8, (128 - i) * 8 + 4, helper_name("__savevmx_", i, suffix));
        }
    }

    // the configuration's functions, then the .pdata functions not named yet
    const std::string& fsuffix = options.function_suffix;
    for (const auto& [address, size] : options.functions) add(address, size, sub_name(address, fsuffix));
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> pdata = pdata_entries(image);
    for (const auto& [begin, packed] : pdata) {
        if (begin == 0) continue;   // (the padding after the table's last entry)
        if (!names.contains(begin)) add(begin, length_of(packed), sub_name(begin, fsuffix));
    }

    // second entries into known functions, each running to that function's end: the SEH filter funclets inside one (only the
    // exception dispatcher enters them), and the code addresses only data points at
    {
        const Ranges ranges = ranges_of(functions);
        std::size_t funclets = 0;
        for (const auto& [begin, packed] : pdata) {
            if (!has_handler(packed)) continue;
            scope_filters(image, begin, [&](std::uint32_t filter) {
                if (filter <= 1 || !image.holds(filter, 4) || names.contains(filter)) return;
                const auto* r = last_starting_by(ranges, filter);
                if (r == nullptr || !(filter > r->first && filter < r->second)) return;   // not inside a known function: the gaps find it
                add(filter, static_cast<std::uint32_t>(r->second - filter), sub_name(filter, fsuffix));
                ++funclets;
            });
        }
        out.log.push_back(std::format("analysis: {} filter funclets given their own entry", funclets));

        std::size_t pointers = 0;
        for (const Memory::Section& section : image.sections) {
            if (section.code) continue;
            for (std::uint32_t offset = 0; offset + 4 <= section.size; offset += 4) {
                const std::uint32_t target = image.word(std::uint64_t{section.va} + offset);
                if ((target & 3) != 0 || names.contains(target) || options.case_labels.contains(target)) continue;
                const bool in_code = std::ranges::any_of(image.sections, [&](const Memory::Section& c) {
                    return c.code && target > c.va && std::uint64_t{target} < std::uint64_t{c.va} + c.size;
                });
                if (!in_code || !image.holds(std::uint64_t{target} - 4, 4)) continue;
                const std::uint32_t before = image.word(std::uint64_t{target} - 4);
                if (!(before == kBlr || before == 0 || (op_of(before) == kOpB && !links_of(before)))) continue;
                const auto* r = last_starting_by(ranges, target);
                if (r == nullptr || !(target > r->first && target < r->second)) continue;
                add(target, static_cast<std::uint32_t>(r->second - target), sub_name(target, fsuffix));
                ++pointers;
            }
        }
        out.log.push_back(std::format("analysis: {} code addresses in data given their own entry", pointers));
    }

    // the call targets and the gaps between the functions; what they find is cut at the next function known before them
    const Ranges known = ranges_of(functions);
    const auto clamp_to_next = [&](std::uint32_t base, std::uint32_t size) {
        const auto it = std::upper_bound(known.begin(), known.end(), std::make_pair(std::uint64_t{base}, ~std::uint64_t{0}));
        return it != known.end() && std::uint64_t{base} + size > it->first ? static_cast<std::uint32_t>(it->first - base) : size;
    };
    const auto containing = [&](std::uint64_t address) -> std::uint64_t {
        auto it = std::upper_bound(known.begin(), known.end(), std::make_pair(address, ~std::uint64_t{0}));
        while (it != known.begin()) {
            --it;
            if (address > it->first && address < it->second) return it->second;
            if (it->second <= address && it->first + 0x100000 < address) break;   // nothing this far back can contain it
        }
        return 0;
    };
    for (const Memory::Section& section : image.sections) {
        if (!section.code) continue;
        const std::uint64_t begin = section.va, end = std::uint64_t{section.va} + section.size;
        for (std::uint64_t at = begin; at < end; at += 4) {
            const std::uint32_t w = image.word(at);
            if (op_of(w) != kOpB || !links_of(w)) continue;
            const std::int64_t target = static_cast<std::int64_t>(at) + li_of(w);
            if (target < static_cast<std::int64_t>(begin) || target >= static_cast<std::int64_t>(end)) continue;
            const std::uint32_t a = static_cast<std::uint32_t>(target);
            if (names.contains(a)) continue;
            if (const std::uint64_t to = containing(a)) {
                add(a, static_cast<std::uint32_t>(to - a), sub_name(a, fsuffix));
            } else {
                add(a, clamp_to_next(a, analyze_size(image, a, static_cast<std::uint32_t>(end - a), options.decodes)), sub_name(a, fsuffix));
            }
        }
        for (std::uint64_t at = begin; at < end;) {
            const std::uint32_t w = image.word(at);
            if (const auto invalid = options.invalid_words.find(w); invalid != options.invalid_words.end()) {
                at += invalid->second;
                continue;
            }
            if (const Symbols::Symbol* s = names.find(static_cast<std::uint32_t>(at))) {
                at += s->size;
            } else if (w == 0) {   // padding between functions
                at += 4;
            } else {
                const std::uint32_t a = static_cast<std::uint32_t>(at);
                std::uint32_t size = clamp_to_next(a, analyze_size(image, a, static_cast<std::uint32_t>(end - at), options.decodes));
                if (size == 0) size = 4;   // (an analysis that finds nothing still covers its word)
                add(a, size, sub_name(a, fsuffix));
                at += size;
            }
        }
    }
    // a branch out of a function is a tail call, or a catch block going back into the function it belongs to: where it lands inside
    // another function, that function gets an entry there, running to its end. The new pieces have branches of their own.
    {
        const Ranges all = ranges_of(functions);
        for (std::size_t i = 0; i < functions.size(); ++i) {   // (grows as entries are added)
            const ListedFunction fn = functions[i];
            if (!image.holds(fn.base, fn.size)) continue;
            for (std::uint32_t offset = 0; offset + 4 <= fn.size; offset += 4) {
                const std::uint32_t w = image.word(std::uint64_t{fn.base} + offset);
                const std::uint32_t op = op_of(w);
                if ((op != kOpB && op != kOpBc) || (w & 3) != 0) continue;   // (a call, or an absolute branch)
                const std::int64_t target = std::int64_t{fn.base} + offset + (op == kOpB ? li_of(w) : bd_of(w));
                if (target >= fn.base && target < std::int64_t{fn.base} + fn.size) continue;
                if (target < image.base || !image.holds(static_cast<std::uint64_t>(target), 4)) continue;
                const std::uint32_t a = static_cast<std::uint32_t>(target);
                if (names.contains(a)) continue;
                const auto* r = last_starting_by(all, a);
                if (r == nullptr || !(a > r->first && a < r->second)) continue;
                add(a, static_cast<std::uint32_t>(r->second - a), sub_name(a, fsuffix));
            }
        }
    }
    std::stable_sort(functions.begin(), functions.end(), [](const ListedFunction& a, const ListedFunction& b) { return a.base < b.base; });
    out.log.push_back(std::format("analysis: {} functions", functions.size()));
    if (options.non_volatile_as_local) out.non_volatile_in_context = non_volatile_in_context(image, functions, out.symbols, out.log);
    return out;
}

std::set<std::uint32_t> non_volatile_in_context(const Memory& image, const std::vector<ListedFunction>& functions, const Symbols& symbols,
                                                std::vector<std::string>& log) {
    std::set<std::uint32_t> kept;
    std::set<std::uint32_t> funclets;
    std::size_t parents = 0;
    for (const auto& [begin, packed] : pdata_entries(image)) {
        if (!has_handler(packed)) continue;
        kept.insert(begin);
        ++parents;
        scope_filters(image, begin, [&](std::uint32_t filter) {
            if (filter > 1 && image.holds(filter, 4)) funclets.insert(filter);
        });
    }
    const std::size_t from_tables = funclets.size();
    // the funclets no table names (a parent's normal path calls its __finally body directly, the table pointing at a stub that
    // branches into it): a function that builds its parent's frame from r12 (`addi rX,r12,d`) before it writes r12 (`mflr r12`)
    for (const ListedFunction& fn : functions) {
        if (!image.holds(fn.base, fn.size)) continue;
        for (std::uint32_t offset = 0; offset < fn.size && offset < 12 * 4; offset += 4) {
            const std::uint32_t w = image.word(std::uint64_t{fn.base} + offset);
            if (w == kMflrR12) break;
            if (op_of(w) == 14 && ((w >> 16) & 31) == 12) {
                funclets.insert(fn.base);
                break;
            }
        }
    }
    kept.insert(funclets.begin(), funclets.end());
    std::size_t callers = 0;
    for (const ListedFunction& fn : functions) {
        if (!image.holds(fn.base, fn.size)) continue;
        for (std::uint32_t offset = 0; offset < fn.size; offset += 4) {
            const std::uint32_t w = image.word(std::uint64_t{fn.base} + offset);
            if (op_of(w) == kOpB && links_of(w) && funclets.contains(static_cast<std::uint32_t>(std::int64_t{fn.base} + offset + li_of(w)))) {
                if (kept.insert(fn.base).second) ++callers;
                break;
            }
        }
    }
    for (const auto& [address, symbol] : symbols) {
        if (symbol.name.starts_with("__save") || symbol.name.starts_with("__rest")) kept.insert(address);
    }
    log.push_back(std::format("Non-volatile registers stay in the context in {} functions ({} SEH parents, {} funclets ({} from scope tables), {} other "
                              "callers of funclets, the save/restore helpers)",
                              kept.size(), parents, funclets.size(), from_tables, callers));
    return kept;
}

int main(const ImageReader& read_image, const VectorDecoder& vector, std::span<const std::string> args) {
    const cli::Command command{
        "discover",
        "every function of an Xbox 360 image, for the recompiler",
        {cli::Positional{"image", "a PowerPC image or an .xex"}, cli::Option{"--list", "", "list every function with its size"}},
        [&](const cli::Args& a) -> int {
            const Image image = read_image(fs::from_text(a.required("image")));
            Disassembler dis(vector);
            const Discovery found = discover(image, dis);
            const Sources& s = found.sources;
            cb::out("{} functions: pdata {}, entry {}, calls {}, pointers {}, constants {}, seed {}\n", found.functions.size(), s.pdata, s.entry, s.calls,
                    s.pointers, s.constants, s.seed);
            if (a.flag("--list")) {
                for (const auto& [address, size] : found.functions) cb::out("  {:08X}  {}\n", address, size);
            }
            return 0;
        },
        {}, {}, {}};
    const cli::Cli program("codebreaker", {command});
    std::vector<std::string> line = {"discover"};
    line.insert(line.end(), args.begin(), args.end());
    return program.run(line);
}

}  // namespace cb::recompile::discover

// build/module_pack.cpp -- the functions rebuilt from C go back into the places of a segment that holds assembly.

#include <algorithm>
#include <format>
#include <functional>
#include <map>
#include <set>
#include <string>

#include "build/module_internal.hpp"
#include "toolchain/msc6.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/parallel.hpp"

namespace cb::build::module::internal {

Packed pack_holes(const std::vector<HoleSpec>& holes, const OrderedMap<std::string, std::uint32_t>& size,
                  const std::set<std::string>& near, const std::set<std::string>& aside, std::optional<std::uint32_t> limit, bool word_aligned, bool joined,
                  const std::set<std::string>& pinned) {
    Packed out;
    // (one whose place is a number in the segment's data: at that place itself, or a jump to it there)
    const auto pin = [&](const HoleSpec& h, Bin& bin) {
        if (!h.name || !pinned.contains(*h.name) || !size.contains(*h.name) || aside.contains(*h.name)) return false;
        if (!(word_aligned && (h.lo & 1) != 0) && size.at(*h.name) <= h.hi - h.lo) {
            bin.objects.emplace_back(0u, *h.name);
            bin.used += size.at(*h.name);
            return true;
        }
        if (h.hi - h.lo >= kJumpBytes) {
            bin.objects.emplace_back(0u, kJumpMark + *h.name);
            bin.used += kJumpBytes;
        }
        return false;
    };
    std::vector<std::string> rest;
    if (joined) {
        // (holes side by side are one room: only the assembly around them has to stay where it was)
        for (const HoleSpec& h : holes) {
            const bool with_last = !out.bins.empty() && out.bins.back().hi == h.lo && !(limit && h.lo == *limit) && !(h.name && pinned.contains(*h.name));
            if (with_last) out.bins.back().hi = h.hi;
            else out.bins.push_back(Bin{.lo = h.lo, .hi = h.hi, .objects = {}, .used = h.lo});
            if (pin(h, out.bins.back())) continue;
            if (h.name && size.contains(*h.name) && !aside.contains(*h.name) && std::find(rest.begin(), rest.end(), *h.name) == rest.end())
                rest.push_back(*h.name);
        }
    }
    // (what has no hole of its own looks for room as well: the segment's own data its C reads. Left out where functions keep their places, SETUPX's
    // "Class" read as other bytes, and Setup said it had no class key)
    for (const auto& [name, bytes] : size) {
        if (!aside.contains(name) && std::none_of(holes.begin(), holes.end(), [&](const HoleSpec& h) { return h.name && *h.name == name; })) rest.push_back(name);
    }
    for (const HoleSpec& h : joined ? std::vector<HoleSpec>() : holes) {
        Bin bin;
        bin.lo = h.lo;
        bin.hi = h.hi;
        bin.used = h.lo;
        if (h.name && size.contains(*h.name) && !aside.contains(*h.name)) {
            const bool there = pin(h, bin);
            const std::uint32_t pad = word_aligned ? bin.used & 1 : 0;   // (OpenWatcom aligns its code to a word, unless it is compiled for size: -os)
            if (there) {
                // (at its own place already)
            } else if (bin.used == bin.lo && pad + size.at(*h.name) <= h.hi - h.lo) {
                bin.objects.emplace_back(pad, *h.name);
                bin.used += pad + size.at(*h.name);
            } else {
                rest.push_back(*h.name);
            }
        }
        out.bins.push_back(std::move(bin));
    }
    std::map<std::string, std::uint32_t> own;   // {name: lo of its hole} (the last hole of a name wins)
    for (const HoleSpec& h : holes) {
        if (h.name) own[*h.name] = h.lo;
    }
    std::stable_sort(rest.begin(), rest.end(), [&](const std::string& a, const std::string& b) {
        const bool far_a = !near.contains(a), far_b = !near.contains(b);   // (near ones first)
        if (far_a != far_b) return far_a < far_b;
        return size.at(a) > size.at(b);
    });
    for (const std::string& name : rest) {
        bool placed = false;
        for (Bin& bin : out.bins) {
            const auto it = own.find(name);
            if (limit && (it == own.end() ? 0u : it->second) < *limit && bin.hi > *limit) continue;
            const std::uint32_t pad = word_aligned ? bin.used & 1 : 0;
            if (bin.used + pad + size.at(name) <= bin.hi) {
                bin.objects.emplace_back(pad, name);
                bin.used += pad + size.at(name);
                placed = true;
                break;
            }
        }
        if (!placed) (near.contains(name) ? out.no_room_near : out.no_room_far).push_back(name);
    }
    return out;
}

void note_assembled(Built& b, const std::string& name, std::map<std::string, std::string>& stems, const std::string& stem) {
    stems[name] = stem;
    const auto origin = b.origins.find(name);
    if (origin != b.origins.end() && origin->second.language == decompile::origin::Language::Assembly) {
        std::vector<std::string> evidence(origin->second.evidence.begin(),
                                          origin->second.evidence.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(2, origin->second.evidence.size())));
        b.assembled.insert_or_assign(name, "written in assembly: " + text::join(evidence, "; "));
    } else {
        const std::string* why = b.rejected.find(name);
        if (why != nullptr) {
            b.refused.insert_or_assign(name, *why);
            b.assembled.insert_or_assign(name, "its C does not compile: " + *why);
        } else {
            // (C the build did not trust -- the gate, a check of its calls, a run of the whole module -- and the evidence it recorded: kept as
            // its instructions, and said why)
            std::string evidence;
            if (origin != b.origins.end()) {
                const std::vector<std::string>& all = origin->second.evidence;
                evidence = text::join(std::vector<std::string>(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(2, all.size()))), "; ");
            }
            b.assembled.insert_or_assign(name, "its C is not used: " + evidence);
        }
    }
    b.rejected.erase(name);
}

// Whether a frame of segment `seg` may leave out its filler: yes, unless CB_TIGHT_FRAME is off or names other segments.
static bool tight_frame(std::uint32_t seg) {
    const std::string v = env::text("CB_TIGHT_FRAME");
    if (env::is_off(v)) return false;
    if (v.empty() || v == "on") return true;
    const std::string list = "," + v + ",";
    return list.find("," + std::to_string(seg) + ",") != std::string::npos;
}

// Whether segment `seg`'s holes are one room where they stand side by side: yes, unless CB_JOIN_HOLES is off or names other segments (they are anyway when its
// functions would not fit). Each in a room of its own, a function one byte too long left its whole place as filler: 10,600 bytes of NETDI, 1,900 with this.
static bool join_holes(std::uint32_t seg) {
    const std::string v = env::text("CB_JOIN_HOLES");
    if (env::is_off(v)) return false;
    return v.empty() || v == "on" || ("," + v + ",").find("," + std::to_string(seg) + ",") != std::string::npos;
}

// The bytes of a frame that are an instruction followed as code, or written by a name.
static std::vector<bool> followed(const asm16::Function& f) {
    std::vector<bool> known(f.end() > f.start() ? f.end() - f.start() : 0, false);
    const auto mark = [&](std::uint32_t at, std::uint32_t n) {
        for (std::uint32_t k = 0; k < n; ++k) {
            if (at + k >= f.start() && at + k < f.end()) known[at + k - f.start()] = true;
        }
    };
    for (const auto& [at, i] : f.insns()) mark(at, static_cast<std::uint32_t>(i.bytes.size()));
    for (const auto& [at, d] : f.calls()) mark(at, d.size);
    for (const auto& [at, d] : f.symbolic()) mark(at, d.size);
    for (const std::uint32_t t : f.tables()) mark(t, 2);
    for (const auto& [at, h] : f.raw_hole_calls()) mark(at, 3);
    return known;
}

std::set<std::uint32_t> places_in_data(ByteView blob, const std::vector<bool>& known, std::uint32_t start, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& holes) {
    std::set<std::uint32_t> starts, out;
    std::vector<bool> code = known;
    for (const auto& [lo, hi] : holes) {
        if (lo >= 0x10) starts.insert(lo);   // (a small number is a count far sooner than a place)
        for (std::uint32_t at = std::max(lo, start); at < hi && at - start < code.size(); ++at) code[at - start] = true;
    }
    for (std::size_t k = 0; k + 1 < code.size() && start + k + 1 < blob.size(); ++k) {
        if (code[k] || code[k + 1]) continue;
        const std::uint32_t v = blob[start + k] | (static_cast<std::uint32_t>(blob[start + k + 1]) << 8);
        if (starts.contains(v)) out.insert(v);
    }
    return out;
}

// Whether the assembly of a frame holds no number for a place in its segment, so that a piece may move up into the room a
// function rebuilt from C leaves: every byte of it is an instruction followed as code (or a jump table's entry, written as
// its label), and every jump, call or CS read that leaves its piece is a near call or jump to a function the assembler writes by name. PAINT's
// segment 32, the C library's start-up, is bytes never followed: `mov dx, 0580h / int 21h` sets the divide-by-zero
// handler at CS:0580 by number, and a `jmp` there crosses pieces -- packed tight, PAINT hung before its window showed.
static bool moves_whole(const asm16::Function& f) {
    const std::vector<asm16::Hole>& holes = f.holes();
    const auto in_hole = [&](std::uint32_t at) {
        return std::any_of(holes.begin(), holes.end(), [&](const asm16::Hole& h) { return h.start <= at && at < h.end; });
    };
    const auto piece_of = [&](std::uint32_t at) {   // the hole before it, as the piece's mark
        std::uint32_t mark = 0;
        for (const asm16::Hole& h : holes) {
            if (h.end <= at) mark = h.end;
        }
        return mark;
    };
    std::set<std::uint32_t> starts;
    for (const asm16::PublicSymbol& p : f.publics()) starts.insert(p.offset);
    for (const asm16::Hole& h : holes) starts.insert(h.start);
    const std::vector<bool> known = followed(f);
    for (const auto& [at, i] : f.insns()) {
        if (i.target && piece_of(*i.target) != piece_of(at) &&
            !(starts.contains(*i.target) && !i.bytes.empty() && (i.bytes[0] == 0xE8 || i.bytes[0] == 0xE9)))
            return false;   // (a short jump keeps its bytes: GDI's DMBITBLT `jmp short` 0CE over DMENUMDFONTS' place)
    }
    for (const auto& [at, t] : f.cs_labels()) {
        if (piece_of(t) != piece_of(at)) return false;
    }
    // (SYSDETMG's sub_5_C3F2 reads its table at cs:[0B253h]: moved up without it, it took other code's bytes for far pointers)
    if (f.cs_registers()) return false;
    for (const auto& [at, t] : f.cs_numbers()) {
        if (t >= f.start() && t < f.end()) return false;
    }
    for (std::uint32_t at = f.start(); at < f.end(); ++at) {
        if (!known[at - f.start()] && !in_hole(at)) return false;
    }
    return true;
}

static std::vector<std::string> side_by_side(std::size_t count, const std::function<std::string(std::size_t)>& one) {
    std::vector<std::string> out(count);
    if (count == 0) return out;
    parallel::ThreadPool pool(std::min(count, static_cast<std::size_t>(std::max(1, parallel::workers()))));
    parallel::parallel_for(pool, count, [&](std::size_t i) { out[i] = one(i); });
    return out;
}

// The frame of a segment with assembly in it, in the order the linker is to lay it out: its pieces at the original's places, and in the
// places of the functions rebuilt from C (the frame's holes) those functions -- each in its own place when it fits there, and the ones
// that do not, packed into what room the holes have left (biggest first; a near call reaches anywhere in the segment), filler for the
// rest. A far one with no room goes to the segment beside (CODE<n>X), a near one after the frame.
std::optional<std::vector<std::string>> frame_pieces(Built& b, Piece& piece, std::uint32_t seg, std::map<std::string, std::string>& stems,
                                                     const stdfs::path& folder, const Assembler& assembler,
                                                     const PieceAssembler& assemble_piece, const ElsewhereFn& elsewhere, const ReadInPlaceFn& read_in_place) {
    const asm16::Function& f = *piece.f;
    const std::string data_symbol = std::format("_codebreaker_code_{}", seg);
    piece.f->unname_place(data_symbol);
    std::map<std::string, std::string> name_of;   // {symbol: name}
    for (const auto& [name, published] : b.publics) name_of[published.symbol] = name;
    const auto name_for = [&](const std::string& symbol) -> std::optional<std::string> {
        const auto it = name_of.find(symbol);
        return it == name_of.end() ? std::nullopt : std::optional<std::string>(it->second);
    };
    OrderedMap<std::string, std::uint32_t> size;
    std::map<std::string, std::string> cstem;
    for (const asm16::Hole& h : f.holes()) {
        const std::optional<std::string> name = name_for(h.symbol);
        if (!name) continue;
        const auto st = stems.find(*name);
        if (st == stems.end() || st->second.empty() || st->second.starts_with("asm/")) continue;
        try {
            const toolchain::msc6::Code code = toolchain::msc6::object_code(fs::read_file(folder / (st->second + ".obj")));
            size.insert_or_assign(*name, static_cast<std::uint32_t>(code.code.size()));
            cstem[*name] = st->second;
        } catch (const IoError&) {
            // (no object for it: it has no size, and no place in the frame)
        }
    }
    // (the places are numbers in the frame's assembly: what goes in a hole stays there, so what cannot leave the segment comes first)
    const bool moves = tight_frame(seg) && moves_whole(f);
    std::set<std::string> near = b.near_names;
    if (!moves) near.insert(b.bound_names.begin(), b.bound_names.end());
    // (the segment's own data its C reads is read by name: it goes in a hole as a near function does, or after the frame)
    const std::string data_name = std::format("code{:02d}", seg);
    // (not when every function that reads it is assembly, which reads the original's where it is: that SYSDETMG's segment 5, all of it assembly, came to more than
    // 64K by its copy)
    const auto readers = b.code_data_readers.find(seg);
    const bool read = readers != b.code_data_readers.end() && std::any_of(readers->second.begin(), readers->second.end(), [&](const std::string& n) { return size.contains(n); });
    // (the frame has those bytes at their places: SHELL had 7,734 of its segment 4's a second time)
    std::optional<CodeDataInPlace> in_place;
    std::map<std::string, std::string> readers_in_place;
    if (read && !moves) {
        in_place = code_data_in_place(fs::read_text(folder / "m.h"), seg);
        const auto kept = [&](const std::pair<std::uint32_t, std::uint32_t>& r) {
            return r.first >= f.start() && r.second <= f.end() &&
                   std::none_of(f.holes().begin(), f.holes().end(), [&](const asm16::Hole& h) { return h.start < r.second && r.first < h.end; });
        };
        if (in_place && !std::all_of(in_place->ranges.begin(), in_place->ranges.end(), kept)) in_place.reset();
        if (in_place) {
            if (const auto made = read_in_place(seg, *in_place)) readers_in_place = *made;
            else in_place.reset();
        }
        // (a place in the segment is a word in every instruction: another size is not the same code)
        for (const auto& [name, stem] : readers_in_place) {
            const std::uint32_t* bytes = size.find(name);
            if (bytes != nullptr && toolchain::msc6::object_code(fs::read_file(folder / (stem + ".obj"))).code.size() != *bytes) in_place.reset();
        }
    }
    // (its name is a label of the frame, tried first with the assembly before it. It was a constant added to `$` in an object of its own, which the
    // assembler gives the value 0 with no more than a warning: SETUPX's sub_6_37DC took its text at 6:0058, not 6:2969, and what else read such data was
    // refused as different from the original)
    if (in_place) {
        const auto& [first, first_end] = in_place->ranges.front();
        std::uint32_t from = f.start();
        for (const asm16::Hole& h : f.holes())
            if (h.end <= first) from = std::max(from, h.end);
        piece.f->name_place(first, data_symbol);
        if (!assemble_piece(std::format("asm/data{:02d}", seg), piece, from, first_end).empty()) {
            piece.f->unname_place(data_symbol);
            in_place.reset();
        }
    }
    if (in_place) {
        for (const auto& [name, stem] : readers_in_place)
            if (size.contains(name)) cstem[name] = stem;
    } else if (const auto data = b.code_data_size.find(seg); read && !moves && data != b.code_data_size.end() && data->second != 0) {
        size.insert_or_assign(data_name, data->second);
        cstem[data_name] = data_name;
        near.insert(data_name);
        b.code_data_placed.insert(seg);
    }
    std::optional<std::uint32_t> limit;
    if (const auto it = b.resident_limit.find(seg); it != b.resident_limit.end()) limit = static_cast<std::uint32_t>(it->second);

    std::vector<HoleSpec> holes;
    for (const asm16::Hole& h : f.holes()) holes.push_back({h.start, h.end, name_for(h.symbol)});
    // (SUWIN's table of the window procedures it puts before the controls' own, 1:0082, has their places as numbers: the box of its first page went to one
    // that had left its place)
    std::set<std::string> pinned;
    if (!moves) {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> rooms;
        for (const asm16::Hole& h : f.holes()) rooms.emplace_back(h.start, h.end);
        const std::set<std::uint32_t> places = places_in_data(f.blob(), followed(f), f.start(), rooms);
        for (const HoleSpec& h : holes) {
            if (h.name && size.contains(*h.name) && places.contains(h.lo)) pinned.insert(*h.name);
        }
        near.insert(pinned.begin(), pinned.end());
        // (each piece is a run of the assembler: as many at once as there are processors, here and below. The first that fails, in their order, is the one named)
        const std::vector<std::string> jumps(pinned.begin(), pinned.end());
        const std::vector<std::string> failed = side_by_side(jumps.size(), [&](std::size_t i) -> std::string {
            const std::string& name = jumps[i];
            const std::string stem = std::format("asm/jump{:02d}_{}", seg, name), symbol = b.publics.at(name).symbol;
            const Assembler::Result made = assembler.assemble(stem, std::format("CODE{0} segment byte public 'MCODE'\n        extrn {1}:near\n        jmp  near ptr {1}\nCODE{0} ends\nend\n", seg, symbol), {"-q"});
            if (made.code != 0 || toolchain::msc6::object_code(fs::read_file(folder / (stem + ".obj"))).code.size() != kJumpBytes)
                return std::format("{}: {}", stem, made.message);
            return "";
        });
        for (std::size_t i = 0; i < jumps.size(); ++i) {
            if (!failed[i].empty()) {
                b.frame_why = failed[i];
                return std::nullopt;
            }
            cstem[kJumpMark + jumps[i]] = std::format("asm/jump{:02d}_{}", seg, jumps[i]);
        }
    }
    bool joined = !moves && join_holes(seg);
    const auto place = [&](const std::set<std::string>& aside) { return pack_holes(holes, size, near, aside, limit, !b.byte_aligned_code, joined, pinned); };

    // A near function with no room goes after the frame and makes the segment bigger than the original's -- past 64K, in the end. A far
    // one can go to the segment beside instead: the far ones give up their places, largest first, while near ones are still left over.
    // (no longer done by default: every function stays in its own segment -- a segment the original does not have renumbers the
    // selectors of all that loads after it. The link moves far ones out of a segment only past 64K. CB_ASIDE=1 brings it back.)
    std::set<std::string> aside;
    Packed packed = place(aside);
    // (... and where the frame's places are numbers in its assembly, so that no function in one can leave it later, and all that is left over would pass 64K: SYSDETMG's segments 3, 4 and 5)
    const auto too_big = [&] {
        std::uint64_t all = f.end();
        for (const auto* left : {&packed.no_room_near, &packed.no_room_far})
            for (const std::string& n : *left) all += size.at(n) + 1;
        return all > 0xFE00;
    };
    // (CB_JOIN_HOLES=off: only a segment that has no room takes its holes together)
    if (!moves && !joined && too_big()) {
        joined = true;
        packed = place(aside);
    }
    std::map<std::string, std::string> gone;   // {name: its stem in the segment beside}
    while (elsewhere && ((!packed.no_room_near.empty() && env::flag("CB_ASIDE")) || (!moves && too_big()))) {
        std::vector<std::string> placed_far;
        for (const auto& [n, bytes] : size) {
            if (!near.contains(n) && !aside.contains(n) &&
                (!moves || std::find(packed.no_room_far.begin(), packed.no_room_far.end(), n) == packed.no_room_far.end()))
                placed_far.push_back(n);
        }
        std::stable_sort(placed_far.begin(), placed_far.end(), [&](const std::string& x, const std::string& y) { return size.at(x) > size.at(y); });
        if (placed_far.empty()) break;
        if (!moves) {
            const std::optional<std::string> stem = elsewhere(placed_far[0]);
            if (stem && !stem->empty()) gone[placed_far[0]] = *stem;
            else near.insert(placed_far[0]);   // (it can not leave: hand-written code reaches it near)
        }
        if (moves || gone.contains(placed_far[0])) aside.insert(placed_far[0]);
        packed = place(aside);
    }
    for (const asm16::Hole& h : f.holes()) {
        const std::optional<std::string> name = name_for(h.symbol);
        const std::uint32_t* bytes = name ? size.find(*name) : nullptr;
        b.frame_fit.push_back({name ? *name : "None", h.end - h.start, bytes != nullptr ? *bytes : 0});
    }
    std::vector<std::string> after;
    {
        std::vector<std::string> order(aside.begin(), aside.end());
        order.insert(order.end(), packed.no_room_far.begin(), packed.no_room_far.end());
        order.insert(order.end(), packed.no_room_near.begin(), packed.no_room_near.end());
        for (const std::string& name : order) {
            // (only those that gave up their places for near ones go to the segment beside; a far one that just did not fit its own place
            // goes after the frame, as a near one does: a segment the original does not have renumbers the selectors of all that loads
            // after it -- USER's sub_39_05AC, sent to a new segment 46, broke Setup with sub_7_03F8 rebuilt from C as well, though it
            // never ran. The link moves far ones out only past 64K.)
            std::optional<std::string> moved;
            if (const auto g = gone.find(name); g != gone.end()) moved = g->second;
            else if (elsewhere && aside.contains(name)) moved = elsewhere(name);
            if (moved && !moved->empty()) {   // far: into the segment beside this one
                stems[name] = *moved;
                b.moved_c.insert(name);
            } else {
                after.push_back(cstem.at(name));   // near: after the frame, in this segment
                std::optional<std::uint32_t> own;
                for (const asm16::Hole& h : f.holes()) {
                    if (name_for(h.symbol) == name) {
                        own = h.start;
                        break;
                    }
                }
                if (limit && own && *own < *limit) {
                    // (past where the segment is cut after start-up: the build is done again with it as its instructions)
                    b.resident_overflow.insert_or_assign(
                        name, std::format("its C finds no room in segment {} below {:04x} (where it is cut, or a fixed segment's end)", seg, *limit));
                }
            }
        }
    }
    for (const auto& [name, bytes] : size) {
        if (!b.moved_c.contains(name) && name != data_name) b.placed_c.insert(name);
    }
    std::vector<std::string> out;
    std::vector<std::function<std::string()>> pieces;   // (what is to be assembled: each says why it could not be, or nothing)
    const auto filler = [&](std::string stem, std::uint32_t n) {
        out.push_back("asm/" + stem);
        pieces.push_back([&assembler, seg, stem = std::move(stem), n] {
            write_filler(assembler, seg, stem, n);
            return std::string();
        });
    };
    std::uint32_t at = f.start();
    std::vector<Bin> all = packed.bins;
    all.push_back(Bin{.lo = f.end(), .hi = f.end(), .objects = {}, .used = f.end()});
    for (std::size_t k = 0; k < all.size(); ++k) {
        const Bin& bin = all[k];
        if (at < bin.lo) {
            const std::string stem = std::format("asm/frame{:02d}_{:02d}", seg, k);
            pieces.push_back([&, stem, lo = at, hi = bin.lo] {
                const std::string why = assemble_piece(stem, piece, lo, hi);
                return why.empty() ? why : std::format("{} ({:04x}-{:04x}): {}", stem, lo, hi, why);
            });
            out.push_back(stem);
        }
        if (bin.lo == bin.hi) break;
        std::uint32_t pos = bin.lo;
        for (const auto& [pad, name] : bin.objects) {
            if (pad != 0) filler(std::format("pad{:02d}_{:04x}", seg, pos), pad);
            out.push_back(cstem.at(name));
            if (name.starts_with(kJumpMark)) {
                pos += pad + kJumpBytes;
                continue;
            }
            if (!moves && name != data_name) b.fixed_c.insert(name);
            pos += pad + size.at(name);
        }
        // (no filler where the assembly can move up into the room left: see moves_whole)
        if (bin.hi > bin.used && !moves)
            filler(std::format("fill{:02d}_{:04x}", seg, bin.used), bin.hi - bin.used);
        at = bin.hi;
    }
    for (const std::string& why : side_by_side(pieces.size(), [&](std::size_t i) { return pieces[i](); })) {
        if (why.empty()) continue;
        b.frame_why = why;
        return std::nullopt;
    }
    out.insert(out.end(), after.begin(), after.end());
    if (in_place) {
        for (const auto& [name, stem] : readers_in_place)
            if (size.contains(name)) stems[name] = stem;
        b.code_data_in_place[seg] = in_place->header;
    }
    return out;
}

}  // namespace cb::build::module::internal

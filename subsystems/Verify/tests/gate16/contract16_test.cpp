#include "verify/gate16/contract16.hpp"

#include "core/crypto.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

// Design notes:
//   * the description is handed in (`Described`), not computed here: the describer
//     belongs to decompile/describe and keeps what it describes;
//   * a callee key is a NearCall or a FarCall; the bytes taken off after a call are a TakenOff (a count, or an operand
//     read from a register, or "leave"), not an int or a string;
//   * the map file is read from the text the caller gives, and a build with no m.map is no mismatch;
//   * the "why" text lists the byte counts in numeric order.

using namespace cb;
using namespace cb::verify::gate16::contract16;

namespace {

Bytes hex(std::string_view h) { return crypto::from_hex(h); }

// the names and removed bytes the tests use for far callees
std::optional<std::string> far_name(const CalleeKey& key) {
    static const std::map<std::uint32_t, std::string> names = {
        {0xE0000000, "GlobalSize"}, {0xE0000010, "GlobalAlloc"}, {0xE0000020, "none"}, {0xE0000030, "two"}};
    if (const auto* far = std::get_if<FarCall>(&key)) {
        const auto it = names.find(far->address);
        return it != names.end() ? it->second : std::format("N{:x}", far->address);
    }
    return std::format("near{:x}", std::get<NearCall>(key).offset);
}
std::optional<std::int64_t> far_removes(const CalleeKey& key) {
    static const std::map<std::uint32_t, std::int64_t> rem = {
        {0xE0000000, 2}, {0xE0000010, 6}, {0xE0000020, 0}, {0xE0000030, 4}};
    if (const auto* far = std::get_if<FarCall>(&key)) {
        const auto it = rem.find(far->address);
        return it != rem.end() ? it->second : 0;
    }
    return std::nullopt;
}

std::string show(const std::vector<Call>& calls) {
    std::string out;
    for (const Call& c : calls)
        out += std::format("[{} {} {} {}]", c.callee, c.taken_off.text(),
                           c.pushed ? std::to_string(*c.pushed) : "null", c.at_leave ? "leave" : "-");
    return out;
}

std::string calls_of(std::string_view code_hex, bool with_removes) {
    platforms::DecoderSet decoders;
    const Bytes code = hex(code_hex);
    return show(calls(decoders.get(platforms::Arch::X86, 16, true), code, 1, 0, code.size(), far_name,
                      with_removes ? Removes(far_removes) : Removes{}));
}

}  // namespace

// The cases, whose outputs were read
// and checked by hand: each row is [callee, bytes taken off after the call, argument bytes pushed (or null), LEAVE].
CB_TEST("verify.gate16.contract16.a_calls_arguments_are_what_its_callee_removes_of_what_was_pushed", [] {
    // `GlobalAlloc(0x2042, GlobalSize(h))` pushes the flags, then GlobalSize's handle: six bytes are GlobalAlloc's, two
    // GlobalSize's
    CB_CHECK_EQ(calls_of("684220" "57" "9a000000e0" "52" "50" "9a100000e0" "cb", true),
                "[GlobalSize 0 2 -][GlobalAlloc 0 6 -]");
    // a push before a call that takes nothing is the next call's (USER's sub_14_041A)
    CB_CHECK_EQ(calls_of("bb0100" "56" "9a200000e0" "50" "9a300000e0" "cb", true), "[none 0 null -][two 0 4 -]");
    // fewer pushed than the callee removes, from the function's start: a count that differs
    CB_CHECK_EQ(calls_of("bb0100" "50" "9a100000e0" "cb", true), "[GlobalAlloc 0 2 -]");
});

CB_TEST("verify.gate16.contract16.without_what_callees_remove_no_count_is_given", [] {
    CB_CHECK_EQ(calls_of("684220" "57" "9a000000e0" "52" "50" "9a100000e0" "cb", false),
                "[GlobalSize 0 null -][GlobalAlloc 0 null -]");
    CB_CHECK_EQ(calls_of("bb0100" "56" "9a200000e0" "50" "9a300000e0" "cb", false), "[none 0 null -][two 0 null -]");
    CB_CHECK_EQ(calls_of("bb0100" "50" "9a100000e0" "cb", false), "[GlobalAlloc 0 null -]");
});

CB_TEST("verify.gate16.contract16.what_the_caller_takes_off", [] {
    for (bool with : {true, false}) {
        // `add sp, 4` after a near call: four bytes, two words pushed after the prologue
        CB_CHECK_EQ(calls_of("55" "8bec" "6a01" "6a02" "e8" "1000" "83c404" "5d" "cb", with), "[near1a 4 4 -]");
        // at /Os, `pop bx`: two bytes, taken off by popping them into a register no one reads
        CB_CHECK_EQ(calls_of("55" "8bec" "50" "e8" "0400" "5b" "5d" "cb", with), "[nearb 2 2 -]");
        // the frame's LEAVE follows: SP is set back from BP whatever was taken off
        CB_CHECK_EQ(calls_of("55" "8bec" "6a01" "9a" "10" "00" "00" "e0" "c9" "cb", with), "[GlobalAlloc 0 2 leave]");
        // however many instructions are between the two, if none of them touches the stack; and not past a push
        std::string far_off;
        for (int k = 0; k < 60; ++k) far_off += "8bc2";   // mov ax, dx
        CB_CHECK_EQ(calls_of("55" "8bec" "6a01" "9a100000e0" + far_off + "c9" "cb", with), "[GlobalAlloc 0 2 leave]");
        CB_CHECK_EQ(calls_of("55" "8bec" "6a01" "9a100000e0" + far_off + "50" "c9" "cb", with).ends_with(" -]"), true);
        // a join: a jump lands after the pushes of two paths, and a path's pushes are not all known
        CB_CHECK_EQ(calls_of("55" "8bec" "6a01" "74" "03" "6a02" "50" "9a" "00" "00" "00" "e0" "83c406" "cb", with),
                    "[GlobalSize 6 null -]");
        // a call through a pointer has no callee here: only what was pushed
        CB_CHECK_EQ(calls_of("55" "8bec" "6a01" "ff1e" "0010" "83c402" "cb", with), "[a function through a pointer 0 2 leave]");
        // room for locals (`sub sp, 16`) is not an argument; nothing pushed for the call
        CB_CHECK_EQ(calls_of("55" "8bec" "83ec10" "6a01" "e8" "0000" "cb", with), "[nearb 0 null -]");
    }
});

// Kinds SUWIN has, each once a false alarm.
CB_TEST("verify.gate16.contract16.arguments_pushed_and_removed_out_of_the_usual_place", [] {
    // 4:040E: a long pushed whole, its low word GlobalSize's and its high one the next call's
    CB_CHECK_EQ(calls_of("55" "8bec" "66ff7606" "9a000000e0" "52" "50" "9a100000e0" "5d" "cb", true), "[GlobalSize 0 2 -][GlobalAlloc 0 6 -]");
    // 2:0C08: a far pointer whose segment is pushed at the prologue's end; and 4:455A rebuilt, the segment through AX
    CB_CHECK_EQ(calls_of("55" "8bec" "1e" "68c874" "9a300000e0" "5d" "cb", true), "[two 0 4 -]");
    CB_CHECK_EQ(calls_of("55" "8bec" "8cd8" "50" "68c874" "9a300000e0" "5d" "cb", true), "[two 0 4 -]");
    // (a register the function restores was saved there: the call lacks a word)
    CB_CHECK_EQ(calls_of("55" "8bec" "1e" "68c874" "9a300000e0" "1f" "5d" "cb", true), "[two 0 2 -]");
    // UMDM16's 1:003E: DS put away, set, and pushed again as a far pointer's segment
    CB_CHECK_EQ(calls_of("b86b00" "55" "8bec" "1e" "8ed8" "1e" "68b100" "9a300000e0" "1f" "c9" "cb", true), "[two 0 4 -]");
    // 2:050C: the cleanup at the end of a jump, shared with another call
    CB_CHECK_EQ(calls_of("55" "8bec" "6a01" "9a200000e0" "eb02" "9090" "83c402" "5d" "cb", true), "[none 2 2 -]");
});

CB_TEST("verify.gate16.contract16.calls_clamp_the_range_and_survive_an_empty_one", [] {
    platforms::DecoderSet decoders;
    const platforms::Decoder& cs = decoders.get(platforms::Arch::X86, 16, true);
    const Bytes code = hex("55" "8bec" "6a01" "e8" "0400" "83c402" "5d" "cb");
    // a function that runs "to the segment's end" past the image is the same as one that ends at it
    CB_CHECK_EQ(show(calls(cs, code, 1, 0, 0x10000, far_name)), show(calls(cs, code, 1, 0, code.size(), far_name)));
    CB_CHECK_EQ(show(calls(cs, code, 1, 0x100, 0x200, far_name)), "");   // wholly past the end
    CB_CHECK_EQ(show(calls(cs, code, 1, 5, 3, far_name)), "");           // empty
    CB_CHECK_EQ(show(calls(cs, {}, 1, 0, 10, far_name)), "");
    // undecodable bytes end the walk, as they do the decoder
    CB_CHECK_EQ(show(calls(cs, hex("ffff" "e80000"), 1, 0, 5, far_name)), "");
});

CB_TEST("verify.gate16.contract16.a_callee_with_no_name_is_not_listed", [] {
    platforms::DecoderSet decoders;
    const Bytes code = hex("6a01" "9a000000e0" "cb");
    const auto nameless = [](const CalleeKey&) -> std::optional<std::string> { return std::nullopt; };
    CB_CHECK(calls(decoders.get(platforms::Arch::X86, 16, true), code, 1, 0, code.size(), nameless).empty());
});

CB_TEST("verify.gate16.contract16.a_count_read_from_an_operand", [] {
    // `add sp, bx` after a call: the count is read from a register
    platforms::DecoderSet decoders;
    const Bytes code = hex("55" "8bec" "6a01" "e8" "0400" "03e3" "5d" "cb");   // add sp, bx
    const std::vector<Call> found = calls(decoders.get(platforms::Arch::X86, 16, true), code, 1, 0, code.size(), far_name);
    CB_CHECK_EQ(found.size(), 1u);
    CB_CHECK_EQ(found[0].taken_off.text(), "?bx");
    CB_CHECK(!found[0].pushed.has_value());
});

CB_TEST("verify.gate16.contract16.place_and_address", [] {
    CB_CHECK_EQ(address_of(1, 0x1234), (kFirstSelector << 16) + 0x1234u);
    CB_CHECK_EQ(address_of(2, 0), (kFirstSelector + 8) << 16);
    const Place p = place_of(address_of(24, 0x09B8));
    CB_CHECK_EQ(p.segment, 24);
    CB_CHECK_EQ(p.offset, 0x09B8u);
    CB_CHECK_EQ(place_of(0xE0000010).segment, (0xE000 - static_cast<std::int64_t>(kFirstSelector)) / 8 + 1);   // an import's stand-in is in no segment
    CB_CHECK(place_of(0x00010000).segment <= 0);                              // below the first selector: no segment
});

CB_TEST("verify.gate16.contract16.what_the_description_says", [] {
    const DescribedFacts f = parse_description(
        "M\tx\ty\tz\n"
        "F\t10000040\tcallee\t2\n"
        "F\t10000080\tfar_one\t-1\n"
        "X\te0000000\tDOS3CALL\n"
        "X\te0000010\tGlobalAlloc\t6\n"
        "F\t10000100\tnot_a_count\tabc\n"
        "F\tzz\tbad_address\t4\n"
        "F\t10000200\n");
    CB_CHECK_EQ(f.names.size(), 5u);
    CB_CHECK_EQ(f.names.at(0x10000040), "callee");
    CB_CHECK_EQ(f.names.at(0xE0000000), "DOS3CALL");
    CB_CHECK_EQ(f.pops.at(0x10000040).value(), 2);
    CB_CHECK(!f.pops.at(0x10000080).has_value());   // a negative count: said, and not known
    CB_CHECK_EQ(f.pops.at(0xE0000010).value(), 6);
    CB_CHECK(!f.pops.contains(0x10000100));         // not a number
    CB_CHECK(!f.pops.contains(0xE0000000));         // no count at all
    CB_CHECK(!f.names.contains(0x10000200));        // too short
});

namespace {

// Segment 1: `caller` at 0 pushes `pushes` words and calls `callee` (a near function at 0x40, `ret`), taking off `takes`.
Bytes module_image(std::initializer_list<std::uint8_t> body) {
    Bytes image(0x41, 0x90);
    std::copy(body.begin(), body.end(), image.begin());
    image[0x40] = 0xC3;   // callee: ret
    return image;
}

Described described(Bytes image, std::string extra_description = {}) {
    Described d;
    d.images[1] = std::move(image);
    d.names[address_of(1, 0)] = "caller";
    d.names[address_of(1, 0x40)] = "callee";
    d.description = "F\t68030000\tcaller\nF\t68030040\tcallee\n" + extra_description;
    // the nearest return of the function at `offset`: this module's functions end in `ret`
    d.returns = [](ByteView code, std::uint32_t offset, bool far) -> std::optional<std::int64_t> {
        if (far || offset >= code.size() || code[offset] != 0xC3)
            return std::nullopt;
        return 0;
    };
    return d;
}

const std::string kMap = "\r\nAddress         Publics by Value\r\n\r\n0001:0000       caller\r\n0001:0040       _callee@2\r\n";

// push 1; call callee; add sp, <takes>
Bytes one_push(std::uint8_t takes) { return module_image({0x55, 0x8B, 0xEC, 0x6A, 0x01, 0xE8, 0x38, 0x00, 0x83, 0xC4, takes, 0x5D, 0xC3}); }
// push 1; push 2; call callee; add sp, 4
Bytes two_pushes() { return module_image({0x55, 0x8B, 0xEC, 0x6A, 0x01, 0x6A, 0x02, 0xE8, 0x36, 0x00, 0x83, 0xC4, 0x04, 0x5D, 0xC3}); }

const std::vector<std::string> kNames = {"caller", "callee", "not_in_the_original"};

}  // namespace

CB_TEST("verify.gate16.contract16.a_module_against_itself_has_no_mismatch", [] {
    const Described o = described(one_push(2));
    CB_CHECK(mismatches(o, o, kMap, kNames).empty());
});

CB_TEST("verify.gate16.contract16.the_caller_takes_off_other_bytes", [] {
    const auto found = mismatches(described(one_push(2)), described(one_push(4)), kMap, kNames);
    CB_CHECK_EQ(found.size(), 1u);
    CB_CHECK_EQ(found.at("caller"), "after calling callee the original takes off [2] bytes, ours [4]");
    // a function that is not asked about is not reported
    const std::vector<std::string> only_callee = {"callee"};
    CB_CHECK(mismatches(described(one_push(2)), described(one_push(4)), kMap, only_callee).empty());
});

// DSKMAINT's 3:0664: wsprintf with twelve bytes in one branch, taken off with SI, which is twelve there, and with fourteen in the other. C that gave it fourteen in
// both -- a far pointer's segment twice -- was the same, all calls of one callee compared together; the right C was refused, for taking off twelve.
CB_TEST("verify.gate16.contract16.each_branch_gives_a_callee_its_own_bytes", [] {
    // compare / jne second / the words of the first, call callee, take off / jmp end / second: its words, call callee, take off / end
    const auto branches = [](const Bytes& compare, std::size_t first, const Bytes& off_first, std::size_t second, const Bytes& off_second, const Bytes& end) {
        Bytes code = compare;
        const auto add = [&code](const Bytes& more) { code.insert(code.end(), more.begin(), more.end()); };
        const auto call = [&](std::size_t words, const Bytes& off) {
            add(Bytes(words, 0x50));   // push ax
            add({0xE8, static_cast<std::uint8_t>(0x40 - (code.size() + 3)), 0});
            add(off);
        };
        add({0x75, static_cast<std::uint8_t>(first + 3 + off_first.size() + 2)});
        call(first, off_first);
        add({0xEB, static_cast<std::uint8_t>(second + 3 + off_second.size())});
        call(second, off_second);
        add(end);
        Bytes image = module_image({});
        std::copy(code.begin(), code.end(), image.begin());
        return described(image);
    };
    // enter 4, 0 / push si / mov si, [bp+6] / cmp si, 0Ch; add sp, si; add sp, 0Eh; pop si / leave / ret
    const auto theirs = [&](std::uint8_t compared) {
        return branches({0xC8, 4, 0, 0, 0x56, 0x8B, 0x76, 6, 0x83, 0xFE, compared}, 6, {0x03, 0xE6}, 7, {0x83, 0xC4, 0x0E}, {0x5E, 0xC9, 0xC3});
    };
    // enter 4, 0 / cmp word ptr [bp+6], 0Ch; add sp, what was pushed; nothing; leave / ret
    const auto ours = [&](std::uint8_t first, std::uint8_t second) {
        return branches({0xC8, 4, 0, 0, 0x83, 0x7E, 6, 0x0C}, first, {0x83, 0xC4, static_cast<std::uint8_t>(2 * first)}, second, {0x83, 0xC4, static_cast<std::uint8_t>(2 * second)}, {0xC9, 0xC3});
    };
    // the second call's left to the LEAVE
    const auto left = [&](std::uint8_t first, std::uint8_t second) {
        return branches({0xC8, 4, 0, 0, 0x83, 0x7E, 6, 0x0C}, first, {0x83, 0xC4, static_cast<std::uint8_t>(2 * first)}, second, {}, {0xC9, 0xC3});
    };
    const auto why = [](const Described& o, const Described& u) {
        const std::map<std::string, std::string> found = mismatches(o, u, kMap, kNames);
        return found.contains("caller") ? found.at("caller") : std::string();
    };
    CB_CHECK_EQ(why(theirs(0x0C), theirs(0x0C)), "");
    CB_CHECK_EQ(why(theirs(0x0C), ours(6, 7)), "");
    CB_CHECK_EQ(why(theirs(0x0C), ours(7, 6)), "");   // (the branches the other way round: each compiler has its own order)
    CB_CHECK_EQ(why(theirs(0x0C), ours(7, 7)), "it pushes [14] argument bytes for callee, the original [12, 14]");
    CB_CHECK_EQ(why(theirs(0x0C), left(6, 7)), "");
    CB_CHECK_EQ(why(theirs(0x0C), left(7, 7)), "it pushes [14] argument bytes for callee, the original [12, 14]");
    CB_CHECK_EQ(why(theirs(0x0C), ours(6, 6)), "it pushes [12] argument bytes for callee, the original [12, 14]");
});

// SYSDM's 3:1CE0: branches that push twelve, sixteen and ten bytes jump back to the calls they share, the frame's end takes them off. Its C passed the buffer alone
// in some of them. Read once down the code, the first call had the twelve only.
CB_TEST("verify.gate16.contract16.branches_of_different_depth_share_a_call", [] {
    // push bp / mov bp, sp / cmp word ptr [bp+4], 1 / jne +4 / push ax, twice / 0Bh: push ax / call callee / leave / ret / 11h: push ax, four times / jmp 0Bh
    const Bytes shared = module_image({0x55, 0x8B, 0xEC, 0x83, 0x7E, 4, 1, 0x75, 8, 0x50, 0x50, 0x50, 0xE8, 0x31, 0, 0xC9, 0xC3, 0x50, 0x50, 0x50, 0x50, 0xEB, 0xF4});
    // the same, a call in each branch: ... / push ax, `first` words / call callee / leave / ret / push ax, `second` words / call callee / leave / ret
    const auto apart = [](std::size_t first, std::size_t second) {
        Bytes code{0x55, 0x8B, 0xEC, 0x83, 0x7E, 4, 1, 0x75, static_cast<std::uint8_t>(first + 5)};
        for (const std::size_t words : {first, second}) {
            code.insert(code.end(), words, 0x50);
            const Bytes call{0xE8, static_cast<std::uint8_t>(0x40 - (code.size() + 3)), 0, 0xC9, 0xC3};
            code.insert(code.end(), call.begin(), call.end());
        }
        Bytes image = module_image({});
        std::copy(code.begin(), code.end(), image.begin());
        return image;
    };
    CB_CHECK(mismatches(described(shared), described(shared), kMap, kNames).empty());
    CB_CHECK(mismatches(described(shared), described(apart(3, 5)), kMap, kNames).empty());
    CB_CHECK_EQ(mismatches(described(shared), described(apart(3, 2)), kMap, kNames).at("caller"), "it pushes [4, 6] argument bytes for callee, the original [6, 10]");
});

// Right functions of Windows 95 that were refused. What a function of another module removes was a guess from the pushes, the original's and the build's each by itself,
// and the two guesses were compared. Each row: the original and its guess, the build and its guess.
CB_TEST("verify.gate16.contract16.what_a_function_of_another_module_removes_is_one_number", [] {
    const auto module = [](std::string_view code, std::string_view guess) {
        Bytes image = module_image({});
        const Bytes body = hex(code);
        std::copy(body.begin(), body.end(), image.begin());
        return described(image, "X\te0000100\tFAR\t" + std::string(guess) + "\nX\te0000200\tTAKES_NONE\t0\nX\te0000300\tTAKES_FOUR\t4\n");
    };
    const auto why = [&](std::string_view original, std::string_view guess_o, std::string_view build, std::string_view guess_u) {
        const std::map<std::string, std::string> found = mismatches(module(original, guess_o), module(build, guess_u), kMap, kNames);
        return found.contains("caller") ? found.at("caller") : std::string();
    };
    const std::string far = "9a000100e0", none = "9a000200e0", four = "9a000300e0";
    const std::string frame = "558bec", two = "6a016a02", end = "0bc0c9cb";
    // room for a local, `push ax` behind the loading of DS (MNMTDDN's 1:0F26)
    CB_CHECK_EQ(why(frame + two + far + end, "4", "5589e51eb83c048ed850" + two + far + end, "6"), "");
    // a register put away at the entry, its return not seen (MNMSHCO's 3:0B44), and behind a call at the start (TELEPHON's 1:2B08)
    CB_CHECK_EQ(why(frame + "56" + two + far + end, "4", frame + "56" + two + far + end, "6"), "");
    CB_CHECK_EQ(why(frame + none + "56" + two + far + "0bc05ec9cb", "6", frame + two + far + end, "4"), "");
    // a loop between the pushes (MNMFT's 2:0C12): push 1 / mov cx, 4 / shr dx, 1 / rcr ax, 1 / loop / push ax
    CB_CHECK_EQ(why(frame + "6a01b90400d1ead1d8e2fa50" + far + end, "4", frame + "6a01b90400d1ead1d8e2fa50" + far + end, "2"), "");
    // a jump into the pushes (MNMNET's 8:00C2): je +4 / push 1 / jmp +2 / push 3 / push 2 / call
    CB_CHECK_EQ(why(frame + "74046a01eb026a036a02" + far + end, "4", frame + two + far + end, "2"), "");
    CB_CHECK_EQ(why(frame + "74046a01eb026a036a02" + far + end, "6", frame + "74046a01eb026a036a02" + far + "c9cb", "-1"), "");
    // the first argument pushed before the call that gives the second (SETUP4's DIGETCLASSIMAGELIST)
    CB_CHECK_EQ(why(frame + "6a01" + none + "50" + far + end, "2", frame + none + two + far + end, "4"), "");
    // the first argument of a later call pushed before this one: push 1 / push 2 / call FAR / push ax / call TAKES_FOUR
    CB_CHECK_EQ(why(frame + two + far + "50" + four + end, "4", frame + "6a02" + far + "6a0150" + four + end, "2"), "");
    // the first call's arguments among what the entry pushes (COMMDLG's 3:0A38): push si / mov ax, 170h / push ds / push ax / sub ax, ax / call TAKES_FOUR, and again behind it
    CB_CHECK_EQ(why(frame + "83ec0456b870011e502bc0" + four + two + four + "5ec9cb", "4", frame + two + four + two + four + end, "4"), "");
    // the same with this one call (COMMDLG's 3:00EE), and with a word that is missing where the entry is clear
    CB_CHECK_EQ(why(frame + "83ec04b870011e502bc0" + four + end, "4", frame + two + four + end, "4"), "");
    CB_CHECK_EQ(why(frame + two + four + end, "4", frame + "6a02" + four + end, "4"), "it pushes [2] argument bytes for TAKES_FOUR, the original [4]");
    // but fewer pushed is fewer, whatever was guessed: a pointer's segment lost
    CB_CHECK_EQ(why(frame + two + far + end, "4", frame + "6a01" + far + end, "2"), "it pushes [2] argument bytes for FAR, the original [4]");
    CB_CHECK_EQ(why(frame + two + far + end, "4", frame + "6a01" + far + end, "4"), "it pushes [2] argument bytes for FAR, the original [4]");
});

// The number of a register is known only on the way the comparison leaves open.
CB_TEST("verify.gate16.contract16.the_bytes_a_register_takes_off", [] {
    // cmp si, 4 / jne +8 / push ax / push ax / call [e000:0020] / add sp, si / ret
    CB_CHECK_EQ(calls_of("83fe04" "7509" "50" "50" "9a200000e0" "03e6" "cb", true), "[none 4 4 -]");
    CB_CHECK_EQ(calls_of("be0400" "50" "50" "9a200000e0" "03e6" "cb", true), "[none 4 4 -]");             // mov si, 4
    CB_CHECK_EQ(calls_of("83fe04" "7409" "50" "50" "9a200000e0" "03e6" "cb", true), "[none ?si null -]");   // je
    CB_CHECK_EQ(calls_of("83fe04" "750a" "46" "50" "50" "9a200000e0" "03e6" "cb", true), "[none ?si null -]");   // inc si between
    CB_CHECK_EQ(calls_of("83fe04" "7500" "50" "50" "9a200000e0" "03e6" "cb", true), "[none ?si null -]");   // and come to from the jump as well
});

// Behind a function may lie code with no name -- instructions of the original that no function known holds -- with calls of its own.
CB_TEST("verify.gate16.contract16.a_function_ends_where_its_object_does", [] {
    Bytes built = one_push(2);
    const Bytes behind = hex("6a016a02e8290083c404c3");   // push 1 / push 2 / call callee / add sp, 4 / ret, at 10h
    std::copy(behind.begin(), behind.end(), built.begin() + 0x10);
    const Described o = described(one_push(2)), u = described(built);
    CB_CHECK_EQ(mismatches(o, u, kMap, kNames).at("caller"), "after calling callee the original takes off [2] bytes, ours [2, 4]");
    CB_CHECK(mismatches(o, u, kMap, kNames, {{"caller", 0x0D}}).empty());
    // (its own calls are compared as before)
    CB_CHECK_EQ(mismatches(o, described(one_push(4)), kMap, kNames, {{"caller", 0x0D}}).size(), 1u);
});

// (the most bytes pushed for a callee stood for the least: with a call behind it that pushes both words, a function that passes one of two went by)
CB_TEST("verify.gate16.contract16.a_call_behind_a_function_hides_none_of_its_own", [] {
    Bytes built = one_push(4);   // one word pushed, two taken off
    const Bytes behind = hex("6a016a02e8290083c404c3");   // push 1 / push 2 / call callee / add sp, 4 / ret, at 10h
    std::copy(behind.begin(), behind.end(), built.begin() + 0x10);
    const Described o = described(two_pushes()), u = described(built);
    CB_CHECK(mismatches(o, u, kMap, kNames).empty());   // (as it was read before)
    CB_CHECK_EQ(mismatches(o, u, kMap, kNames, {{"caller", 0x0D}}).at("caller"), "it pushes [2] argument bytes for callee, the original [4]");
});

// Its own code goes on behind a return, a jump table and a place jumped to: all of the object is read.
CB_TEST("verify.gate16.contract16.a_function_is_read_to_the_end_of_its_object", [] {
    // push bp / mov bp, sp / jmp cs:[bx+0Ch] / nop / pop bp / ret / the table: 10h, 0Ah / 10h: push 1 / call callee / add sp, takes / pop bp / ret
    const auto with_table = [](std::uint8_t takes) {
        return module_image({0x55, 0x8B, 0xEC, 0x2E, 0xFF, 0xA7, 0x0C, 0x00, 0x90, 0x90, 0x5D, 0xC3, 0x10, 0x00, 0x0A, 0x00,
                             0x6A, 0x01, 0xE8, 0x2B, 0x00, 0x83, 0xC4, takes, 0x5D, 0xC3});
    };
    const std::map<std::string, std::size_t> lengths = {{"caller", 0x1A}};
    CB_CHECK(mismatches(described(with_table(2)), described(with_table(2)), kMap, kNames, lengths).empty());
    CB_CHECK_EQ(mismatches(described(with_table(2)), described(with_table(4)), kMap, kNames, lengths).at("caller"),
                "after calling callee the original takes off [2] bytes, ours [4]");
});

CB_TEST("verify.gate16.contract16.the_length_of_a_function_is_its_objects", [] {
    fs::ScopedTempDir tmp("cb-contract16-objects");
    CB_CHECK(lengths_in_objects(tmp.path()).empty());   // (no link)
    const auto record = [](std::uint8_t type, const Bytes& body) {
        Bytes out{type, static_cast<std::uint8_t>(body.size() + 1), 0};
        out.insert(out.end(), body.begin(), body.end());
        out.push_back(0);   // (no checksum)
        return out;
    };
    // the names "", "CODE1", "CODE"; a segment of 20h bytes; two publics in it, at 0 and at 8
    Bytes object;
    for (const Bytes& part : {record(0x80, {1, 'a'}), record(0x96, {0, 5, 'C', 'O', 'D', 'E', '1', 4, 'C', 'O', 'D', 'E'}), record(0x98, {0x28, 0x20, 0, 2, 3, 1}),
                              record(0x90, {0, 1, 4, '_', 'o', 'n', 'e', 0, 0, 0, 5, 't', 'w', 'o', '@', '2', 8, 0, 0}), record(0x8A, {0})})
        object.insert(object.end(), part.begin(), part.end());
    fs::write_file(tmp.path() / "s01" / "f0000.obj", object);
    fs::write_text(tmp.path() / "m.lnk", "name m.dll\nfile s01/f0000.obj\nfile s01/missing.obj\n");
    const std::map<std::string, std::size_t> lengths = lengths_in_objects(tmp.path());
    CB_CHECK_EQ(lengths.size(), 2u);
    CB_CHECK_EQ(lengths.at("one"), std::size_t(0x20));
    CB_CHECK_EQ(lengths.at("two"), std::size_t(0x18));
});

CB_TEST("verify.gate16.contract16.the_build_pushes_fewer_arguments", [] {
    // the same bytes taken off (four), but the build pushed one word where the original pushed two
    const auto found = mismatches(described(two_pushes()), described(one_push(4)), kMap, kNames);
    CB_CHECK_EQ(found.size(), 1u);
    CB_CHECK_EQ(found.at("caller"), "it pushes [2] argument bytes for callee, the original [4]");
}) ;

CB_TEST("verify.gate16.contract16.arguments_left_far_from_the_end_are_told_by_how_the_frame_ends", [] {
    // callee at 0 (`ret`), caller behind it: push bp / mov bp, sp / push 1 / call callee / [add sp, 2] / sixty instructions / its end
    const auto module = [](std::string_view after_call, std::string_view end) {
        Bytes image = hex("c3" "909090" "55" "8bec" "6a01" "e8f4ff" + std::string(after_call));
        for (int k = 0; k < 60; ++k) image.insert(image.end(), {0x8B, 0xC2});   // mov ax, dx
        const Bytes last = hex(end);
        image.insert(image.end(), last.begin(), last.end());
        Described d;
        d.names[address_of(1, 0)] = "callee";
        d.names[address_of(1, 4)] = "caller";
        d.description = "F\t68030000\tcallee\nF\t68030004\tcaller\n";
        d.images[1] = std::move(image);
        d.returns = [](ByteView, std::uint32_t offset, bool) { return offset == 0 ? std::optional<std::int64_t>(0) : std::nullopt; };
        return d;
    };
    const std::string map = "0001:0000       _callee\r\n0001:0004       caller\r\n";
    const Described takes_off = module("83c402", "5dc3");
    // LEAVE, `mov sp, bp` and `lea sp, [bp-2]` set the stack right
    // (and past one jump: `jmp $+3 / nop / leave`)
    for (const std::string_view end : {"c9c3", "8be55dc3", "8d66fe1f5dc3", "eb0190c9c3", "eb01908be55dc3"}) CB_CHECK(mismatches(takes_off, module("", end), map, kNames).empty());
    // a frame that ends by popping BP alone returns to a wrong place; so does one that jumps to such an end
    for (const std::string_view end : {"5dc3", "1f5dc3", "eb005dc3"}) {
        const auto found = mismatches(takes_off, module("", end), map, kNames);
        CB_CHECK_EQ(found.size(), 1u);
        if (found.contains("caller")) CB_CHECK_EQ(found.at("caller"), "after calling callee the original takes off [2] bytes, ours [0]");
    }
});

CB_TEST("verify.gate16.contract16.a_segment_pushed_first_is_an_argument_when_the_frames_end_takes_it_off", [] {
    // push bp / mov bp, sp / push ds / push 1 / call callee, then `add sp, 4` or `mov sp, bp` (DEFRAG's 4:AEF2)
    const Bytes taken_off = module_image({0x55, 0x8B, 0xEC, 0x1E, 0x6A, 0x01, 0xE8, 0x37, 0x00, 0x83, 0xC4, 0x04, 0x5D, 0xC3});
    const Bytes left = module_image({0x55, 0x8B, 0xEC, 0x1E, 0x6A, 0x01, 0xE8, 0x37, 0x00, 0x8B, 0xE5, 0x5D, 0xC3});
    CB_CHECK(mismatches(described(taken_off), described(left), kMap, kNames).empty());
    // without the segment, or with DS saved there and given back, it is one word less
    const Bytes one_word = module_image({0x55, 0x8B, 0xEC, 0x6A, 0x01, 0xE8, 0x38, 0x00, 0x8B, 0xE5, 0x5D, 0xC3});
    const Bytes saved = module_image({0x55, 0x8B, 0xEC, 0x1E, 0x6A, 0x01, 0xE8, 0x37, 0x00, 0x8D, 0x66, 0xFE, 0x1F, 0x5D, 0xC3});
    for (const Bytes& fewer : {one_word, saved}) {
        const auto found = mismatches(described(taken_off), described(fewer), kMap, kNames);
        CB_CHECK_EQ(found.size(), 1u);
        if (found.contains("caller")) CB_CHECK_EQ(found.at("caller"), "it pushes [2] argument bytes for callee, the original [4]");
    }
});

CB_TEST("verify.gate16.contract16.a_number_pushed_first_is_an_argument", [] {
    // mov ax, 2042h / push ax / mov ax, 28h / push ax (unoptimized Microsoft C: SETUPX's 36:0270): two words, not a prologue's
    const Bytes plain = module_image({0x55, 0x8B, 0xEC, 0xB8, 0x42, 0x20, 0x50, 0xB8, 0x28, 0x00, 0x50, 0xE8, 0x32, 0x00, 0x83, 0xC4, 0x04, 0x5D, 0xC3});
    CB_CHECK(mismatches(described(plain), described(two_pushes()), kMap, kNames).empty());
    CB_CHECK_EQ(mismatches(described(plain), described(one_push(4)), kMap, kNames).size(), 1u);
});

CB_TEST("verify.gate16.contract16.a_librarys_data_segment_loaded_over_its_callers_is_the_prologues", [] {
    // push ds / pop ax / nop / push bp / mov bp, sp / push ds / mov ds, ax / push ds / mov ax, 1170h / mov ds, ax / push si / push di / sub sp, 214h / push 1 / call / leave / ret
    const Bytes library = module_image({0x1E, 0x58, 0x90, 0x55, 0x89, 0xE5, 0x1E, 0x8E, 0xD8, 0x1E, 0xB8, 0x70, 0x11, 0x8E, 0xD8, 0x56, 0x57, 0x81, 0xEC, 0x14, 0x02,
                                        0x6A, 0x01, 0xE8, 0x26, 0x00, 0xC9, 0xC3});
    CB_CHECK(mismatches(described(library), described(one_push(2)), kMap, kNames).empty());
});

CB_TEST("verify.gate16.contract16.ds_pushed_first_is_an_argument_unless_given_back", [] {
    // push ds / push 1 / call / add sp, 4 / push ds / pop ds / pop bp / ret and the same without: DS popped after another push of it was not saved by the first
    const Bytes popped = module_image({0x55, 0x8B, 0xEC, 0x1E, 0x6A, 0x01, 0xE8, 0x37, 0x00, 0x83, 0xC4, 0x04, 0x1E, 0x1F, 0x33, 0xC0, 0x5D, 0xC3});
    CB_CHECK(mismatches(described(popped), described(two_pushes()), kMap, kNames).empty());
    // push ds / push 1 / call / add sp, 2 / pop ds / pop bp / ret: saved, and given back
    const Bytes saved = module_image({0x55, 0x8B, 0xEC, 0x1E, 0x6A, 0x01, 0xE8, 0x37, 0x00, 0x83, 0xC4, 0x02, 0x1F, 0x5D, 0xC3});
    CB_CHECK(mismatches(described(saved), described(one_push(2)), kMap, kNames).empty());
});

CB_TEST("verify.gate16.contract16.fewer_bytes_pushed_for_a_call_through_a_pointer", [] {
    // push bp / mov bp, sp / push si / [push ds] / push [bp+0Ch] / push 104h / call far [bp+8] / [pop ds] / pop si / leave / ret: MSGSRV32's 1:0D9C hands
    // on a far pointer and a word, and its C lost the pointer's segment
    const auto body = [](bool ds, bool given_back) {
        Bytes image(0x41, 0x90);
        Bytes b{0x55, 0x8B, 0xEC, 0x56};
        if (ds) b.push_back(0x1E);
        for (const std::uint8_t x : Bytes{0xFF, 0x76, 0x0C, 0x68, 0x04, 0x01, 0xFF, 0x5E, 0x08}) b.push_back(x);
        if (given_back) b.push_back(0x1F);
        for (const std::uint8_t x : Bytes{0x5E, 0xC9, 0xC3}) b.push_back(x);
        std::copy(b.begin(), b.end(), image.begin());
        image[0x40] = 0xC3;
        return image;
    };
    const auto found = mismatches(described(body(true, false)), described(body(false, false)), kMap, kNames);
    CB_CHECK_EQ(found.size(), 1u);
    if (found.contains("caller")) CB_CHECK_EQ(found.at("caller"), "it pushes [4] argument bytes for a function through a pointer, the original [6]");
    CB_CHECK(mismatches(described(body(true, true)), described(body(false, false)), kMap, kNames).empty());    // (saved, not handed on)
    CB_CHECK(mismatches(described(body(false, false)), described(body(true, false)), kMap, kNames).empty());   // (more: a register of ours put away)
    CB_CHECK(mismatches(described(body(true, false)), described(body(true, false)), kMap, kNames).empty());
});

CB_TEST("verify.gate16.contract16.fewer_bytes_pushed_for_a_callee_whose_return_is_not_seen", [] {
    // push 1 / [push 2] / call / pop bp / ret, the callee described with nothing known of what it removes (KRNL386's 3:4194, a jump into 32-bit code)
    const auto unknown = [](Bytes image) { return described(std::move(image), "F\t68030040\tcallee\t-1\t__stdcall16near\n"); };
    const Bytes two = module_image({0x55, 0x8B, 0xEC, 0x6A, 0x01, 0x6A, 0x02, 0xE8, 0x36, 0x00, 0x5D, 0xC3});
    const Bytes one = module_image({0x55, 0x8B, 0xEC, 0x6A, 0x01, 0xE8, 0x38, 0x00, 0x5D, 0xC3});
    const auto found = mismatches(unknown(two), unknown(one), kMap, kNames);
    CB_CHECK_EQ(found.size(), 1u);
    if (found.contains("caller")) CB_CHECK_EQ(found.at("caller"), "it pushes [2] argument bytes for callee, the original [4]");
    CB_CHECK(mismatches(unknown(two), unknown(two), kMap, kNames).empty());
});

CB_TEST("verify.gate16.contract16.a_register_put_away_first_is_no_argument_of_a_later_call", [] {
    // enter 4, 0 / push bx / push ss / push ax / call / leave / ret beside push 1 / push 2 / call / add sp, 4
    const Bytes away = module_image({0xC8, 0x04, 0x00, 0x00, 0x53, 0x16, 0x50, 0xE8, 0x36, 0x00, 0xC9, 0xC3});
    CB_CHECK(mismatches(described(away), described(two_pushes()), kMap, kNames).empty());
});

CB_TEST("verify.gate16.contract16.a_callee_that_takes_its_arguments_in_registers", [] {
    // both call far through the import DOS3CALL; the build's map does not know it, its description does
    const Bytes code = [] {
        Bytes b = one_push(2);
        const Bytes far_call = hex("9a000000e0");   // lcall E000:0000 -> 0xE0000000
        std::copy(far_call.begin(), far_call.end(), b.begin() + 5);   // (replaces call + add: a far call to the import)
        return b;
    }();
    const std::string x = "X\te0000000\tDOS3CALL\n";
    const auto found = mismatches(described(code, x), described(code, x), kMap, kNames);
    CB_CHECK_EQ(found.size(), 1u);
    CB_CHECK_EQ(found.at("caller"), "it calls DOS3CALL, which takes its arguments in registers");
});

CB_TEST("verify.gate16.contract16.the_link_map_decoration_is_removed_and_junk_lines_are_skipped", [] {
    // "_callee@2" is "callee"; lines that are not symbols (header, blank, a bad address) say nothing
    const std::string map = "Publics\r\n\r\n0001:zzzz       broken\r\nnot a line\r\n0001:0000       caller\r\n0001:0040+      _callee@2\r\n"
                            "0001:0050       two words\r\n";
    const auto found = mismatches(described(one_push(2)), described(one_push(4)), map, kNames);
    CB_CHECK_EQ(found.size(), 1u);
    // no symbols: nothing is compared
    CB_CHECK(mismatches(described(one_push(2)), described(one_push(4)), "", kNames).empty());
    CB_CHECK(mismatches(described(one_push(2)), described(one_push(4)), "garbage", kNames).empty());
});

CB_TEST("verify.gate16.contract16.mismatches_of_two_paths", [] {
    fs::ScopedTempDir tmp("cb-contract16");
    const Describer describe = [](const std::filesystem::path& p) {
        return described(p.filename() == "orig.dll" ? one_push(2) : one_push(4));
    };
    const std::vector<std::string> names = {"caller"};
    // no map in the folder: the build did not link; nothing to say
    CB_CHECK(mismatches(describe, "orig.dll", tmp.path(), "built.dll", names).empty());
    fs::write_text(tmp.path() / "m.map", kMap);
    const auto found = mismatches(describe, "orig.dll", tmp.path(), "built.dll", names);
    CB_CHECK_EQ(found.size(), 1u);
    CB_CHECK(found.contains("caller"));
    CB_CHECK(mismatches(describe, "orig.dll", tmp.path(), "orig.dll", names).empty());   // the module against itself
});

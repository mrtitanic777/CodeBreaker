#include "build/codegen32/codegen32.hpp"

#include <exception>

#include "build/codegen32/colour.hpp"
#include "build/codegen32/fold.hpp"
#include "build/codegen32/for_speed.hpp"
#include "build/codegen32/frame.hpp"
#include "build/codegen32/layout.hpp"
#include "build/codegen32/lower.hpp"
#include "build/codegen32/schedule.hpp"
#include "build/codegen32/shorten.hpp"
#include "build/codegen32/simplify.hpp"
#include "build/codegen32/switches.hpp"
#include "build/codegen32/take_turns.hpp"
#include "build/codegen32/tidy.hpp"

namespace cb::build::codegen32 {

Result generate(Function& function, std::string* steps) {
    const auto show = [&](const char* step, const Unit& u) {
        if (steps != nullptr) *steps += std::string("-- ") + step + "\n" + text_of(u.code);
    };
    Result out;
    try {
        simplify(function);
        settle_switches(function);
        Unit u = lower(function);
        show("lowered", u);
        drop_jumps(u);
        move_to_jumps(u);
        tidy(u);
        show("tidied", u);
        colour(u);
        reload_less(u);
        show("coloured", u);
        fold(u);
        drop_jumps(u);
        u.shortest = function.shortest;
        if (u.shortest) test_in_memory(u);
        if (u.favour_size) {
            share_ends(u);
            drop_jumps(u);
        } else {
            return_in_place(u);
            drop_jumps(u);
        }
        if (!u.favour_size) shift_in_copying(u);
        take_turns(u);
        if (!u.favour_size) widen_in_two_steps(u);
        add_entry_and_exit(u);
        show("folded", u);
        schedule(u);
        show("scheduled", u);
        place_operands(u);
        if (function.shortest) {
            jump_to_last_calls(u.code, &Ins::pops);
            say_shorter(u.code);
        }
        tell_end_line(u.code, function.end_line);
        out.code = encode(u.code, u.labels, !u.favour_size);
        out.code.homes = homes_of(u, function.locals.size());
        out.code.no_frame = no_frame_of(u);
        out.made = true;
    } catch (const std::exception& e) {
        out.why = e.what();
    }
    return out;
}

}  // namespace cb::build::codegen32

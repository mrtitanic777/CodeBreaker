// Tests of the install driver (verify/gate16/install16): the screens it reads, and the whole run against a machine that answers as Windows 95's
// Setup does -- made up here, with a clock of its own, so a run that takes an hour on the real machine takes no time. The real run is
// `codebreaker regress install`, which these tests do not start.
#include "verify/gate16/install16.hpp"

#include <algorithm>

#include "core/testing.hpp"
#include "verify/gate16/page_prints.hpp"

using namespace cb;
using namespace cb::verify::gate16;
using namespace cb::verify::gate16::install16;

namespace {

using std::chrono::milliseconds;

Picture solid(std::uint32_t w, std::uint32_t h, Rgb c) {
    Bytes px(static_cast<std::size_t>(w) * h * 3);
    for (std::size_t i = 0; i < px.size(); i += 3) {
        px[i] = c.r;
        px[i + 1] = c.g;
        px[i + 2] = c.b;
    }
    return Picture(w, h, std::move(px));
}

void paint(Picture& p, std::uint32_t x0, std::uint32_t y0, std::uint32_t x1, std::uint32_t y1, Rgb c) {
    Bytes px = p.rgb();
    for (std::uint32_t y = y0; y < y1 && y < p.height(); ++y)
        for (std::uint32_t x = x0; x < x1 && x < p.width(); ++x) {
            const std::size_t at = (static_cast<std::size_t>(y) * p.width() + x) * 3;
            px[at] = c.r;
            px[at + 1] = c.g;
            px[at + 2] = c.b;
        }
    p = Picture(p.width(), p.height(), std::move(px));
}

constexpr Rgb kTeal{0, 130, 130}, kGrey{192, 199, 200}, kWhite{255, 255, 255}, kBlack{0, 0, 0}, kGreen{85, 255, 85}, kYellow{255, 255, 85};

Picture desktop() {
    Picture p = solid(640, 480, kTeal);
    paint(p, 0, 452, 640, 480, kGrey);
    return p;
}
// Setup's Welcome dialog: white over a part of a grey screen, and not at the three points an error box stands on.
Picture welcome() {
    Picture p = solid(640, 480, kGrey);
    paint(p, 150, 180, 490, 305, kWhite);
    return p;
}
// A page of the wizard: the grey screen, a bar `n` wide (it changes with n).
Picture page(unsigned n) {
    Picture p = solid(640, 480, kGrey);
    paint(p, 100, 60, 100 + 8 * (n % 50), 200, Rgb{0, 0, 128});
    return p;
}
// Setup copying, `percent` done: the bar at the bottom, the number in its middle.
Picture copying(unsigned percent) {
    Picture p = solid(640, 480, kGrey);
    paint(p, 169, 449, 502, 469, kBlack);
    paint(p, 170, 450, 501, 468, kWhite);
    paint(p, 170, 450, 170 + 331 * percent / 100, 468, Rgb{0, 0, 168});
    paint(p, 327, 453, 345, 463, percent > 50 ? kWhite : kBlack);
    return p;
}
// A page of Setup's wizard: the grey page, the wizard's navy title bar, the picture on the left, a heading (a bar `n` long: each page its own) and,
// `ready`, Next's black label (not ready: greyed, as while the hardware detection runs).
Picture wizard_page(unsigned n, bool ready) {
    Picture p = solid(640, 480, kGrey);
    paint(p, 40, 70, 600, 78, Rgb{0, 0, 168});
    paint(p, 53, 95, 193, 354, Rgb{0, 128, 128});
    paint(p, 210, 95, 210 + 12 * n, 120, kBlack);
    if (ready) paint(p, 420, 389, 460, 396, kBlack);
    return p;
}
// A page with the text of `print` where the real screen has it (the heading is dark on the grey page; a title is white on the blue bar).
Picture with_print(Picture p, const PagePrint& print) {
    if (!print.dark_text) paint(p, print.x - 2, print.y - 3, print.x + 120, print.y + 12, Rgb{0, 0, 168});
    Bytes px = p.rgb();
    for (std::size_t j = 0; j < print.rows.size(); ++j)
        for (std::size_t i = 0; i < print.rows[j].size(); ++i) {
            if (print.rows[j][i] != '#') continue;
            const std::size_t at = ((print.y + j) * p.width() + print.x + i) * 3;
            px[at] = px[at + 1] = px[at + 2] = print.dark_text ? 0 : 255;
        }
    return Picture(p.width(), p.height(), std::move(px));
}
Picture text_screen(unsigned lines, std::optional<Rgb> colour) {
    Picture p = solid(720, 400, kBlack);
    for (unsigned i = 0; i < lines; ++i) paint(p, 40, 20 + 16 * i, 360, 30 + 16 * i, colour.value_or(Rgb{170, 0, 0}));
    return p;
}

// Windows 95's Setup as the driver meets it: a clock of its own (a sleep or a look costs time), a screen that answers the keys of the wizard,
// the long copy, the restart into FIX95CPU's disk and the Windows that comes up after.
class FakeSetup final : public Console {
public:
    enum class Ends { Desktop, PreApplied, FloppyBox, SetupFloppyAgain, FixError, StaysDos, CopyNeverEnds, CopyStands, WindowsErrorBox, WizardStops, DetectionQuits, DetectionWarns, DetectionFaults, CopyFaults, CopyQuits };
    explicit FakeSetup(Ends ends) : ends_(ends) {}

    std::vector<std::string> keys;
    std::vector<std::string> commands;
    std::vector<std::string> kept;

    bool alive() override { return true; }
    std::optional<Picture> look() override {
        advance(milliseconds(1000));
        ++looks_;
        return screen();
    }
    void key(std::string_view k) override {
        keys.emplace_back(k);
        press(k);
    }
    void command(std::string_view c) override {
        commands.emplace_back(c);
        if (c.rfind("change floppy0", 0) == 0) fix_in_ = true;
        if (c == "system_reset" && phase_ == Phase::Restart) {
            reset_ = true;
            go(Phase::Restart);   // (the clock of the boot begins again)
        }
        if (c == "eject floppy0") fix_in_ = false;
    }
    std::string ask(std::string_view c) override {
        commands.emplace_back(std::string("ask ") + std::string(c));
        if (c == "info block") return fix_in_ ? "floppy0 (#block1): C:/x/fix95cpu.ima (raw)" : "floppy0: boot95_is.img";
        return {};
    }
    void sleep(milliseconds t) override { advance(t); }
    milliseconds clock() override { return now_; }
    void keep(std::string_view stage) override { kept.emplace_back(stage); }

private:
    enum class Phase { SetupDos, Wizard, Copy, Finish, Box, Restart, Fix, Windows } phase_ = Phase::SetupDos;
    Ends ends_;
    milliseconds now_{0}, since_{0};   // the clock; when the phase began
    unsigned page_ = 0;                // the wizard's page; the FIX95CPU disk's screen
    milliseconds detecting_until_{0};  // the hardware detection (Next greyed on the Analyzing page) runs until then
    milliseconds preparing_until_{0};  // Setup's "preparing the Setup Wizard" box over its navy backdrop, before the License page
    unsigned looks_ = 0;
    bool fix_in_ = false;
    bool reset_ = false;
    bool enter_for_question_ = false;  // Windows' last question answered
    bool back_in_dos_ = false;         // Setup quit to DOS in the wizard (Ends::DetectionQuits)
    bool warning_ = false;             // a box in front of the wizard (Ends::DetectionWarns)
    bool faulted_ = false;             // Windows' Application Error box (Ends::DetectionFaults)

    void go(Phase p) {
        phase_ = p;
        since_ = now_;
        page_ = 0;
    }
    milliseconds in_phase() const { return now_ - since_; }
    void advance(milliseconds t) {
        now_ += t;
        if (phase_ == Phase::SetupDos && in_phase() > std::chrono::seconds(30)) go(Phase::Wizard);
        if (phase_ == Phase::Copy && ends_ != Ends::CopyNeverEnds && in_phase() > std::chrono::seconds(900)) go(Phase::Finish);
        // (Setup's own floppy boots again and waits at its prompt until the machine is reset)
        if (phase_ == Phase::Restart && in_phase() > std::chrono::seconds(reset_ ? 20 : 35) && (ends_ != Ends::SetupFloppyAgain || reset_)) go(Phase::Fix);
    }
    void press(std::string_view k) {
        switch (phase_) {
        case Phase::Wizard:
            // Welcome 0, License 1, Setup Wizard 2, Directory 3, Options 4, Product ID 5, User 6, Analyzing 7, Components 8, Startup Disk 9,
            // Start Copying 10. (Typed characters, and Alt-N's "No" on the Startup Disk page, leave the page where it is; a key while the
            // detection runs goes nowhere.)
            if (now_ < detecting_until_) break;
            if (ends_ == Ends::WizardStops && page_ == 2) break;   // (the Setup Wizard page never goes on)
            if (k == "ret" || k == "alt-y") ++page_;
            if (page_ == 8 && k == "ret") detecting_until_ = now_ + std::chrono::seconds(120);
            if (page_ == 8 && ends_ == Ends::DetectionQuits) back_in_dos_ = true;   // (Setup quits to its DOS prompt in the detection)
            if (page_ == 8 && ends_ == Ends::DetectionWarns) warning_ = true;   // (Setup's "Setup Detection Warning" box, waiting)
            if (page_ == 8 && ends_ == Ends::DetectionFaults) faulted_ = true;      // (SUWIN's General Protection Fault in the detection)
            if (page_ == 1 && k == "ret") preparing_until_ = now_ + std::chrono::seconds(5);
            if (page_ == 11) go(Phase::Copy);
            break;
        case Phase::Finish:
            if (k == "ret") go(ends_ == Ends::FloppyBox ? Phase::Box : ends_ == Ends::PreApplied ? Phase::Windows : Phase::Restart);   // (Setup asks for the floppy disk out first)
            break;
        case Phase::Box:
            if (k == "ret") go(Phase::Restart);
            break;
        case Phase::Fix:
            if (page_ < 3 && ((page_ == 1) == (k == "n"))) ++page_;      // logo, README question, start
            else if (page_ == 4 && k == "spc") go(Phase::Windows);       // "press any key to restart"
            break;
        case Phase::Windows:
            if ((k == "ret" || k == "esc") && page_ == 1) enter_for_question_ = true;
            break;
        default: break;
        }
    }
    Picture screen() {
        switch (phase_) {
        case Phase::SetupDos: return text_screen(3, std::nullopt);
        case Phase::Wizard:
            if (back_in_dos_) return text_screen(2, Rgb{170, 170, 170});
            if (faulted_) return fault_over(wizard_page(7, false));   // (the wizard's title bar stays navy)
            if (warning_) {
                Picture p = wizard_page(7, false);
                paint(p, 40, 70, 600, 78, kWhite);   // (the wizard's title bar white: the box is in front)
                paint(p, 150, 120, 490, 300, kGrey);
                return p;
            }
            if (page_ == 0) return in_phase() < std::chrono::seconds(60) ? welcome() : page(0);
            // (the backdrop's navy has runs as long as the Application Error box's frame: no fault before the wizard)
            if (page_ == 1 && now_ < preparing_until_) return solid(640, 480, Rgb{0, 0, 168});
            if (page_ == 1) return solid(640, 480, kGrey);   // the License page: its grey at the three points
            if (now_ < detecting_until_) return wizard_page(7, false);
            return wizard_page(page_, true);
        case Phase::Copy:
            if (ends_ == Ends::CopyFaults && in_phase() > std::chrono::seconds(30)) return fault_over(page(3));
            if (ends_ == Ends::CopyQuits && in_phase() > std::chrono::seconds(30)) return text_screen(1, std::nullopt);
            if (ends_ == Ends::CopyStands) return copying(54);   // (a busy machine: the same picture until the copy is done)
            return page(looks_);   // the bar moves with every look
        case Phase::Finish: return with_print(page(3), kFinishPrint);
        case Phase::Box: return page(9);
        case Phase::Restart:
            if (in_phase() < std::chrono::seconds(8)) return solid(640, 480, kBlack);
            return text_screen(2, ends_ == Ends::SetupFloppyAgain && !reset_ ? std::optional<Rgb>(Rgb{170, 170, 170}) : std::nullopt);
        case Phase::Fix:
            if (page_ < 3) return text_screen(4 + 2 * page_, Rgb{170, 0, 0});
            if (page_ == 3) {
                if (in_phase() < std::chrono::seconds(60)) return text_screen(5 + looks_ % 7, Rgb{170, 170, 170});   // the files being copied
                if (ends_ == Ends::FixError) return text_screen(10, kYellow);
                page_ = 4;
            }
            return text_screen(12, kGreen);
        case Phase::Windows:
            if (ends_ == Ends::StaysDos) return text_screen(6, Rgb{170, 170, 170});
            if (ends_ == Ends::WindowsErrorBox) return welcome_error_box();
            if (in_phase() < std::chrono::seconds(30)) return text_screen(1, std::nullopt);
            if (!enter_for_question_) {
                page_ = 1;
                return page(40);   // a question that waits for Enter (the time zone)
            }
            if (in_phase() < std::chrono::seconds(400)) return page(looks_);
            return desktop();
        }
        return solid(640, 480, kBlack);
    }
    static Picture fault_over(Picture p) {   // (the system-modal box, with its navy frame)
        paint(p, 92, 160, 548, 320, Rgb{255, 255, 255});
        paint(p, 92, 160, 548, 166, Rgb{0, 0, 168});
        paint(p, 92, 160, 98, 320, Rgb{0, 0, 168});
        paint(p, 542, 160, 548, 320, Rgb{0, 0, 168});
        return p;
    }
    static Picture welcome_error_box() {
        Picture p = solid(640, 480, kWhite);
        return p;
    }
};

// What the first full install typed through the wizard, key by key: Enter and Alt-Y through the pages, the product identification (three
// groups), the name, Alt-N on the startup disk, the last Enter on Start Copying.
// What the first full install typed through the wizard, key by key: Enter and Alt-Y through the pages, the product identification (three
// groups), the name, Alt-N on the startup disk, the last Enter on Start Copying.
const std::vector<std::string> kWizardKeys = {"ret", "alt-y", "ret", "ret", "ret", "3", "4", "6", "9", "8", "0", "0", "3", "9", "6", "8", "2",
                                              "7", "2", "1", "3", "5", "ret", "shift-l", "o", "g", "a", "n", "ret", "ret", "ret", "alt-n", "ret", "ret"};

}  // namespace

CB_TEST("verify.gate16.install16.words", [] {
    CB_CHECK_EQ(word(Verdict::Pass), "PASS");
    CB_CHECK_EQ(word(Verdict::FailFix), "FAIL(fix95cpu)");
    CB_CHECK_EQ(word(Verdict::FailStuck), "FAIL(stuck)");
    CB_CHECK_EQ(word(Verdict::Slow), "SLOW");
});

CB_TEST("verify.gate16.install16.the_desktop_is_teal_with_a_taskbar", [] {
    CB_CHECK(is_desktop(desktop()));
    Picture real = solid(640, 480, Rgb{87, 168, 168});          // (the desktop as the real machine shows it)
    paint(real, 0, 452, 640, 480, kGrey);
    CB_CHECK(is_desktop(real));
    CB_CHECK(!is_desktop(solid(640, 480, kTeal)));            // (Windows' own teal before the shell: no taskbar)
    CB_CHECK(!is_desktop(page(3)));                            // (a wizard page)
    CB_CHECK(!is_desktop(solid(720, 400, kTeal)));             // (a text screen is never the desktop)
    Picture partly = desktop();
    paint(partly, 0, 0, 640, 400, kGrey);                      // (a window over most of it)
    CB_CHECK(!is_desktop(partly));
});

CB_TEST("verify.gate16.install16.fault_box", [] {
    const Rgb navy{0, 0, 168};
    Picture fault = solid(640, 480, kGrey);
    paint(fault, 92, 160, 548, 320, Rgb{255, 255, 255});       // (the box's white inside)
    paint(fault, 92, 160, 548, 166, navy);                     // (the system-modal frame: top edge, then the sides)
    paint(fault, 92, 160, 98, 320, navy);
    paint(fault, 542, 160, 548, 320, navy);
    CB_CHECK(is_fault_box(fault));
    Picture message = solid(640, 480, kGrey);
    paint(message, 92, 160, 548, 162, Rgb{255, 255, 255});     // (a message box: no navy frame)
    paint(message, 120, 165, 520, 185, navy);                  // (and its dark-blue title bar)
    CB_CHECK(!is_fault_box(message));
    CB_CHECK(!is_fault_box(solid(720, 400, navy)));            // (a text screen)
    Picture backdrop = solid(640, 480, kGrey);
    paint(backdrop, 0, 0, 38, 480, navy);                      // (Setup's backdrop beside the wizard: navy columns, grey beside them)
    CB_CHECK(!is_fault_box(backdrop));
});

CB_TEST("verify.gate16.install16.text_colours", [] {
    CB_CHECK(has_text_colour(text_screen(12, kGreen), TextColour::BrightGreen));
    CB_CHECK(!has_text_colour(text_screen(12, kGreen), TextColour::BrightYellow));
    CB_CHECK(has_text_colour(text_screen(12, kYellow), TextColour::BrightYellow));
    CB_CHECK(!has_text_colour(text_screen(12, Rgb{170, 0, 0}), TextColour::BrightGreen));
    CB_CHECK(!has_text_colour(solid(640, 480, kGreen), TextColour::BrightGreen));   // (not a text screen)
});

CB_TEST("verify.gate16.install16.changed_share", [] {
    CB_CHECK_EQ(changed_share(page(3), page(3)), 0.0);
    CB_CHECK(changed_share(page(3), page(20)) > 0.003);
    CB_CHECK_EQ(changed_share(page(3), text_screen(2, std::nullopt)), 1.0);   // (two sizes)
});

CB_TEST("verify.gate16.install16.the_install_reaches_the_desktop", [] {
    FakeSetup machine(FakeSetup::Ends::Desktop);
    const Outcome o = drive(machine, "fix95cpu.ima");
    CB_CHECK_EQ(std::string(word(o.verdict)), "PASS");
    CB_CHECK_EQ(o.stage, "windows");
    // the wizard's keys, as the first full install pressed them; then Finish, FIX95CPU's three keys (any, N, any), the key that restarts
    // it, and the Enter of Windows' last question
    std::vector<std::string> expected = kWizardKeys;
    for (const char* k : {"ret", "spc", "n", "spc", "spc", "esc"}) expected.emplace_back(k);
    const auto joined = [](const std::vector<std::string>& v) { std::string t; for (const std::string& k : v) t += k + " "; return t; };
    CB_CHECK_EQ(joined(machine.keys), joined(expected));
    // FIX95CPU's disk goes in before Finish and comes out before the restart; the machine boots from the hard disk
    CB_CHECK_EQ(machine.commands.size(), std::size_t{4});
    CB_CHECK(machine.commands[0].rfind("change floppy0 fix95cpu.ima", 0) == 0);
    CB_CHECK_EQ(machine.commands[1], "ask info block");   // (the disk is in when the machine says so)
    CB_CHECK_EQ(machine.commands[2], "boot_set c");
    CB_CHECK_EQ(machine.commands[3], "eject floppy0");    // (no reset: the machine booted FIX95CPU's disk by itself)
    // every stage is kept for whoever looks, the desktop last
    CB_CHECK(std::find(machine.kept.begin(), machine.kept.end(), "copy") != machine.kept.end());
    CB_CHECK(std::find(machine.kept.begin(), machine.kept.end(), "fix95cpu") != machine.kept.end());
    CB_CHECK_EQ(machine.kept.back(), "desktop");
    CB_CHECK(o.log.size() >= 5);
});

CB_TEST("verify.gate16.install16.preapplied_files_skip_the_fix95cpu_stage", [] {
    FakeSetup machine(FakeSetup::Ends::PreApplied);
    Timing timing;
    timing.fix_preapplied = true;
    const Outcome o = drive(machine, "fix95cpu.ima", timing);
    CB_CHECK_EQ(std::string(word(o.verdict)), "PASS");
    // the wizard's keys, Finish, and the Enter of Windows' last question: FIX95CPU's keys and the restart key are not pressed
    std::vector<std::string> expected = kWizardKeys;
    for (const char* k : {"ret", "esc"}) expected.emplace_back(k);
    const auto joined = [](const std::vector<std::string>& v) { std::string t; for (const std::string& k : v) t += k + " "; return t; };
    CB_CHECK_EQ(joined(machine.keys), joined(expected));
    // no FIX95CPU disk goes in; Setup's own floppy comes out and the machine boots the hard disk
    CB_CHECK_EQ(machine.commands.size(), std::size_t{2});
    CB_CHECK_EQ(machine.commands[0], "eject floppy0");
    CB_CHECK_EQ(machine.commands[1], "boot_set c");
    CB_CHECK(std::find(machine.kept.begin(), machine.kept.end(), "fix95cpu") == machine.kept.end());
    CB_CHECK_EQ(machine.kept.back(), "desktop");
});

CB_TEST("verify.gate16.install16.the_patch_that_fails_fails_the_run", [] {
    FakeSetup machine(FakeSetup::Ends::FixError);
    const Outcome o = drive(machine, "fix95cpu.ima");
    CB_CHECK_EQ(std::string(word(o.verdict)), "FAIL(fix95cpu)");
    CB_CHECK_EQ(o.stage, "fix95cpu");
    CB_CHECK(std::find(machine.commands.begin(), machine.commands.end(), "eject floppy0") == machine.commands.end());   // (the disk stays)
});

CB_TEST("verify.gate16.install16.windows_that_stays_in_dos_fails", [] {
    FakeSetup machine(FakeSetup::Ends::StaysDos);
    const Outcome o = drive(machine, "fix95cpu.ima");
    CB_CHECK_EQ(std::string(word(o.verdict)), "FAIL(dos)");
    CB_CHECK_EQ(o.stage, "windows");
});

CB_TEST("verify.gate16.install16.an_error_box_in_windows_fails", [] {
    FakeSetup machine(FakeSetup::Ends::WindowsErrorBox);
    const Outcome o = drive(machine, "fix95cpu.ima");
    CB_CHECK_EQ(std::string(word(o.verdict)), "FAIL(error box)");
});

CB_TEST("verify.gate16.install16.a_fault_box_during_the_copy_fails_at_once", [] {
    FakeSetup machine(FakeSetup::Ends::CopyFaults);
    const Outcome o = drive(machine, "fix95cpu.ima");
    CB_CHECK_EQ(std::string(word(o.verdict)), "FAIL(error box)");
    CB_CHECK_EQ(o.stage, "copy");
    CB_CHECK(std::find(machine.kept.begin(), machine.kept.end(), "copy-box") != machine.kept.end());
    CB_CHECK(machine.commands.empty());   // (no Finish, no disk)
});

CB_TEST("verify.gate16.install16.setup_back_in_dos_during_the_copy_is_not_its_end", [] {
    FakeSetup machine(FakeSetup::Ends::CopyQuits);
    const Outcome o = drive(machine, "fix95cpu.ima");
    CB_CHECK_EQ(std::string(word(o.verdict)), "FAIL(stuck)");
    CB_CHECK_EQ(o.stage, "copy");
    CB_CHECK(machine.commands.empty());   // (no Finish, no disk)
});

CB_TEST("verify.gate16.install16.a_copy_that_never_ends_times_out", [] {
    FakeSetup machine(FakeSetup::Ends::CopyNeverEnds);
    Timing timing;
    timing.copy_at_most = std::chrono::seconds(30 * 60);
    const Outcome o = drive(machine, "fix95cpu.ima", timing);
    CB_CHECK_EQ(std::string(word(o.verdict)), "FAIL(timeout)");
    CB_CHECK_EQ(o.stage, "copy");
    CB_CHECK(machine.commands.empty());   // (Finish was never reached: the floppy was not touched)
});

CB_TEST("verify.gate16.install16.a_copy_that_stands_still_is_waited_for", [] {
    for (const bool recognise : {true, false}) {
        FakeSetup machine(FakeSetup::Ends::CopyStands);
        Timing timing;
        timing.recognise = recognise;
        CB_CHECK_EQ(std::string(word(drive(machine, "fix95cpu.ima", timing).verdict)), "PASS");
    }
    for (const unsigned percent : {0u, 7u, 54u, 100u}) CB_CHECK(is_copying(copying(percent)));
    CB_CHECK(!is_copying(page(3)));
    CB_CHECK(!is_copying(with_print(page(3), kFinishPrint)));
    CB_CHECK(!is_copying(solid(640, 480, Rgb{0, 0, 168})));
    CB_CHECK(!is_copying(text_screen(3, std::nullopt)));
});

CB_TEST("verify.gate16.install16.the_floppy_disk_box_is_answered_ok", [] {
    FakeSetup machine(FakeSetup::Ends::FloppyBox);
    const Outcome o = drive(machine, "fix95cpu.ima");
    CB_CHECK_EQ(std::string(word(o.verdict)), "PASS");
    CB_CHECK(std::find(machine.kept.begin(), machine.kept.end(), "finish-box") != machine.kept.end());
});

CB_TEST("verify.gate16.install16.the_copy_from_box_has_its_path_selected", [] {
    Picture box = solid(640, 480, Rgb{0, 0, 255});   // (the desktop pattern bright blue is not the selection)
    CB_CHECK(!is_copy_from_box(box));
    paint(box, 130, 258, 325, 272, Rgb{0, 0, 168});
    CB_CHECK(is_copy_from_box(box));
    CB_CHECK(!is_copy_from_box(page(3)));
});

CB_TEST("verify.gate16.install16.setups_own_floppy_booting_again_is_swapped_and_reset", [] {
    FakeSetup machine(FakeSetup::Ends::SetupFloppyAgain);
    const Outcome o = drive(machine, "fix95cpu.ima");
    CB_CHECK_EQ(std::string(word(o.verdict)), "PASS");
    const auto reset = std::find(machine.commands.begin(), machine.commands.end(), "system_reset");
    CB_CHECK(reset != machine.commands.end());
    // the disk is put in again, and found in, before the reset (change, ask), and the reset is not the first thing done
    CB_CHECK(reset - machine.commands.begin() >= 4);
});

CB_TEST("verify.gate16.install16.pages_are_known_by_their_text", [] {
    CB_CHECK(is_finish_page(with_print(page(3), kFinishPrint)));
    CB_CHECK(!is_finish_page(page(3)));                   // the grey page without its heading
    CB_CHECK(!is_finish_page(welcome()));
    CB_CHECK(!is_finish_page(desktop()));
    CB_CHECK(!is_finish_page(text_screen(5, std::nullopt)));
    for (const PagePrint* print : {&kTimeZonePrint, &kPrinterPrint, &kRestartPrint}) {
        CB_CHECK(is_known_question(with_print(solid(640, 480, kGrey), *print)));
        CB_CHECK(!is_finish_page(with_print(solid(640, 480, kGrey), *print)));
    }
    CB_CHECK(!is_known_question(page(40)));
    CB_CHECK(!is_known_question(with_print(page(3), kFinishPrint)));
});

// The recognising wait gives the verdict the fixed waits give, on every ending the machine can have -- the same stage, the same keys -- and
// gets there sooner when the screens are the real ones.
CB_TEST("verify.gate16.install16.recognising_screens_changes_the_time_not_the_verdict", [] {
    using Ends = FakeSetup::Ends;
    for (const Ends ends : {Ends::Desktop, Ends::FloppyBox, Ends::SetupFloppyAgain, Ends::FixError, Ends::StaysDos, Ends::WindowsErrorBox,
                            Ends::CopyNeverEnds}) {
        Timing slow, fast;
        slow.recognise = false;
        slow.copy_at_most = fast.copy_at_most = std::chrono::seconds(30 * 60);
        FakeSetup a(ends), b(ends);
        const Outcome oa = drive(a, "fix95cpu.ima", slow);
        const Outcome ob = drive(b, "fix95cpu.ima", fast);
        CB_CHECK_EQ(std::string(word(ob.verdict)), std::string(word(oa.verdict)));
        CB_CHECK_EQ(ob.stage, oa.stage);
        CB_CHECK(b.clock() <= a.clock());
        if (ends == Ends::Desktop) {
            CB_CHECK(b.clock() + std::chrono::minutes(5) < a.clock());
            // the same keys, in the same order (the wizard's pages, Finish, FIX95CPU's disk, the question)
            CB_CHECK_EQ(b.keys.size(), a.keys.size());
            for (std::size_t i = 0; i < a.keys.size() && i < b.keys.size(); ++i) CB_CHECK_EQ(b.keys[i], a.keys[i]);
        }
    }
});

// A wizard page takes a key when the wizard is the active window and Next is enabled; a page is another when its heading is.
CB_TEST("verify.gate16.install16.a_wizard_page_is_ready_and_known_by_its_heading", [] {
    CB_CHECK(is_wizard_page_ready(wizard_page(3, true)));
    CB_CHECK(!is_wizard_page_ready(wizard_page(3, false)));        // (Next greyed: the detection runs)
    Picture preparing = wizard_page(3, true);                      // ("Preparing Directory" at 0%: Next still enabled, Cancel the default)
    paint(preparing, 498, 383, 586, 384, kBlack);
    CB_CHECK(!is_wizard_page_ready(preparing));
    Picture behind_a_box = wizard_page(3, true);
    paint(behind_a_box, 40, 70, 600, 78, kWhite);                   // (the wizard's title bar white: a box is in front)
    CB_CHECK(!is_wizard_page_ready(behind_a_box));
    CB_CHECK(!is_wizard_page_ready(solid(640, 480, kGrey)));
    CB_CHECK(!is_wizard_page_ready(text_screen(3, std::nullopt)));
    CB_CHECK(same_heading(wizard_page(7, true), wizard_page(7, false)));
    CB_CHECK(!same_heading(wizard_page(7, false), wizard_page(8, true)));
    CB_CHECK(!same_heading(wizard_page(7, true), text_screen(3, std::nullopt)));
});

// The keys go where the fixed waits sent them, and the detection is waited out by the screen: no key is lost while Next is grey (the fake drops one).
CB_TEST("verify.gate16.install16.the_wizard_waits_for_each_page", [] {
    FakeSetup machine(FakeSetup::Ends::Desktop);
    const Outcome o = drive(machine, "fix95cpu.ima");
    CB_CHECK_EQ(std::string(word(o.verdict)), "PASS");
    for (const std::string& line : o.log) CB_CHECK(line.find("not recognised") == std::string::npos);
});

// Timing::wizard_pages: the run ends at that page of the wizard with PASS, or at the first page that does not come with FAIL(stuck).
CB_TEST("verify.gate16.install16.the_run_can_end_at_a_page_of_the_wizard", [] {
    Timing t;
    t.wizard_pages = 3;   // License 1, Setup Wizard 2, Choose Directory 3
    FakeSetup machine(FakeSetup::Ends::Desktop);
    const Outcome o = drive(machine, "fix95cpu.ima", t);
    CB_CHECK_EQ(std::string(word(o.verdict)), "PASS");
    CB_CHECK_EQ(o.stage, "wizard");
    CB_CHECK(machine.keys == (std::vector<std::string>{"ret", "alt-y", "ret"}));
    CB_CHECK(o.log.back().find("page 3 of the wizard (after the Setup Wizard page)") != std::string::npos);
    CB_CHECK(machine.commands.empty());   // (no floppy, no copy)

    FakeSetup stops(FakeSetup::Ends::WizardStops);
    t.wizard_pages = 5;
    const Outcome f = drive(stops, "fix95cpu.ima", t);
    CB_CHECK_EQ(std::string(word(f.verdict)), "FAIL(stuck)");
    CB_CHECK_EQ(f.stage, "wizard");
    CB_CHECK(f.log.back().find("page 3 (the page after the Setup Wizard page) did not come") != std::string::npos);
});

// Setup gone back to DOS in the wizard, waiting on a box in front of it, or faulted (SUWIN in the hardware detection), ends the wait at once, not at the page's limit (ten minutes).
CB_TEST("verify.gate16.install16.setup_back_in_dos_or_waiting_on_a_box_in_the_wizard_fails_at_once", [] {
    Timing t;
    t.wizard_pages = 8;   // the page after Analyzing Your Computer
    FakeSetup machine(FakeSetup::Ends::DetectionQuits);
    const Outcome o = drive(machine, "fix95cpu.ima", t);
    CB_CHECK_EQ(std::string(word(o.verdict)), "FAIL(stuck)");
    CB_CHECK_EQ(o.stage, "wizard");
    CB_CHECK(std::any_of(o.log.begin(), o.log.end(),
                         [](const std::string& l) { return l.find("went back to DOS after Analyzing Your Computer") != std::string::npos; }));
    CB_CHECK(machine.clock() < std::chrono::minutes(5));

    FakeSetup warns(FakeSetup::Ends::DetectionWarns);
    const Outcome w = drive(warns, "fix95cpu.ima", t);
    CB_CHECK_EQ(std::string(word(w.verdict)), "FAIL(stuck)");
    CB_CHECK(std::any_of(w.log.begin(), w.log.end(),
                         [](const std::string& l) { return l.find("a box in front of the wizard after Analyzing Your Computer") != std::string::npos; }));
    CB_CHECK(warns.clock() < std::chrono::minutes(5));
    FakeSetup faults(FakeSetup::Ends::DetectionFaults);
    const Outcome g = drive(faults, "fix95cpu.ima", t);
    CB_CHECK_EQ(std::string(word(g.verdict)), "FAIL(stuck)");
    CB_CHECK(std::any_of(g.log.begin(), g.log.end(),
                         [](const std::string& l) { return l.find("an Application Error box after Analyzing Your Computer") != std::string::npos; }));
    CB_CHECK(faults.clock() < std::chrono::minutes(5));
    // a whole install, not one asked to end at a page: over too, when Setup is (the keys went on to the DOS prompt, and the copy was said to be done)
    for (const FakeSetup::Ends ends : {FakeSetup::Ends::DetectionQuits, FakeSetup::Ends::DetectionFaults}) {
        FakeSetup over(ends);
        const Outcome whole = drive(over, "fix95cpu.ima", Timing{});
        CB_CHECK_EQ(std::string(word(whole.verdict)), "FAIL(stuck)");
        CB_CHECK_EQ(whole.stage, "wizard");
        CB_CHECK(over.clock() < std::chrono::minutes(5));
    }
    CB_CHECK(!is_box_over_wizard(wizard_page(3, true)));
    CB_CHECK(!is_box_over_wizard(text_screen(3, std::nullopt)));
});

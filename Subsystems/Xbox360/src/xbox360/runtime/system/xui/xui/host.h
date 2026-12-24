#pragma once

// What the XUI library (Shared/runtime/xui, the console's system UI: XUI packages and scenes, the Guide, popups,
// virtual keyboard, achievements) needs from the runtime that builds it:
// - "log.h" on the include path with Log(fmt, ...) and Fatal(fmt, ...) (std::format style), as both runtimes have;
// - the functions below, defined once in the runtime.

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string_view>

namespace xui
{
    class Element;
}

namespace xui::host
{
    // The console's clock format (XCONFIG retail flag 8): the Guide's clock shows 24-hour time when true.
    bool TwentyFourHourClock();

    // A UI sound to play: an XuiSoundXAudio element's File (XUI plays it when a timeline sets File to a new,
    // non-empty path: _SetFile -> XuiSoundSetDirty -> the sound's timer -> Play, State's default being Play; dash
    // 0x921DBB40 / 0x92204B48). `data` is the whole file from its system UI package (a RIFF wave, format 0x165
    // XMAWAVEFORMAT in every 17559 package); it stays valid while the Assets live, so a player may key a cache on it.
    struct Sound
    {
        const uint8_t* data;
        size_t size;
        std::string_view name;  // the locator as the scene names it ("sharedres://btn_Focus.xma"), for logs
        float volumeDb;         // the element's Volume (dB; 0 = as recorded, hudbkgnd's GuideSound is -18)
        const void* source;     // the element (XUI retires its previous voice, which plays on: dash 0x921DC0C8)
    };
    // Optional, unlike the functions above: the runtime installs a player (any thread may call it, from the UI
    // threads that advance timelines). Without one, sounds are silent.
    using SoundPlayer = void (*)(const Sound& sound);
    void SetSoundPlayer(SoundPlayer player);

    // An XACT cue to play: an XuiSoundXACT element's Cue (XuiSoundXACTElement::_SetCue, dash 0x921DCE40: a Cue that
    // differs from the current one is stored and the sound marked dirty, XuiSoundSetDirty, so its timer plays it as an
    // XuiSoundXAudio's File). The banks are the element's SoundBank / WaveBank locators (the dash's
    // "common://dash.xsb" / "common://dash.xwb"), relative to `basePackage`.
    struct Cue
    {
        std::string_view soundBank, waveBank, basePackage, cue;
        const void* source;     // the element
    };
    // Optional, like the sound player: without one, XACT cues are silent (as before #46).
    using CuePlayer = void (*)(const Cue& cue);
    void SetCuePlayer(CuePlayer player);

    // A control's visual discarded (Element::DiscardResources, XuiControl's XM 0x28 with flag 0x10: FUN_921ECC48) and
    // made again on its next render. Optional: a runtime that keeps handles into visuals forgets them in `discarding`
    // (the visual is freed after it returns) and may take out what a presenter hosts (a scene shown through a
    // presenter's data association stays the control's: the console detaches it, then hosts it again); `remade` runs
    // once the new visual is made.
    using VisualHook = void (*)(Element* control, Element* visual);
    void SetVisualHooks(VisualHook discarding, VisualHook remade);

    // The time the HUD's clock shows (std::time's seconds, shown in local time). Optional: a runtime whose scripted runs
    // must draw the same frames every time installs a fixed one; without one, std::time.
    using WallClock = std::time_t (*)();
    void SetWallClock(WallClock clock);
}

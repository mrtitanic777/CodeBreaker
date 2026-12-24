#pragma once

// The virtual keyboard's keys: KeyboardBase.xur's KeysGroup (Key.<row>_<col> 0_0 .. 4_9, Key.Left / Right / Prev /
// Next / Caps / OK / BS / Spc) and its edit XuiEdit1, driven as vk.xex drives them (17559; Native analysis/vk_all_ann.c)
// and as the embedded keyboard of the account titles does (Title.NewLiveSignup's KeyboardControl, keyboardhelper.cpp
// 0x9213C7F8 / the class at 0x921C3980: the same code with its own scene). The Guide's keyboard (system_ui's
// ShowKeyboard) and the embedded one (an app's VK.ShowDashKeyboard) each keep one.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace xui
{
    class Assets;
    class Element;

    enum class KeyboardAction { kNone, kDone, kCancel };

    struct VirtualKeyboard
    {
        Element* group = nullptr;        // KeysGroup
        Element* edit = nullptr;         // XuiEdit1
        Element* focus = nullptr;
        int mode = 0;                    // kLayouts index: alphabet, symbols, accents
        bool caps = false;
        bool gamertag = false;           // gamertag characters only (VKBD_LATIN_GAMERTAG)
        bool highlight = false;          // the text highlighted (flag 0x20000000; vk.xex +0x20C == 0)
        bool subscription = false;       // VKBD_LATIN_SUBSCRIPTION (0x100): a prepaid code's characters
        bool password = false;           // VKBD_LATIN_PASSWORD (0x80): shown as bullets
        std::u16string text;
        size_t cursor = 0;
        size_t maxLength = 0;
        std::vector<Element*> pressed;   // keys playing a press without the focus
        // vk.xex 1888 ... 9199's Keyboard.xur: one fixed grid of keys (Key.A ... Key._, each its character as its
        // text) in the scene itself, which is the group; Caps changes the letters' case.
        bool legacy = false;

        // The assets the edit's text is measured with; the keyboard's strings (vk's strings.xus order: 0 Accents,
        // 1 Alphabet, 2 Backspace, 3 Caps, 18 Done, 54 Left, 55 Right, 65 Space, 66 Symbols) or the fallback;
        // `changed` when something shown changed.
        Assets* assets = nullptr;
        std::function<std::u16string(size_t index, const char16_t* fallback)> strings;
        std::function<void()> changed;

        // The keys' texts, states and the bottom bar for the page and modes, then the edit.
        void Refresh();
        void RefreshEdit();
        void Focus(Element* key, bool initial);
        // Controller buttons newly pressed (input.h's UI bits): navigation, A on the focus, the side keys' buttons.
        KeyboardAction Press(uint16_t pressed);
        // A PC keyboard's character at the cursor ('\b' deletes the one before it); the focus goes to its key.
        void TypeChar(char16_t c);
        // Each frame: the caret blinks, pressed keys go back to their state.
        void Tick();

    private:
        void Navigate(const char* direction);
        void EndHighlight(bool replace);
        void Type(char16_t c);
        void PressKey(Element* key, KeyboardAction& action);
        std::u16string String(size_t index, const char16_t* fallback) const;
        void Changed() const;
    };
}

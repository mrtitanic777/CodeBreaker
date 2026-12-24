#include "xui/keyboard.h"

#include "xui/assets.h"
#include "xui/element.h"
#include "log.h"

#include <algorithm>
#include <cwctype>
#include <format>

namespace xui
{
    namespace
    {
        std::string Utf8(const std::u16string& text)
        {
            std::string out;
            for (size_t i = 0; i < text.size(); i++)
            {
                uint32_t c = text[i];
                if (c >= 0xD800 && c < 0xDC00 && i + 1 < text.size())
                    c = 0x10000 + ((c - 0xD800) << 10) + (text[++i] - 0xDC00);
                if (c < 0x80)
                    out += char(c);
                else if (c < 0x800)
                    out += { char(0xC0 | c >> 6), char(0x80 | (c & 0x3F)) };
                else if (c < 0x10000)
                    out += { char(0xE0 | c >> 12), char(0x80 | ((c >> 6) & 0x3F)), char(0x80 | (c & 0x3F)) };
                else
                    out += { char(0xF0 | c >> 18), char(0x80 | ((c >> 12) & 0x3F)), char(0x80 | ((c >> 6) & 0x3F)),
                             char(0x80 | (c & 0x3F)) };
            }
            return out;
        }

        // XuiTextElementSetText: a text element's Text property; a control's text.
        void SetText(Element* e, const std::u16string& text)
        {
            if (!e)
                return;
            if (e->ClassName() == "XuiText")
                e->SetString("Text", Utf8(text));
            else
                e->text = text;
        }

        void SetShow(Element* e, bool show)
        {
            if (e)
                e->SetBool("Show", show);
        }

        // vk.xex's Latin key layouts (17559, image offsets 0x1A88 / 0x1B10 / 0x1C20; Title.NewLiveSignup's
        // KeyboardControl the same at 0x920513B8 ...): the characters of keys 0_0..4_9 row by row (40 keys = rows
        // 0-3, 50 = rows 0-4), then the virtual keys of the side keys (VK_LEFT, VK_RIGHT, LT, RT, VK_RETURN,
        // VK_SPACE, VK_BACK and VK_CAPITAL, which the symbols layout lacks). U+00BD / U+00BE are VK_OEM_MINUS /
        // VK_OEM_PERIOD ('-' and '.' on the console's US layout, as the owner's capture shows); 0x80 in the symbols
        // layout is taken as the euro sign (cp1252 0x80).
        struct KeyLayout { const char16_t* keys; bool caps; };
        constexpr KeyLayout kLayouts[3] = {
            { u"1234567890qwertyuiopasdfghjkl½zxcvbnm_@¾", true },
            { u"1234567890,;:'\"!?¡¿%[]{}`$£«»#<>()\u0080¥¤~^\\|=*/+-@_&.", false },
            { u"1234567890àáâãäåñèéêëþçýì"
              u"íîïùúûòóôõðø×œæßÿ"
              u"ºª.üµš_ö", true },
        };

        char16_t KeyChar(char16_t c, bool caps)
        {
            if (c == 0x00BD)
                return u'-';
            if (c == 0x00BE)
                return u'.';
            if (c == 0x0080)
                return 0x20AC;
            if (!caps)
                return c;
            if ((c >= u'a' && c <= u'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7))
                return char16_t(c - 0x20);
            if (c == 0x0153)
                return 0x0152;
            if (c == 0x0161)
                return 0x0160;
            if (c == 0x00FF)
                return 0x0178;
            return c;
        }

        constexpr size_t kVkAccents = 0, kVkAlphabet = 1, kVkBackspace = 2, kVkCaps = 3, kVkDone = 18, kVkLeft = 54,
                         kVkRight = 55, kVkSpace = 65, kVkSymbols = 66;

        // A gamertag's characters: letters, digits and spaces.
        bool GamertagChar(char16_t c)
        {
            return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9') || c == u' ';
        }

        // A prepaid code's characters (VKBD_LATIN_SUBSCRIPTION): letters and digits. vk.xex upper-cases what is typed
        // (sub_917D6E28) with Caps Lock on (XamInputSetKeyLocks 0x80); the keys it greys are as the console's Redeem
        // Code capture shows them (account/redeem_code.png: - _ @ ., Symbols, Accents, Caps and Space). INFER: vk's
        // key-set table for the flag is not read.
        bool SubscriptionChar(char16_t c)
        {
            return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9');
        }

        char16_t SubscriptionUpper(char16_t c)
        {
            return c >= u'a' && c <= u'z' ? char16_t(c - 0x20) : c;
        }

        // The text as the edit shows a prepaid code (sub_917D4D18): a '-' before every fifth character.
        std::u16string SubscriptionShown(const std::u16string& text)
        {
            std::u16string out;
            for (size_t i = 0; i < text.size(); i++)
            {
                if (i != 0 && i % 5 == 0)
                    out += u'-';
                out += text[i];
            }
            return out;
        }

        // A key greyed (the skin's ...Disable states; not pressable) or not.
        void SetKeyEnabled(Element* key, bool enabled)
        {
            if (!key || key->enabled == enabled)
                return;
            key->enabled = enabled;
            key->PlayVisualState(key->focused ? (enabled ? "Focus" : "FocusDisable") : (enabled ? "Normal" : "NormalDisable"));
        }
    }

    std::u16string VirtualKeyboard::String(size_t index, const char16_t* fallback) const
    {
        return strings ? strings(index, fallback) : std::u16string(fallback);
    }

    void VirtualKeyboard::Changed() const
    {
        if (changed)
            changed();
    }

    void VirtualKeyboard::Refresh()
    {
        if (legacy)
        {
            for (const auto& key : group->Children())
                if (key->Id().size() == 5 && key->Id().starts_with("Key.") && key->text.size() == 1)
                {
                    const char16_t c = key->text[0];
                    if (c >= u'a' && c <= u'z' && caps)
                        key->text[0] = char16_t(c - 0x20);
                    else if (c >= u'A' && c <= u'Z' && !caps)
                        key->text[0] = char16_t(c + 0x20);
                }
            return RefreshEdit();
        }
        const KeyLayout& layout = kLayouts[mode];
        const std::u16string keys = layout.keys;
        for (int row = 0; row < 5; row++)
            for (int col = 0; col < 10; col++)
                if (Element* key = group->Find(std::format("Key.{}_{}", row, col)))
                {
                    const size_t i = size_t(row * 10 + col);
                    SetShow(key, i < keys.size());
                    key->text = i < keys.size() ? std::u16string(1, KeyChar(keys[i], caps && layout.caps)) : u"";
                    SetKeyEnabled(key, subscription ? !key->text.empty() && SubscriptionChar(key->text[0])
                                                    : !gamertag || (!key->text.empty() && GamertagChar(key->text[0])));
                }
        // A gamertag has no symbols or accents (owner's Patch Notes: greyed on the Add Friend keyboard); a prepaid code
        // neither.
        SetKeyEnabled(group->Find("Key.Prev"), !gamertag && !subscription);
        SetKeyEnabled(group->Find("Key.Next"), !gamertag && !subscription);
        SetText(group->Find("Key.Left"), String(kVkLeft, u"Left"));
        SetText(group->Find("Key.Right"), String(kVkRight, u"Right"));
        // The page's side-key texts (vk.xex 0x917D1558: alphabet Symbols / Accents, accents Alphabet / Symbols,
        // symbols Accents / Alphabet).
        SetText(group->Find("Key.Prev"), mode == 0 ? String(kVkSymbols, u"Symbols") :
                                         mode == 2 ? String(kVkAlphabet, u"Alphabet") :
                                                     String(kVkAccents, u"Accents"));
        SetText(group->Find("Key.Next"), mode == 0 ? String(kVkAccents, u"Accents") :
                                         mode == 2 ? String(kVkSymbols, u"Symbols") :
                                                     String(kVkAlphabet, u"Alphabet"));
        // The bottom bar by the page (vk.xex sub_917D71E0, Title.NewLiveSignup sub_921C28D8): with four rows of keys
        // (the alphabet) Backspace and Space each span the key columns 0 .. 4, Space from column 5; with five
        // (symbols, accents) columns 0 .. 3, Space from column 4. Both take the width from column 0's left to the
        // last column's right edge and that key's height; Space keeps its y, Backspace its place.
        if (Element* bs = group->Find("Key.BS"))
            if (Element* spc = group->Find("Key.Spc"))
            {
                const int last = mode != 0 ? 3 : 4;
                Element* first = group->Find("Key.0_0");
                Element* end = group->Find(std::format("Key.0_{}", last));
                Element* next = group->Find(std::format("Key.0_{}", last + 1));
                if (first && end && next)
                {
                    const float x0 = first->GetVector("Position", {}).x;
                    const float width = end->GetVector("Position", {}).x + end->Width() - x0;
                    bs->SetSize(width, end->Height());
                    spc->SetSize(width, end->Height());
                    spc->SetPosition(next->GetVector("Position", {}).x, spc->GetVector("Position", {}).y);
                }
            }
        SetText(group->Find("Key.Caps"), String(kVkCaps, u"Caps"));
        SetKeyEnabled(group->Find("Key.Caps"), layout.caps && !subscription);
        SetKeyEnabled(group->Find("Key.Spc"), !subscription);
        SetText(group->Find("Key.OK"), String(kVkDone, u"Done"));
        SetText(group->Find("Key.BS"), String(kVkBackspace, u"Backspace"));
        SetText(group->Find("Key.Spc"), String(kVkSpace, u"Space"));
        // sub_917D87A8's end: a focused key the page no longer shows hands the focus to its Left neighbour
        // (XuiControlGetNavigation(focus, left)). INFER: ours goes on left until a shown key (vk.xex takes one step).
        if (focus && !focus->Shown())
        {
            Element* at = focus;
            for (int step = 0; at && step < 12; step++)
            {
                const std::string next = at->GetString("NavLeft");
                at = next.empty() ? nullptr : group->Find(next);
                if (at && at->Shown())
                {
                    Focus(at, false);
                    break;
                }
            }
        }
        RefreshEdit();
    }

    void VirtualKeyboard::RefreshEdit()
    {
        // The edit shows the text (its presenter is bound to association 1) and the caret after the cursor's
        // character: scr_Edit places the caret control 4 units after the text's end (Text at x 6, Caret at x 10 with
        // no text); its visual draws the bar 4 units into it (owner: the bar sat on the letter).
        if (edit)
        {
            const std::u16string shown = subscription ? SubscriptionShown(text)
                                         : password   ? std::u16string(text.size(), u'•')
                                                      : text;
            edit->text = shown;
            edit->dataText[1] = shown;
            // vk.xex's highlight (0x917D... at its init: run 0..length, text 0xFF0F0F0F, brush 0x7F69A50F).
            if (highlight)
                edit->textFormat = { true, 0, text.size(), 0xFF0F0F0F, 0x7F69A50F };
            Element* presenter = edit->FindInVisual("Text");
            Element* caret = edit->FindInVisual("Caret");
            if (presenter && caret && assets)
            {
                const Vec3 p = presenter->GetVector("Position", {});
                const size_t at = subscription && cursor > 0 ? cursor + (cursor - 1) / 5 : cursor;
                const float x = p.x + float(presenter->MeasureText(*assets, shown.substr(0, at)));
                caret->SetPosition(x + 4, caret->GetVector("Position", {}).y);
            }
        }
        Changed();
    }

    void VirtualKeyboard::Focus(Element* key, bool initial)
    {
        if (!key || key == focus)
            return;
        if (focus)
        {
            focus->focused = false;
            focus->PlayVisualState(focus->enabled ? "KillFocus" : "NormalDisable");
        }
        focus = key;
        key->focused = true;
        key->PlayVisualState(initial ? "InitFocus" : key->enabled ? "Focus" : "FocusDisable");
        Changed();
    }

    // XUI navigation: the control named by the focused one's NavLeft/NavRight/NavUp/NavDown; a hidden target passes
    // the navigation on in the same direction.
    void VirtualKeyboard::Navigate(const char* direction)
    {
        Element* at = focus;
        // vk.xex's navigation (sub_917D72D0, 0x917D72D0) while the page has a fifth row of keys (symbols and accents:
        // f_244 == 0): Up from Key.0_4 / 0_8 / 0_9 goes to Space / JComma / JPeriod and Down from Key.4_4 / 4_8 / 4_9
        // likewise (BS ends at column 3, Space covers columns 4 to 7 there); Space's Up is Key.4_4 and its Down
        // Key.0_4. JComma and JPeriod are hidden in Latin, so the walk goes on from them by their own Up / Down
        // (Key.4_8 / 4_9, Key.0_8 / 0_9).
        const std::string dir = direction;
        if (!legacy && mode != 0 && focus && (dir == "NavUp" || dir == "NavDown"))
        {
            const bool up = dir == "NavUp";
            static const char* const kUp[][2] = { { "Key.0_4", "Key.Spc" }, { "Key.0_8", "Key.JComma" },
                                                  { "Key.0_9", "Key.JPeriod" }, { "Key.Spc", "Key.4_4" } };
            static const char* const kDown[][2] = { { "Key.4_4", "Key.Spc" }, { "Key.4_8", "Key.JComma" },
                                                    { "Key.4_9", "Key.JPeriod" }, { "Key.Spc", "Key.0_4" } };
            for (const auto& pair : up ? kUp : kDown)
                if (focus->Id() == pair[0])
                {
                    if (Element* target = group->Find(pair[1]))
                    {
                        at = target;
                        if (at->Shown())
                            return Focus(at, false);
                        for (int step = 0; at && step < 12; step++)
                        {
                            const std::string next = at->GetString(direction);
                            at = next.empty() ? nullptr : group->Find(next);
                            if (at && at->Shown())
                                return Focus(at, false);
                        }
                        return;
                    }
                }
        }
        for (int step = 0; at && step < 12; step++)
        {
            const std::string next = at->GetString(direction);
            at = next.empty() ? nullptr : group->Find(next);
            if (at && at->Shown())
                break;
        }
        if (at && at->Shown())
            Focus(at, false);
    }

    // vk.xex's highlight ends (+0x20C = 1, XuiEditSetTextFormatInfo(edit, 0, 0)): a cursor move keeps the text; a
    // character, Backspace or Delete deletes the highlighted text first (sub_917D6900 with its length).
    void VirtualKeyboard::EndHighlight(bool replace)
    {
        if (!highlight)
            return;
        highlight = false;
        if (replace)
        {
            text.clear();
            cursor = 0;
        }
        if (edit)
            edit->textFormat = {};
    }

    void VirtualKeyboard::Type(char16_t c)
    {
        EndHighlight(true);
        if (text.size() >= maxLength)
            return;
        if (subscription)
        {
            if (!SubscriptionChar(c))
                return;
            c = SubscriptionUpper(c);
        }
        text.insert(text.begin() + std::ptrdiff_t(cursor), c);
        cursor++;
    }

    void VirtualKeyboard::PressKey(Element* key, KeyboardAction& action)
    {
        if (!key || !key->enabled)
            return;
        // A key pressed through its controller button while another one has the focus plays NormalPress, then returns
        // to Normal; the focused key plays Press, then returns to Focus (its EndPress frame is the bright green:
        // owner's report, it stayed so).
        key->PlayVisualState(key->focused ? "Press" : "NormalPress");
        if (std::find(pressed.begin(), pressed.end(), key) == pressed.end())
            pressed.push_back(key);
        const std::string& id = key->Id();
        if (id == "Key.OK")
            action = KeyboardAction::kDone;
        else if (id == "Key.BS")
        {
            if (highlight)
                EndHighlight(true);
            else if (cursor > 0)
                text.erase(--cursor, 1);
        }
        else if (id == "Key.Spc")
            Type(u' ');
        else if (id == "Key.Left")
        {
            EndHighlight(false);
            cursor = cursor > 0 ? cursor - 1 : 0;
        }
        else if (id == "Key.Right")
        {
            EndHighlight(false);
            cursor = std::min(text.size(), cursor + 1);
        }
        // vk.xex's pages (sub_917D8AD0): Prev (LT) goes to page - 1, Next (RT) to page + 1 of the cycle alphabet,
        // accents, symbols (its page indexes 0, 1, 2); our modes are 0 / 2 / 1.
        else if (id == "Key.Prev" && !legacy)
            mode = mode == 0 ? 1 : mode == 2 ? 0 : 2;
        else if (id == "Key.Next" && !legacy)
            mode = mode == 0 ? 2 : mode == 2 ? 1 : 0;
        else if ((id == "Key.Prev" || id == "Key.Next") && legacy)
            Log("System UI: keyboard {}: the older keyboard's other key pages are not known yet", id);
        else if (id == "Key.Caps")
            caps = !caps;
        else if (!key->text.empty())
            Type(key->text[0]);
        Refresh();
        Log("System UI: keyboard {}: \"{}\" (cursor {})", id, Utf8(text), cursor);
    }

    KeyboardAction VirtualKeyboard::Press(uint16_t buttons)
    {
        KeyboardAction action = KeyboardAction::kNone;
        if (!group)
            return action;
        constexpr uint16_t kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kStart = 0x0010,
                           kBack = 0x0020, kLeftThumb = 0, kLeftShoulder = 0x0100, kRightShoulder = 0x0200,
                           kLeftTrigger = 0x0040, kRightTrigger = 0x0080, kA = 0x1000, kB = 0x2000, kX = 0x4000,
                           kY = 0x8000;
        if (buttons & (kB | kBack))
            return KeyboardAction::kCancel;
        if (buttons & kUp)
            Navigate("NavUp");
        if (buttons & kDown)
            Navigate("NavDown");
        if (buttons & kLeft)
            Navigate("NavLeft");
        if (buttons & kRight)
            Navigate("NavRight");
        if (buttons & kA)
            PressKey(focus, action);
        // The buttons the side keys show: X Backspace, Y Space, LB / RB the cursor, LT Symbols, RT Accents, the left
        // stick Caps, START Done.
        static const std::pair<uint16_t, const char*> kShortcuts[] = {
            { kX, "Key.BS" }, { kY, "Key.Spc" }, { kLeftShoulder, "Key.Left" }, { kRightShoulder, "Key.Right" },
            { kLeftTrigger, "Key.Prev" }, { kRightTrigger, "Key.Next" }, { kLeftThumb, "Key.Caps" },
            { kStart, "Key.OK" } };
        for (const auto& [button, id] : kShortcuts)
            if (buttons & button)
                PressKey(group->Find(id), action);
        return action;
    }

    void VirtualKeyboard::TypeChar(char16_t c)
    {
        if (!group)
            return;
        if (c == u'\b')
        {
            if (highlight)
                EndHighlight(true);
            else if (cursor > 0)
                text.erase(--cursor, 1);
        }
        else if (c >= 0x20 && c != 0x7F && (!gamertag || GamertagChar(c)) && (!subscription || SubscriptionChar(c)))
            Type(c);
        else
            return;
        Refresh();
        // Like a chatpad on the console: the focus jumps to the typed character's key (Backspace, Space) and the key
        // shows its Press, green as if selected there (owner's Patch Notes, "Not Fixed" 1). A character the page does
        // not show leaves the focus where it is.
        Element* typed = nullptr;
        if (c == u'\b')
            typed = group->Find("Key.BS");
        else if (c == u' ')
            typed = group->Find("Key.Spc");
        else
            for (int row = 0; row < 5 && !typed; row++)
                for (int col = 0; col < 10 && !typed; col++)
                    if (Element* key = group->Find(std::format("Key.{}_{}", row, col));
                        key && key->Shown() && !key->text.empty() && std::towlower(key->text[0]) == std::towlower(c))
                        typed = key;
        if (typed && typed->Shown())
        {
            Focus(typed, false);
            if (typed->enabled)
            {
                typed->PlayVisualState("Press");
                if (std::find(pressed.begin(), pressed.end(), typed) == pressed.end())
                    pressed.push_back(typed);
            }
        }
        Log("System UI: keyboard typed: \"{}\" (cursor {})", Utf8(text), cursor);
    }

    // Keeps the caret blinking (its Focus timeline runs once).
    void VirtualKeyboard::Tick()
    {
        if (!edit)
            return;
        if (Element* caret = edit->FindInVisual("Caret"); caret && !caret->Playing())
            caret->PlayVisualState("Focus");
        std::erase_if(pressed, [](Element* key) {
            if (key->Playing())
                return false;
            key->PlayVisualState(key->focused ? (key->enabled ? "Focus" : "FocusDisable") : "Normal");
            return true;
        });
    }
}

// The Xbox Guide's screens and behaviour (guide/guide.h), moved here from the dashboard's kernel/xam_ui.cpp so every
// port shows the same Guide. The runtime supplies the system UI slot, profiles, sign-in, the title's achievements and
// the dashboard (guide/host.h); the drawing is the XUI library's (xui/system_ui.h) and Xbox LIVE is our live client
// (live/client.h, live/voice.h).

#include "guide/guide.h"
#include "guide/host.h"
#include "log.h"
#include "xui/system_ui.h"

#include "live/client.h"
#include "live/voice.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace
{
    namespace host = guide::host;
    using guide::SystemUi;

    constexpr uint16_t kButtonA = 0x1000, kButtonB = 0x2000, kButtonBack = 0x0020;
    constexpr uint16_t kButtonUp = 0x0001, kButtonDown = 0x0002;
    constexpr uint16_t kButtonLeft = 0x0004, kButtonRight = 0x0008;

    std::string Utf8(const std::u16string& text)
    {
        std::wstring wide(text.begin(), text.end());
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
        std::string out(size_t(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), out.data(), size, nullptr, nullptr);
        return out;
    }

    // ---- The Xbox Guide (hud.xex 17559's GuideMainScene, opened by the Guide button) ----
    //
    // One system UI from the Guide button until the Guide closes (XN_SYS_UI 1 ... 0), whatever it shows meanwhile:
    // the Guide, a message box over it, or one of its panes (achievements, sign-in), from which B comes back to it.
    // Its controller is the one that opened it.


    struct GuideSession
    {
        enum class Mode { kMain, kBox, kAchievements, kSignIn, kCommunity, kCommunityBox, kKeyboard, kProfile,
                          kPartyOptions, kMessage, kCompose, kGames, kMessageType, kBio, kFriendsOf, kRecipients,
                          kDevice, kWait, kSaveProfile, kJoinLive, kRecent, kCompareGames, kCompareAchievements,
                          kAchievementDetails, kFeedback, kPreferences, kFeedbackText, kVoiceMail, kBeacons, kChat,
                          kChatOptions }
            mode = Mode::kMain;
        // Create Profile: where B on its device selector goes (the sign-in pane, or the Guide's blades).
        std::function<void()> createBack;
        // Recent's Games & Apps rows: their title IDs.
        std::vector<uint32_t> recentTitles[3]; // each Recent tab's rows' titles (Games & Apps, Downloads, All)
        // Join Xbox Live's scene: where its B goes (the Guide's blades, Save Profile, the own Profile).
        std::function<void()> joinBack;
        // The Community screen: its tab (the console's order: party, friends, messages, players), what each row and
        // each button of its message box does, and what the virtual keyboard's Done does.
        using Tab = guide::Tab;
        Tab tab = Tab::kFriends;
        // Party Options is Guide.Friends.xex's PartySettings.xur, else our rows (both: Chat Channel, Party Status,
        // Leave Party).
        bool partyScene = false;
        // The friends list's order (Y Change Sort): by online status, else by gamertag.
        bool sortByName = false;
        // The Achievements games list: the row focused, and whether the achievements came from it (B goes back).
        uint32_t gamesFocus = 0;
        bool achievementsFromGames = false;
        // The message composer (Create New, Reply, Send Message): the recipient and the text.
        // The composer's recipients (xuid, gamertag), in the order chosen.
        std::vector<std::pair<uint64_t, std::string>> composeTo;
        std::u16string composeText;
        std::vector<uint8_t> composeVoice; // the composer's voice (live::voice frames), empty for none
        // Voice Mail (Guide.Voicemail.xex's VoiceMailScene, sub_90104A88 ...): may it record (the composer: its
        // flag 2), the voice it has (f_7c), what it is doing (f_38: 1 playing, 2 recording), when recording started,
        // the "no audio" warning (f_1768: 0 not yet, 1 shown, 2 sound heard) and where Done / B go with the voice.
        struct VoiceMail
        {
            bool canRecord = false, has = false, ticker = false;
            enum class Doing { kIdle, kPlaying, kRecording } doing = Doing::kIdle;
            std::vector<uint8_t> frames;
            std::chrono::steady_clock::time_point recordStarted;
            int warning = 0;
            uint32_t focus = 0; // 0 Record, 1 Stop, 2 Play, 3 Done
            int progress = 0;
            std::function<void(const std::vector<uint8_t>* voice)> done;
        } voiceMail;
        // Beacons & Activity (Guide.Beacons): what was fetched, the rows each tab shows (their games), the scene
        // showing (0 the tabs, 1 the title picker, 2 a game's friends, 3 Set Beacon) and its state.
        struct Beacons
        {
            struct Game
            {
                uint32_t titleId = 0;
                std::u16string name;
                std::vector<uint8_t> tile;
                int64_t lastPlayed = 0;
                std::vector<uint64_t> played;  // friends who played it
                std::vector<uint64_t> playing; // friends in it now
            };
            std::vector<live::Beacon> mine;
            std::vector<Game> myGames, friendsGames;
            std::vector<live::Friend> friends;
            std::map<uint64_t, std::map<uint32_t, int64_t>> friendPlayed; // friend -> title -> last played
            std::map<uint64_t, std::vector<live::Beacon>> friendBeacons;
            bool loaded = false;
            int scene = 0, tab = 0;
            std::vector<uint32_t> pickerTitles;    // the title picker's rows
            std::vector<uint64_t> detailFriends;   // a game's friends' rows
            Game detailGame;
            // Set Beacon
            Game setGame;
            bool edit = false;
            std::u16string comment;
            std::vector<std::function<void()>> actions;
        } beacons;
        // Chat (Guide.ChatAndMessenger's QuickChat): what each row of its list is (the game's channel, the party's,
        // or a private chat by id), and the chat Chat Options shows.
        struct ChatRows
        {
            enum class Kind { kGame, kParty, kChat };
            std::vector<std::pair<Kind, std::string>> rows;
            std::string options;
            uint64_t optionsPlayer = 0;
        } chat;
        std::vector<std::function<void()>> rowActions, boxActions;
        std::vector<std::function<void()>> rowX; // the Community rows' X (accept a request, delete a message)
        std::vector<std::function<void()>> rowY; // the Players tab's Y (Add Friend: the focused player)
        std::function<void(const std::u16string&)> keyboardDone;
        // A player's Profile: whose, its tab (0 Gamer Profile, 1 Personal Profile), and whether B goes back to the
        // Community (opened from its friends list) rather than closing (XamShowGamerCardUIForXUID).
        uint64_t profileXuid = 0;
        uint32_t profileTab = 0;
        // Compare Games: its titles (id, name, the other player's and my gamerscore in it, a tile), the title row
        // A was pressed on, and the achievements of that title shown (with the row focused, for B from details).
        struct CompareTitle
        {
            uint32_t titleId = 0;
            std::u16string name;
            uint32_t theirs = 0, mine = 0;
        };
        std::vector<CompareTitle> compareTitles;
        uint32_t compareFocus = 0, compareAchievementFocus = 0;
        bool compareDirect = false; // opened by XamShowGamesUI: B on its titles closes
        // Settings > Preferences: the scene shown (0 Preferences, 1 Online Status, 2 Notifications, 3 Voice,
        // 4 Vibration) and the online status read when it opened ("online", "away", "busy", "offline").
        uint32_t prefScene = 0;
        std::string onlineStatus = "online";
        bool feedbackDirect = false; // opened by XamShowPlayerReviewUI / XamShowComplaintUI: done or B closes
        bool fofDirect = false;      // the friends list opened by XamShowFofUI: B closes
        struct CompareAchievement
        {
            std::u16string name, description, unachieved;
            uint32_t gamerscore = 0;
            bool theirs = false, mine = false, shown = true;
            std::vector<uint8_t> image;
        };
        std::vector<CompareAchievement> compareAchievements;
        bool profileFromCommunity = false;
        // The Community row A (or Y Create New) was pressed on: B from what it opened (a Profile, a message, the
        // composer, the keyboard) comes back to it, as the console's Community scene keeps its list under a drill-down
        // (was the first row, owner 2026-10-16).
        uint32_t communityFocus = 0;
        // Which Profile screen kProfile shows: another player's, the user's own (Guide > Settings > Profile,
        // XamShowGamerCardUI) or its Edit Profile; and the row focused when coming back to it.
        enum class ProfileView { kPlayer, kMe, kEdit, kZone, kZoneInfo } profileView = ProfileView::kPlayer;
        uint32_t profileFocus = 0;
        // Where the keyboard's B and a box's answer go (empty: the Community's tab).
        std::function<void()> back;
        // Opened by a title's XamShow*UI on one of the Guide's screens: Back there closes the system UI.
        bool direct = false;
        uint32_t user = 0;
        // The message box over the Guide: its button count, focus, and what its first button (Yes / Turn Off
        // Console) does; any other answer returns to the Guide.
        size_t boxButtons = 0;
        uint32_t boxFocus = 0;
        std::function<void()> onConfirm;
        // Submit Player Review / File Complaint: B from their pages, the page again (at a row: from a text page),
        // whether X shows the Code of Conduct, and the row focused when a text page opened.
        std::function<void()> feedbackBack;
        std::function<void(uint32_t)> feedbackAgain;
        bool feedbackConduct = false;
        uint32_t feedbackFocus = 0;
        // Held while the session changes: by its controller's presses and by the threads that finish a sign-in or
        // Connect to Xbox LIVE (they update the Guide or show their answer when it is back).
        std::recursive_mutex mutex;
        bool connecting = false; // Connect to Xbox LIVE is trying the server
        bool signingIn = false;  // the sign-in pane waits for the profile's Xbox LIVE sign-in
        // The Party tab's members: their list row, XUID, whether it is the user, the voice icon shown; a thread keeps
        // the icons current while the tab shows (GuideVoiceTicker).
        struct PartyVoice
        {
            uint32_t row = 0;
            uint64_t xuid = 0;
            bool self = false;
            std::string icon;
        };
        std::vector<PartyVoice> partyVoice;
        bool voiceTicker = false;
        std::vector<size_t> eligible; // the sign-in pane's profiles (indices into host::Profiles())
        std::shared_ptr<SystemUi> ui;  // the Guide's system UI (closing it ends the Guide)
    };

    // The Guide open now (the Guide button closes it on its own controller).
    std::mutex g_mutex;
    std::weak_ptr<GuideSession> g_current;

    // What the Guide shows for `user` (hud.xex 0x913EA670's user state, the profile's gamertag and picture).
    xui::GuideInfo GuideInfoFor(uint32_t user)
    {
        xui::GuideInfo info;
        info.user = user;
        info.profiles = uint32_t(host::Profiles().size());
        info.trayState = host::DvdTrayState();
        const auto profile = host::SignedIn(user);
        if (!profile)
            return info;
        // Signed in to the ports' own Xbox LIVE (Shared/runtime/live) 7; else a LIVE profile is "LIVE-enabled,
        // offline" (8), a local one 9.
        info.state = host::OnLive(user) ? 7 : profile->liveEnabled ? 8 : 9;
        if (info.state == 7)
        {
            for (const live::Friend& f : live::Friends(user))
                info.friendsOnline += f.online && f.request.empty();
            for (const live::Message& m : live::Messages(user))
                info.unreadMessages += !m.read;
            if (const auto party = live::CurrentParty(user))
                info.partyMembers = uint32_t(party->members.size());
        }
        const int size = MultiByteToWideChar(CP_UTF8, 0, profile->gamertag.data(), int(profile->gamertag.size()),
                                             nullptr, 0);
        std::wstring wide(size_t(size), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, profile->gamertag.data(), int(profile->gamertag.size()), wide.data(), size);
        info.gamertag.assign(wide.begin(), wide.end());
        info.picture = host::GamerPicture(profile->xuid);
        // The Achievements button's count: the profile's gamerscore (the dashboard GPD's gamercard credit), else what
        // it earned in this title.
        if (const auto cred = host::ReadGamercard(profile->xuid).gamerscore)
            info.gamerscore = *cred;
        else
            for (const xui::AchievementEntry& a : host::TitleAchievements(user))
                if (a.earned)
                    info.gamerscore += a.gamerscore;
        return info;
    }

    // Chat (below).
    void GuideChat(const std::shared_ptr<GuideSession>& g, uint32_t focus = 0);
    void GuideChatOptions(const std::shared_ptr<GuideSession>& g, const std::string& chat, uint32_t focus = 0);
    void GuideChatOption(const std::shared_ptr<GuideSession>& g, uint32_t index);
    void GuideSetChannel(const std::shared_ptr<GuideSession>& g, const std::string& channel);
    std::vector<xui::ChatRow> ChatRowsFor(const std::shared_ptr<GuideSession>& g);

    // Beacons & Activity (below).
    void GuideBeacons(const std::shared_ptr<GuideSession>& g, int tab, uint32_t focus = 0, bool refetch = true);
    void GuideBeaconTitles(const std::shared_ptr<GuideSession>& g);
    void GuideBeaconGame(const std::shared_ptr<GuideSession>& g, const GuideSession::Beacons::Game& gm);
    void GuideSetBeacon(const std::shared_ptr<GuideSession>& g, const GuideSession::Beacons::Game& gm, bool edit,
                        const std::u16string& comment, uint32_t focus = 2);
    const GuideSession::Beacons::Game* BeaconGame(const GuideSession::Beacons& b, uint32_t titleId);
    std::u16string Wide(const std::string& utf8);
    std::u16string Gamertag(const std::string& tag);
    std::u16string BeaconsFormat(size_t index, const char16_t* fallback, std::initializer_list<std::u16string> args);
    void GuideKeyboard(const std::shared_ptr<GuideSession>& g, const std::u16string& title,
                       const std::u16string& description, size_t maxLength,
                       std::function<void(const std::u16string&)> done, const std::u16string& text,
                       bool afterUnloading, bool gamertag);

    void GuideBack(const std::shared_ptr<GuideSession>& g)
    {
        if (g->direct)
        {
            g->ui->Close("Back", g->user);
            return;
        }
        g->mode = GuideSession::Mode::kMain;
        xui::ShowGuide(GuideInfoFor(g->user));
    }

    void GuideMessageBox(const std::shared_ptr<GuideSession>& g, const std::u16string& title, const std::u16string& text,
                         const std::vector<std::u16string>& buttons, uint32_t focus, xui::MessageIcon icon,
                         std::function<void()> onConfirm)
    {
        Log("System UI: the Guide asks \"{}\" / \"{}\"", Utf8(title), Utf8(text));
        g->mode = GuideSession::Mode::kBox;
        g->boxButtons = buttons.size();
        g->boxFocus = focus;
        g->onConfirm = std::move(onConfirm);
        xui::ShowGuideMessageBox(title, text, buttons, focus, icon);
    }

    // The Guide closes (hud: its vtable +0x2C close), as after a dashboard command.
    void GuideClose(const std::shared_ptr<GuideSession>& g, const char* why)
    {
        g->ui->Close(why, g->user);
    }

    // The dashboard command of a GuideDashCommandNavButton (hud.xex 0x913E63A8 reads it from the button): Xbox Home 0,
    // Music 6, Windows Media Center 8, Account Management 10, Family Settings 0x14, My Games 0x17, Video 0x27,
    // Pictures 0x2C, System Settings 0x2F.
    uint32_t GuideDashCommand(const std::string& id)
    {
        static const std::pair<const char*, uint32_t> kCommands[] = { { "btnDashboard", 0 }, { "btnY", 0 },
            { "btnMusicLibrary", 6 }, { "btnMCX", 8 }, { "btnAccountManagement", 10 }, { "btnFamilySettings", 0x14 },
            { "btnGamesLibrary", 0x17 }, { "btnVideoLibrary", 0x27 }, { "btnPictureLibrary", 0x2C },
            { "btnSystemSettings", 0x2F } };
        for (const auto& [name, command] : kCommands)
            if (id == name)
                return command;
        Fatal("System UI: Guide: no dashboard command for {}", id);
    }

    // A dashboard item (hud.xex 0x913E63A8 -> 0x913E62C8): the request (0x913E9378: 0x3FC bytes, +4 the command, +8
    // the user index; Account Management becomes command 0x3F with "Dash.MP.AccountMgmt.lex" at +0xC) goes to
    // XamLoaderRebootToDash, then the Guide closes. XamLoaderShouldConfirmReboot (XAM 0x8169D250) asks first while a
    // title runs (no executable privilege 0x12) or in dash context 6: title = the item, XamStrings 23 "This will end
    // your current session..." (10 in context 6), Yes / No (focus No), warning icon (0x913E6228 on Yes).
    void GuideDashboardItem(const std::shared_ptr<GuideSession>& g, const std::string& id, const std::u16string& item)
    {
        uint32_t command = GuideDashCommand(id);
        std::vector<uint8_t> request(0x3FC, 0);
        std::string data;
        if (command == 10)
            command = 0x3F, data = "Dash.MP.AccountMgmt.lex";
        auto put32 = [&request](size_t at, uint32_t v) {
            for (int b = 0; b < 4; b++)
                request[at + b] = uint8_t(v >> (24 - 8 * b));
        };
        put32(4, command);
        put32(8, g->user);
        std::copy(data.begin(), data.end(), request.begin() + 0xC);

        const bool dash = host::TitleIsDashboard();
        const bool confirm = !dash || host::DashContext() == 6;
        if (!confirm)
        {
            Log("System UI: Guide: dashboard command {:X} ({})", command, Utf8(item));
            host::RebootToDash(request);
            return GuideClose(g, "a dashboard command");
        }
        const bool context6 = dash;
        GuideMessageBox(g, item, context6 ? xui::CommonString(10, u"This will end your current session.")
                                          : xui::CommonString(23, u"This will end your current session."),
                        { xui::CommonString(298, u"Yes"), xui::CommonString(120, u"No") }, 1, xui::MessageIcon::kWarning,
                        [g, request, dash] {
                            if (!dash)
                                host::EndTitle("Xbox Home", &request);
                            host::RebootToDash(request);
                            GuideClose(g, "a dashboard command");
                        });
    }

    // TrayNavButton (hud.xex 0x913E5898 -> 0x913E5730): with no disc (XamLoaderGetMediaInfo type 0) the tray opens
    // when closed or closing (state below 2) and closes when open or opening (2, 3); the Guide stays open.
    void GuideTray()
    {
        const uint32_t state = host::DvdTrayState();
        if (state >= 4)
            return;
        host::OpenCloseDvdTray(state < 2);
        // The label shows the tray moving, then at rest (hud.xex refreshes it from the tray state).
        xui::SetGuideTrayState(host::DvdTrayState());
        std::thread([] {
            Sleep(1100);
            xui::SetGuideTrayState(host::DvdTrayState());
        }).detach();
    }

    // A Guide feature that needs Xbox LIVE, the dashboard or hardware this PC does not have: XAM's "Not Available"
    // message (XamStrings 30 / 4), then back to the Guide.
    void GuideNotAvailable(const std::shared_ptr<GuideSession>& g, const std::string& id)
    {
        Log("System UI: Guide item {} is not available here (Xbox LIVE / dashboard / hardware)", id);
        GuideMessageBox(g, xui::CommonString(30, u"Not Available"),
                        xui::CommonString(4, u"This feature is temporarily unavailable. Please try again later."),
                        { xui::CommonString(121, u"OK") }, 0, xui::MessageIcon::kNone, {});
    }

    // "Download Profile" (the sign-in pane's last row; the signed-out Guide's button): the console recovers a profile
    // from Xbox LIVE; here the runtime brings its new profiles onto the console (host::DownloadProfiles). Returns the
    // profile IDs added.
    std::vector<uint64_t> DownloadProfiles()
    {
        return host::DownloadProfiles();
    }

    // The sign-in pane's row for a profile ID among `eligible` (profile indices), else 0.
    uint32_t RowOf(const std::vector<size_t>& eligible, const std::vector<uint64_t>& ids)
    {
        const std::vector<guide::Profile> profiles = host::Profiles();
        for (size_t row = 0; row < eligible.size(); row++)
            for (uint64_t id : ids)
                if (eligible[row] < profiles.size() && profiles[eligible[row]].xuid == id)
                    return uint32_t(row);
        return 0;
    }

    // Sign In from the Guide (0x913EA870: XamShowSigninUIp, one pane): the profiles not signed in, then Create Profile
    // and Download Profile; A on a profile signs it in to the Guide's controller. `focus` = profile IDs to focus.
    void GuideSignIn(const std::shared_ptr<GuideSession>& g, const std::vector<uint64_t>& focus = {})
    {
        const std::vector<guide::Profile> profiles = host::Profiles();
        std::vector<xui::SignInEntry> entries;
        g->eligible.clear();
        for (size_t i = 0; i < profiles.size(); i++)
            if (!host::UserOfXuid(profiles[i].xuid))
                g->eligible.push_back(i);
        // In alphabetical order of their gamertags (the owner's console).
        std::stable_sort(g->eligible.begin(), g->eligible.end(), [&](size_t a, size_t b) {
            return _stricmp(profiles[a].gamertag.c_str(), profiles[b].gamertag.c_str()) < 0;
        });
        for (size_t i : g->eligible)
            entries.push_back({ std::u16string(profiles[i].gamertag.begin(), profiles[i].gamertag.end()),
                                profiles[i].liveEnabled ? u"Xbox Live" : u"", u"",
                                host::GamerPicture(profiles[i].xuid) });
        Log("System UI: the Guide's sign-in pane ({} profiles)", entries.size());
        xui::GuideKeepPosition();
        g->mode = GuideSession::Mode::kSignIn;
        xui::ShowSignIn(entries, RowOf(g->eligible, focus));
    }

    void GuideAchievements(const std::shared_ptr<GuideSession>& g, uint32_t focus = 0);
    void GuideCommunity(const std::shared_ptr<GuideSession>& g, GuideSession::Tab tab, uint32_t focus = 0);
    void GuideCreateMessage(const std::shared_ptr<GuideSession>& g);
    void GuidePartyOptions(const std::shared_ptr<GuideSession>& g, uint32_t focus);
    void GuidePartyOption(const std::shared_ptr<GuideSession>& g, uint32_t index);
    void GuideToggleChatChannel(const std::shared_ptr<GuideSession>& g);
    void GuideCompose(const std::shared_ptr<GuideSession>& g, uint32_t focus);
    void GuideRecipients(const std::shared_ptr<GuideSession>& g, uint32_t focus);
    void GuideRecipientKeyboard(const std::shared_ptr<GuideSession>& g);
    xui::GamerCardInfo PlayerCard(uint32_t user, uint64_t xuid, const std::string& fallbackTag);
    void SetTenure(xui::GamerCardInfo& card, int years);
    void GuideProfile(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t tab);
    void GuideCompareGames(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t focus);
    void GuideCompareAchievements(const std::shared_ptr<GuideSession>& g, uint32_t focus);
    void GuideCompareAchievementDetails(const std::shared_ptr<GuideSession>& g);
    void GuidePlayerReview(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t focus);
    void GuideFeedbackText(const std::shared_ptr<GuideSession>& g, const std::u16string& heading,
                           const std::u16string& text);
    // File a Complaint's More Information and X Code of Conduct (the console's 47-page text is not reproduced).
    const char16_t* const kCodeOfConduct = u"File a complaint only if a player has violated the Xbox Live Code of "
                                           u"Conduct. The Code of Conduct and the Terms of Use are at www.xbox.com.";
    void GuideComplaint(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t focus);
    void GuideAvoid(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t focus);
    void GuideComplaintSteps(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t focus);
    void GuideComplaintReasons(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t category, uint32_t focus);

    // Players muted from their Profile (the console's XAM mute list; kept for the run).
    std::set<uint64_t>& MutedPlayers()
    {
        static std::set<uint64_t> muted;
        return muted;
    }
    void GuideOwnProfile(const std::shared_ptr<GuideSession>& g, uint32_t focus = 0);
    void GuideLiveKey(const std::shared_ptr<GuideSession>& g, uint32_t focus, uint32_t profileRow);
    void GuidePreferences(const std::shared_ptr<GuideSession>& g, uint32_t scene, uint32_t focus);
    void GuideFriendsOf(const std::shared_ptr<GuideSession>& g, uint64_t xuid, const std::string& tag);
    void GuidePreferencePress(const std::shared_ptr<GuideSession>& g, uint32_t index, int step);
    void GuideEditProfile(const std::shared_ptr<GuideSession>& g, uint32_t focus);
    void GuideGamerZone(const std::shared_ptr<GuideSession>& g, uint32_t focus);
    void GuideSetGamerZone(const std::shared_ptr<GuideSession>& g, uint32_t zone);
    void GuideConnectToLive(const std::shared_ptr<GuideSession>& g);
    void GuideCreateProfile(const std::shared_ptr<GuideSession>& g, std::function<void()> back);
    void GuideRecent(const std::shared_ptr<GuideSession>& g);
    uint32_t RunningTitle();
    void GuideProfileName(const std::shared_ptr<GuideSession>& g, const std::u16string& text, bool afterUnloading = false);
    std::u16string DefaultProfileName();
    void GuideJoinLive(const std::shared_ptr<GuideSession>& g, std::function<void()> back);
    void GuideJoinLiveSignup(const std::shared_ptr<GuideSession>& g);
    void GuideSaveProfile(const std::shared_ptr<GuideSession>& g, uint32_t focus);
    std::u16string Wide(const std::string& utf8);
    // A message box of actions over the Guide's screens; B goes to `back` (else the Community's tab).
    void GuideCommunityBox(const std::shared_ptr<GuideSession>& g, const std::u16string& title,
                           const std::u16string& text, std::vector<std::pair<std::u16string, std::function<void()>>> buttons,
                           uint32_t focus = 0, xui::MessageIcon icon = xui::MessageIcon::kNone);

    // hud.xex's Xbox LIVE check before a LIVE feature (0x913E8968; Active Downloads 0x913E65A0, Redeem Code
    // 0x913E66D8): on Xbox LIVE the feature goes ahead (`onLive`); else "Xbox Live Required" (hud 20) asks, Cancel
    // focused, warning icon (0x913E81F0): signed out with no profile on the console hud 18 "... Join Xbox Live?" /
    // Create New Profile (19); signed out with profiles hud 21 "... Sign in to Xbox Live?" / Sign In (XamStrings
    // 157; hud also tests a flag at +0x1ED, taken as set: without it XAM's upsell shows); a LIVE profile offline hud
    // 16 / Connect to Xbox Live (17). A local profile gets XAM's Xbox LIVE upsell (XamShowLiveUpsellUIEx): here Join
    // Xbox Live.
    void GuideLiveRequired(const std::shared_ptr<GuideSession>& g, std::function<void()> onLive)
    {
        const auto profile = host::SignedIn(g->user);
        if (profile && host::OnLive(g->user))
            return onLive();
        if (profile && !profile->liveEnabled)
            return GuideJoinLive(g, [g] { GuideBack(g); });
        const std::u16string title = xui::HudString(20, u"Xbox Live Required");
        const std::vector<std::u16string> cancel = { xui::CommonString(11, u"Cancel") };
        auto ask = [&](size_t text, const char16_t* fallback, std::u16string button, std::function<void()> yes) {
            GuideMessageBox(g, title, xui::HudString(text, fallback), { button, cancel[0] }, 1,
                            xui::MessageIcon::kWarning, std::move(yes));
        };
        if (profile)
            return ask(16, u"You need to be connected to Xbox Live to continue. Connect now?",
                       xui::HudString(17, u"Connect to Xbox Live"), [g] {
                           g->mode = GuideSession::Mode::kMain; // the box goes; the Guide waits for the answer
                           xui::GuideMessageBoxClosed();
                           GuideConnectToLive(g);
                       });
        if (host::Profiles().empty())
            return ask(18, u"You need an Xbox Live profile to continue. Join Xbox Live?",
                       xui::HudString(19, u"Create New Profile"), [g] {
                           xui::GuideKeepPosition();
                           GuideCreateProfile(g, [g] { GuideBack(g); });
                       });
        ask(21, u"You need an Xbox Live profile to continue. Sign in to Xbox Live?",
            xui::CommonString(157, u"Sign In"), [g] { GuideSignIn(g); });
    }

    // Back from the keyboard or a box: where the screen that opened it said (`back`), else the Community's tab.
    void GuideReturn(const std::shared_ptr<GuideSession>& g)
    {
        if (g->back)
        {
            auto f = g->back;
            f();
        }
        else
            GuideCommunity(g, g->tab, g->communityFocus);
    }

    void GuideButtonPressed(const std::shared_ptr<GuideSession>& g, const xui::GuideAction& action)
    {
        Log("System UI: Guide: {} (\"{}\")", action.id, Utf8(action.text));
        // The Blades dashboards' Guide (hud.xex 1888 ... 6770: MainMenuSignedIn / Out.xur) names its items so; they do
        // what the later Guide's of the same name do.
        static const std::pair<const char*, const char*> kBlades[] = { { "btnOptions", "btnPersonalSettings" },
            { "btnSignInLive", "btnConnectToLive" }, { "baseMetaPane", "btnProfile" },
            { "btnNewProfile", "btnCreateNewGamertag" }, { "btnRecoverProfile", "btnRecoverGamertag" } };
        std::string alias = action.id;
        for (const auto& [blades, later] : kBlades)
            if (alias == blades)
                alias = later;
        const std::string& id = alias;
        // GuideDashCommandNavButton items (and Xbox Home) go to the dashboard.
        static const char* const kDashboard[] = { "btnDashboard", "btnGamesLibrary", "btnFamilySettings",
            "btnSystemSettings", "btnAccountManagement", "btnVideoLibrary", "btnMusicLibrary", "btnPictureLibrary",
            "btnMCX" };
        for (const char* d : kDashboard)
            if (id == d)
                return GuideDashboardItem(g, id, action.text);
        if (id == "btnAchievements")
            return GuideAchievements(g);
        if (id == "btnFriends" || id == "btnMessages" || id == "btnParty")
        {
            g->communityFocus = 0;
            return GuideCommunity(g, id == "btnFriends" ? GuideSession::Tab::kFriends :
                                     id == "btnMessages" ? GuideSession::Tab::kMessages : GuideSession::Tab::kParty);
        }
        if (id == "btnSignIn")
            return GuideSignIn(g);
        if (id == "btnChatIM") // Chat (QuickChatNavButton: Guide.ChatAndMessenger.xex), on Xbox LIVE
            return GuideLiveRequired(g, [g] {
                xui::GuideKeepPosition();
                GuideChat(g);
            });
        if (id == "btnBeacons") // Beacons & Activity (BeaconsNavButton: Guide.Beacons.xex), on Xbox LIVE
            return GuideLiveRequired(g, [g] {
                xui::GuideKeepPosition();
                GuideBeacons(g, 0);
            });
        if (id == "btnPersonalSettings") // Settings > Preferences (hud.xex's Options.xur)
            return GuidePreferences(g, 0, 0);
        if (id == "btnProfile") // Settings > Profile (hud 0x913E6690: XamShowGamerCardUI for the Guide's user)
            return GuideOwnProfile(g);
        if (id == "btnRecoverGamertag") // Download Profile
            return GuideSignIn(g, DownloadProfiles());
        if (id == "btnActiveDownloads" || id == "btnRedeemCode") // the Marketplace's: not on our Xbox LIVE
            return GuideLiveRequired(g, [g, id] { GuideNotAvailable(g, id); });
        if (id == "btnCreateNewGamertag") // Create Profile (CreateNewProfileNavButton); B comes back to it
        {
            xui::GuideKeepPosition();
            return GuideCreateProfile(g, [g] { GuideBack(g); });
        }
        if (id == "btnShutdown")
        {
            // ShutdownNavButton (0x913E7280): hud string 52, Turn Off Console / Cancel (focus Cancel), alert icon.
            return GuideMessageBox(g, action.text, xui::HudString(52, u"Turning off the console will also turn off all "
                                                                      u"controllers."),
                                   { xui::CommonString(272, u"Turn Off Console"), xui::CommonString(11, u"Cancel") }, 1,
                                   xui::MessageIcon::kAlert, [] { host::EndTitle("Turn Off Console", nullptr); });
        }
        if (id == "btnDiscInTray")
            return GuideTray();
        if (id == "btnConnectToLive")
            return GuideConnectToLive(g);
        if (id == "btnQuickLaunch") // Games & Apps > Recent (GuideMainSceneNavButton: QuickLaunch.xur)
        {
            xui::GuideKeepPosition();
            return GuideRecent(g);
        }
        GuideNotAvailable(g, id);
    }

    // The Guide's state changed by something other than its controller (a sign-in or Connect to Xbox LIVE finishing):
    // the Guide shows it again if it is on its blades (the session's mutex held).
    void GuideRefresh(const std::shared_ptr<GuideSession>& g)
    {
        if (g->ui->Closed() || g->mode != GuideSession::Mode::kMain)
            return;
        xui::GuideKeepPosition();
        xui::ShowGuide(GuideInfoFor(g->user));
    }

    // Whether `user` is on our Xbox LIVE once its sign-in has decided: waits (up to 15 s) for the runtime's LIVE
    // sign-in to succeed or to keep the user offline (live::Held; no server, owner 2026-10-16).
    bool WaitForLive(uint32_t user)
    {
        for (int i = 0; i < 150; i++)
        {
            if (host::OnLive(user))
                return true;
            if (live::Held(user) || !host::SignedIn(user))
                return false;
            Sleep(100);
        }
        return host::OnLive(user);
    }

    // Signing a LIVE profile in to Xbox LIVE always shows signin.xex's "Signing in" for 3 seconds (owner, Guide.txt
    // 96-100: the PC answers too fast to see it), longer while the server has not answered.
    constexpr auto kLiveSignInShown = std::chrono::seconds(3);

    void SleepUntil(std::chrono::steady_clock::time_point when)
    {
        const auto now = std::chrono::steady_clock::now();
        if (when > now)
            std::this_thread::sleep_for(when - now);
    }

    xui::SignInEntry SignInRow(const guide::Profile& profile)
    {
        return { Wide(profile.gamertag), profile.liveEnabled ? u"Xbox Live" : u"", u"",
                 host::GamerPicture(profile.xuid) };
    }

    // A profile chosen in the Guide's sign-in pane: signed in, then back to the Guide once its Xbox LIVE sign-in has its
    // answer: a LIVE profile shows signin.xex's status scene ("Signing in" with the profile's row) meanwhile, at least
    // 3 s. No toast for the Guide's sign-ins (owner, 2026-10-22; the game's and the dashboard's own sign-in UIs keep
    // theirs).
    void GuideSignInProfile(const std::shared_ptr<GuideSession>& g, size_t index, const guide::Profile& profile)
    {
        const uint32_t user = g->user;
        host::SignIn(user, index);
        if (!profile.liveEnabled)
            return GuideBack(g);
        g->signingIn = true;
        xui::ShowSignInStatus(SignInRow(profile));
        const auto shown = std::chrono::steady_clock::now() + kLiveSignInShown;
        std::thread([g, user, shown] {
            const bool online = WaitForLive(user);
            SleepUntil(shown);
            Log("System UI: Guide: user {} signed in{}", user, online ? " (on Xbox LIVE)" : " offline");
            std::lock_guard lock(g->mutex);
            g->signingIn = false;
            if (!g->ui->Closed() && g->mode == GuideSession::Mode::kSignIn)
                GuideBack(g);
        }).detach();
    }

    // Connect to Xbox Live (hud 0x913E6AA8; "Join Xbox Live" for an offline profile): the user's LIVE profile signs in
    // to our Xbox LIVE again (live::Reconnect; nothing does it by itself after a failed sign-in or a lost connection,
    // owner's Guide.txt 103-104), with "Signing in" for at least 3 s. On Xbox LIVE: the Guide's LIVE blades (no toast,
    // owner 2026-10-22). No server: signin.xex's string 21 "Your console can't connect to Xbox Live. Do you want to
    // exit this session and test your network connection? ...", Yes / No (No focused, as the console's other
    // exit-session questions); Yes is the dashboard's network test (another program: a stub, owner), No back to the
    // blades on Connect to Xbox Live.
    void GuideConnectToLive(const std::shared_ptr<GuideSession>& g)
    {
        const auto profile = host::SignedIn(g->user);
        if (!profile)
            return GuideSignIn(g);
        if (host::OnLive(g->user) || g->connecting)
            return;
        if (!profile->liveEnabled) // "Join Xbox Live": the profile has no Xbox LIVE account yet
            return GuideJoinLive(g, [g] { GuideBack(g); });
        g->connecting = true;
        Log("System UI: Guide: Connect to Xbox LIVE for {}", profile->gamertag);
        const uint32_t user = g->user;
        xui::GuideKeepPosition();
        g->mode = GuideSession::Mode::kWait;
        xui::ShowSignInStatus(SignInRow(*profile));
        const auto shown = std::chrono::steady_clock::now() + kLiveSignInShown;
        std::thread([g, user, shown] {
            const auto error = live::Reconnect(user);
            const bool online = !error && WaitForLive(user);
            SleepUntil(shown);
            if (!online)
                Log("System UI: Guide: Connect to Xbox LIVE failed: {}", error ? *error : std::string("not signed in"));
            std::lock_guard lock(g->mutex);
            g->connecting = false;
            if (g->ui->Closed())
                return;
            if (online)
                return GuideBack(g);
            g->back = [g] { GuideBack(g); };
            GuideCommunityBox(g, xui::CommonString(0x128, u"Xbox Live"),
                              xui::SigninString(21, u"Your console can't connect to Xbox Live. Do you want to exit "
                                                    u"this session and test your network connection? If you are "
                                                    u"playing a game, you will lose any unsaved progress."),
                              { { xui::CommonString(298, u"Yes"),
                                  [g] {
                                      Log("System UI: Guide: Test Connection leads to the dashboard: not here");
                                      GuideBack(g);
                                  } },
                                { xui::CommonString(120, u"No"), [g] { GuideBack(g); } } },
                              1, xui::MessageIcon::kWarning);
        }).detach();
    }

    // Signing out shows hud's "Signing out" at least this long (owner, 2026-10-22: the PC answers too fast to see it).
    constexpr auto kSignOutShown = std::chrono::seconds(1);

    // X (0x913E86A0): signed out, the sign-in pane; signed in, "Sign Out" (XamStrings 159) asking XamStrings 158, Yes /
    // No (focus No, warning icon, 0x913E93E0). Yes opens hud's StatusScene (0x913F8590 -> 0x913F8448: XamUserLogon
    // without the user, txtMessage XamStrings 156 "Signing out"); when the logon finishes it navigates back to the
    // Guide (0x913F8500), which stays open on its signed-out blades at Xbox Home (owner, 2026-10-22). No toast from
    // the Guide's sign-ins and sign-outs (owner, 2026-10-22).
    void GuideSignInOut(const std::shared_ptr<GuideSession>& g)
    {
        const auto profile = host::SignedIn(g->user);
        if (!profile)
            return GuideSignIn(g);
        GuideMessageBox(g, xui::CommonString(159, u"Sign Out"),
                        xui::CommonString(158, u"Are you sure you want to sign out?"),
                        { xui::CommonString(298, u"Yes"), xui::CommonString(120, u"No") }, 1, xui::MessageIcon::kWarning,
                        [g] {
                            const uint32_t user = g->user;
                            g->mode = GuideSession::Mode::kWait;
                            xui::ShowHudStatus(xui::CommonString(156, u"Signing out"));
                            const auto shown = std::chrono::steady_clock::now() + kSignOutShown;
                            host::SignOut(user);
                            Log("System UI: Guide: user {} signed out", user);
                            std::thread([g, shown] {
                                SleepUntil(shown);
                                std::lock_guard lock(g->mutex);
                                if (g->ui->Closed() || g->mode != GuideSession::Mode::kWait)
                                    return;
                                xui::GuideForgetPosition();
                                GuideBack(g);
                            }).detach();
                        });
    }

    void GuideVoiceMailStart(const std::shared_ptr<GuideSession>& g, bool record);
    void GuideVoiceMailClose(const std::shared_ptr<GuideSession>& g);

    bool GuideInput(SystemUi& ui, const std::shared_ptr<GuideSession>& g, uint32_t user, uint16_t pressed)
    {
        auto done = [&] { return ui.Closed(); };
        if (!xui::PopupShowing())
            return done();
        const std::string source = std::format("the controller of user {}", user);
        using Mode = GuideSession::Mode;
        switch (g->mode)
        {
        case Mode::kMain:
        {
            const xui::GuideAction action = xui::GuidePress(pressed);
            if (action.kind == xui::GuideAction::kClose)
                return ui.Close(source.c_str(), user) || true;
            if (action.kind == xui::GuideAction::kLegendX)
                GuideSignInOut(g);
            else if (action.kind == xui::GuideAction::kLegendY)
                GuideDashboardItem(g, "btnY", action.text); // btnY, a GuideDashCommandNavButton "Xbox Home"
            else if (action.kind == xui::GuideAction::kButton)
                GuideButtonPressed(g, action);
            break;
        }
        case Mode::kBox:
            if (pressed & kButtonA)
            {
                xui::Press(g->boxFocus);
                const bool confirm = g->boxFocus == 0 && g->onConfirm;
                Log("System UI: the Guide's message box answered by {}: button {}", source, g->boxFocus);
                if (confirm)
                {
                    auto f = std::move(g->onConfirm);
                    f();
                    return done();
                }
                g->mode = Mode::kMain;
                xui::GuideMessageBoxClosed();
            }
            else if (pressed & (kButtonB | kButtonBack))
            {
                Log("System UI: the Guide's message box cancelled by {}", source);
                g->mode = Mode::kMain;
                xui::GuideMessageBoxClosed();
            }
            else
            {
                const uint32_t before = g->boxFocus;
                if ((pressed & kButtonUp) && g->boxFocus > 0)
                    g->boxFocus--;
                if ((pressed & kButtonDown) && g->boxFocus + 1 < g->boxButtons)
                    g->boxFocus++;
                if (g->boxFocus != before)
                    xui::SetFocus(g->boxFocus);
            }
            break;
        case Mode::kAchievements:
            if (xui::PanePress(pressed).kind == xui::PaneAction::kCancelled)
            {
                if (g->achievementsFromGames)
                    GuideAchievements(g, g->gamesFocus);
                else
                    GuideBack(g);
            }
            break;
        case Mode::kRecent:
        {
            const xui::QuickLaunchAction action = xui::QuickLaunchPress(pressed);
            if (action.kind == xui::QuickLaunchAction::kCancelled)
                GuideBack(g);
            else if (action.kind == xui::QuickLaunchAction::kLaunch)
            {
                // The running title closes the Guide (hud 0x913F6348; on Downloads / All too, owner 2026-10-22: the game
                // is already open); anything else (XamContentLaunchImageInternalEx, 0x913F7640) starts another program:
                // not here (owner).
                const auto& titles = g->recentTitles[std::min<uint32_t>(action.tab, 2)];
                const bool running = action.index < titles.size() && titles[action.index] == RunningTitle();
                if (running)
                    GuideClose(g, "Recent");
                else
                    Log("System UI: Guide: Recent: launching from tab {} leads out of this game: not here",
                        action.tab + 1);
            }
            break;
        }
        case Mode::kCompareGames:
        {
            // Compare Games over a player's Profile: A a title's achievements compared, B back to the Profile.
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
            {
                if (g->compareDirect)
                    GuideBack(g);
                else
                    GuideProfile(g, g->profileXuid, g->profileTab);
            }
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->compareTitles.size())
            {
                g->compareFocus = action.index;
                GuideCompareAchievements(g, 0);
            }
            break;
        }
        case Mode::kCompareAchievements:
        {
            // A title's achievements compared: A an achievement's details, B back to Compare Games' titles.
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
                GuideCompareGames(g, g->profileXuid, g->compareFocus);
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->compareAchievements.size())
            {
                g->compareAchievementFocus = action.index;
                GuideCompareAchievementDetails(g);
            }
            break;
        }
        case Mode::kPreferences:
        {
            // Up / down move, A presses (opens a scene, toggles a check box, picks a radio button), left / right
            // move a slider; B goes back to Preferences, then to the Guide (closes when a title opened it).
            constexpr uint16_t kLeft = 0x0004, kRight = 0x0008;
            if (pressed & (kLeft | kRight))
            {
                GuidePreferencePress(g, xui::PaneFocus(), (pressed & kLeft) ? -1 : 1);
                break;
            }
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
            {
                if (g->prefScene != 0)
                    GuidePreferences(g, 0, g->prefScene - 1);
                else
                    GuideBack(g);
            }
            else if (action.kind == xui::PaneAction::kChosen)
                GuidePreferencePress(g, action.index, 0);
            break;
        }
        case Mode::kFeedback:
        {
            // Submit Player Review / File Complaint's pages: A a row, B a step back, X the Code of Conduct.
            if ((pressed & 0x4000) && g->feedbackConduct)
            {
                GuideFeedbackText(g, u"Code of Conduct", kCodeOfConduct);
                break;
            }
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled && g->feedbackBack)
            {
                auto f = g->feedbackBack;
                f();
            }
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->rowActions.size())
            {
                auto f = g->rowActions[action.index];
                if (f)
                    f();
            }
            break;
        }
        case Mode::kFeedbackText:
        {
            if (xui::PanePress(pressed).kind == xui::PaneAction::kCancelled && g->feedbackAgain)
                g->feedbackAgain(g->feedbackFocus);
            break;
        }
        case Mode::kAchievementDetails:
        {
            if (xui::PanePress(pressed).kind == xui::PaneAction::kCancelled)
                GuideCompareAchievements(g, g->compareAchievementFocus);
            break;
        }
        case Mode::kGames:
        {
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
                GuideBack(g);
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->rowActions.size())
            {
                auto f = g->rowActions[action.index];
                f();
            }
            break;
        }
        case Mode::kCommunity:
        {
            g->communityFocus = xui::PaneFocus(); // the row A, X or Y acts on
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
                GuideBack(g);
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->rowActions.size())
            {
                g->communityFocus = action.index;
                auto f = g->rowActions[action.index];
                f();
            }
            else if ((pressed & 0x8000) && g->tab == GuideSession::Tab::kMessages && host::OnLive(g->user))
                GuideCreateMessage(g); // Y Create New
            // Friends: Y Change Sort, X Accept Friend Request on a request; Messages: X Delete.
            else if ((pressed & 0x8000) && g->tab == GuideSession::Tab::kFriends && host::OnLive(g->user))
            {
                g->sortByName = !g->sortByName;
                GuideCommunity(g, g->tab, xui::PaneFocus());
            }
            else if ((pressed & 0x4000) && (g->tab == GuideSession::Tab::kFriends ||
                                            g->tab == GuideSession::Tab::kMessages) &&
                     xui::PaneFocus() < g->rowX.size() && g->rowX[xui::PaneFocus()])
            {
                auto f = g->rowX[xui::PaneFocus()];
                f();
            }
            // Players: Y Add Friend on a player who is not a friend yet (X Send Feedback does nothing: no reviews).
            else if ((pressed & 0x8000) && g->tab == GuideSession::Tab::kPlayers && xui::PaneFocus() < g->rowY.size() &&
                     g->rowY[xui::PaneFocus()])
            {
                auto f = g->rowY[xui::PaneFocus()];
                f();
            }
            // In a party ("in a party.png"): X Leave Party, Y Chat Channel.
            else if ((pressed & 0xC000) && g->tab == GuideSession::Tab::kParty && live::CurrentParty(g->user))
            {
                if (pressed & 0x4000)
                {
                    live::LeaveParty(g->user);
                    GuideCommunity(g, GuideSession::Tab::kParty);
                }
                else
                    GuideToggleChatChannel(g);
            }
            // LB / RB and the d-pad or left stick left / right: the tab on the left / right, stopping at Party and
            // Players (Guide.Friends.xex's tab controller FUN_90135648: no wrap). The lists only move up and down.
            else if (pressed & (0x0300 | kButtonLeft | kButtonRight))
            {
                const int next = int(g->tab) + (pressed & (0x0100 | kButtonLeft) ? -1 : 1);
                if (next >= 0 && next < 4)
                {
                    g->communityFocus = 0;
                    GuideCommunity(g, GuideSession::Tab(next));
                }
            }
            break;
        }
        case Mode::kMessage:
        case Mode::kCompose:
        {
            // A message (B: back to Messages) and the composer (B Cancel: back where it was opened).
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
            {
                if (g->back)
                {
                    auto back = g->back;
                    back();
                }
                else
                    GuideCommunity(g, g->tab, g->communityFocus);
            }
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->rowActions.size() &&
                     g->rowActions[action.index])
            {
                auto f = g->rowActions[action.index];
                f();
            }
            break;
        }
        case Mode::kChat:
        {
            // The channels and chats: A a row (the game's or the party's channel becomes the active one; a chat
            // opens its options), X End Chat / Y Join Chat on a chat (rootscene's LegendX / LegendY), B back.
            if (pressed & (0x4000 | 0x8000))
            {
                const uint32_t row = xui::PaneFocus();
                if (row < g->chat.rows.size() && g->chat.rows[row].first == GuideSession::ChatRows::Kind::kChat)
                {
                    g->chat.options = g->chat.rows[row].second;
                    g->chat.optionsPlayer = 0;
                    GuideChatOption(g, (pressed & 0x4000) ? 1 : 0);
                }
                break;
            }
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
                GuideBack(g);
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->chat.rows.size())
            {
                const auto [kind, id] = g->chat.rows[action.index];
                if (kind == GuideSession::ChatRows::Kind::kChat)
                    GuideChatOptions(g, id);
                else
                {
                    GuideSetChannel(g, kind == GuideSession::ChatRows::Kind::kGame ? "game" : "party");
                    xui::UpdateChatList(ChatRowsFor(g));
                }
            }
            break;
        }
        case Mode::kChatOptions:
        {
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
                GuideChat(g);
            else if (action.kind == xui::PaneAction::kChosen)
                GuideChatOption(g, action.index);
            break;
        }
        case Mode::kBeacons:
        {
            auto& b = g->beacons;
            const xui::BeaconsAction a = xui::BeaconsPress(pressed);
            if (a.kind == xui::BeaconsAction::kTab)
                b.tab = a.tab;
            else if (a.kind == xui::BeaconsAction::kCancelled)
            {
                // B: Set Beacon -> My Beacons (or the title picker it came from); the picker / a game -> the tabs.
                if (b.scene == 0)
                    GuideBack(g);
                else
                    GuideBeacons(g, b.tab, 0, false);
            }
            else if (a.kind == xui::BeaconsAction::kChosen)
            {
                if (b.scene == 0 && b.tab == 0)
                {
                    if (a.index == 0)
                        GuideBeaconTitles(g);
                    else if (a.index - 1 < b.mine.size())
                    {
                        const live::Beacon beacon = b.mine[a.index - 1];
                        GuideSession::Beacons::Game gm;
                        if (const auto* known = BeaconGame(b, beacon.titleId))
                            gm = *known;
                        gm.titleId = beacon.titleId;
                        GuideSetBeacon(g, gm, true, Wide(beacon.text));
                    }
                }
                else if (b.scene == 0)
                {
                    const auto& games = b.tab == 1 ? b.myGames : b.friendsGames;
                    if (a.index < games.size())
                        GuideBeaconGame(g, games[a.index]);
                }
                else if (b.scene == 1 && a.index < b.pickerTitles.size())
                {
                    if (const auto* gm = BeaconGame(b, b.pickerTitles[a.index]))
                        GuideSetBeacon(g, *gm, false, u"");
                }
                else if (b.scene == 2 && a.index < b.detailFriends.size())
                {
                    g->profileFromCommunity = false;
                    GuideProfile(g, b.detailFriends[a.index], 0);
                }
                else if (b.scene == 3)
                {
                    if (a.index == 0)
                    {
                        // Add / Edit Comment: the keyboard (strings 10, 18; at most 40 characters).
                        const auto gm = b.setGame;
                        const bool edit = b.edit;
                        GuideKeyboard(g, xui::BeaconsString(10, u"Beacons"),
                                      BeaconsFormat(18, u"Edit your comment.\nMaximum {1} characters.", { u"40" }), 40,
                                      [g, gm, edit](const std::u16string& text) { GuideSetBeacon(g, gm, edit, text, 0); },
                                      b.comment, false, false);
                        g->back = [g, gm, edit, comment = b.comment] { GuideSetBeacon(g, gm, edit, comment, 0); };
                    }
                    else if (a.index >= 2 && a.index - 2 < b.actions.size())
                    {
                        auto f = b.actions[a.index - 2];
                        f();
                    }
                }
            }
            break;
        }
        case Mode::kVoiceMail:
        {
            // Record, Stop, Play, Done (left / right); B Cancel is Done's (sub_901047C8: btnBack as btnAccept).
            const xui::PaneAction action = xui::PanePress(pressed);
            g->voiceMail.focus = xui::PaneFocus();
            if (action.kind == xui::PaneAction::kCancelled || (action.kind == xui::PaneAction::kChosen &&
                                                               action.index == 3))
                GuideVoiceMailClose(g);
            else if (action.kind == xui::PaneAction::kChosen && action.index == 0)
                GuideVoiceMailStart(g, true);
            else if (action.kind == xui::PaneAction::kChosen && action.index == 2)
                GuideVoiceMailStart(g, false);
            else if (action.kind == xui::PaneAction::kChosen && action.index == 1)
                live::voice::StopMail(); // the ticker sees it end
            break;
        }
        case Mode::kPartyOptions:
        {
            // Left / right change the focused setting, as A does; B goes back to the party (its Party Options row).
            if (pressed & (kButtonLeft | kButtonRight))
            {
                if (xui::PaneFocus() < 2) // the Chat Channel / Party Status spinners
                    GuidePartyOption(g, xui::PaneFocus());
                break;
            }
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
                GuideCommunity(g, GuideSession::Tab::kParty, 2);
            else if (action.kind == xui::PaneAction::kChosen)
                GuidePartyOption(g, action.index);
            break;
        }
        case Mode::kMessageType:
        {
            // Create New's types (MessageType.xur): A a type, B back to Messages.
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
                GuideCommunity(g, GuideSession::Tab::kMessages, g->communityFocus);
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->rowActions.size() &&
                     g->rowActions[action.index])
            {
                auto f = g->rowActions[action.index];
                f();
            }
            break;
        }
        case Mode::kRecipients:
        {
            // Enter Gamertags: A on Enter Gamertag (or Y) types one, A on a friend checks / unchecks them, B back
            // to the composer.
            if (pressed & 0x8000)
            {
                GuideRecipientKeyboard(g);
                break;
            }
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
                GuideCompose(g, 0);
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->rowActions.size() &&
                     g->rowActions[action.index])
            {
                auto f = g->rowActions[action.index];
                f();
            }
            break;
        }
        case Mode::kFriendsOf:
        {
            // A friend's friends: A a player's Profile, B back to the friend's Personal Profile (or closed, opened
            // by XamShowFofUI).
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled && g->fofDirect)
                GuideBack(g);
            else if (action.kind == xui::PaneAction::kCancelled)
                GuideProfile(g, g->profileXuid, 1);
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->rowActions.size() &&
                     g->rowActions[action.index])
            {
                auto f = g->rowActions[action.index];
                f();
            }
            break;
        }
        case Mode::kBio:
        {
            // A player's bio: B back to their Personal Profile.
            if (xui::PanePress(pressed).kind == xui::PaneAction::kCancelled)
                GuideProfile(g, g->profileXuid, 1);
            break;
        }
        case Mode::kProfile:
        {
            using View = GuideSession::ProfileView;
            if ((pressed & 0x0300) && g->profileView == View::kPlayer) // LB / RB: the other tab
            {
                GuideProfile(g, g->profileXuid, g->profileTab ^ 1);
                break;
            }
            if (g->profileView == View::kZone && (pressed & 0x8000)) // Y More Info (yButton: GamerZoneInfo.xur)
            {
                g->profileFocus = xui::PaneFocus();
                g->profileView = View::kZoneInfo;
                xui::ShowGamerZoneInfo();
                break;
            }
            const xui::PaneAction action = xui::PanePress(pressed);
            if (g->profileView == View::kZoneInfo)
            {
                if (action.kind == xui::PaneAction::kCancelled)
                    GuideGamerZone(g, g->profileFocus);
                break;
            }
            if (g->profileView == View::kZone)
            {
                if (action.kind == xui::PaneAction::kCancelled)
                    GuideEditProfile(g, 2);
                else if (action.kind == xui::PaneAction::kChosen && action.index < 4)
                    GuideSetGamerZone(g, action.index + 1);
                break;
            }
            if (action.kind == xui::PaneAction::kCancelled)
            {
                if (g->profileView == View::kEdit)
                    GuideOwnProfile(g, 1); // back on Edit Profile
                else if (g->profileView == View::kPlayer && g->profileFromCommunity)
                    GuideCommunity(g, g->tab, g->communityFocus);
                else
                    GuideBack(g);
            }
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->rowActions.size() &&
                     g->rowActions[action.index])
            {
                auto f = g->rowActions[action.index];
                f();
            }
            break;
        }
        case Mode::kCommunityBox:
            if (pressed & kButtonA)
            {
                xui::Press(g->boxFocus);
                Log("System UI: Community: button {}", g->boxFocus);
                if (g->boxFocus < g->boxActions.size() && g->boxActions[g->boxFocus])
                {
                    auto f = g->boxActions[g->boxFocus];
                    f();
                }
                else
                    GuideReturn(g);
            }
            else if (pressed & (kButtonB | kButtonBack))
                GuideReturn(g);
            else
            {
                const uint32_t before = g->boxFocus;
                if ((pressed & kButtonUp) && g->boxFocus > 0)
                    g->boxFocus--;
                if ((pressed & kButtonDown) && g->boxFocus + 1 < g->boxButtons)
                    g->boxFocus++;
                if (g->boxFocus != before)
                    xui::SetFocus(g->boxFocus);
            }
            break;
        case Mode::kKeyboard:
        {
            const xui::KeyboardAction action = xui::KeyboardPress(pressed);
            if (action == xui::KeyboardAction::kDone && g->keyboardDone)
            {
                auto f = std::move(g->keyboardDone);
                f(xui::KeyboardText());
            }
            else if (action == xui::KeyboardAction::kDone || action == xui::KeyboardAction::kCancel)
                GuideReturn(g);
            break;
        }
        case Mode::kSignIn:
        {
            if (g->signingIn)
                break; // a profile is signing in to Xbox LIVE
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled)
                GuideBack(g);
            else if (action.kind == xui::PaneAction::kChosen && action.index < g->eligible.size())
            {
                const size_t index = g->eligible[action.index];
                const std::vector<guide::Profile> profiles = host::Profiles();
                if (index >= profiles.size())
                    break;
                GuideSignInProfile(g, index, profiles[index]);
            }
            else if (action.kind == xui::PaneAction::kChosen && action.index == g->eligible.size() + 1)
                GuideSignIn(g, DownloadProfiles());
            else if (action.kind == xui::PaneAction::kChosen)
                GuideCreateProfile(g, [g] { GuideSignIn(g); });
            break;
        }
        case Mode::kDevice:
        {
            // Create Profile's "Select a Device": A on the drive goes on to the profile's name, B back.
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled && g->createBack)
            {
                auto back = g->createBack;
                back();
            }
            else if (action.kind == xui::PaneAction::kChosen)
                GuideProfileName(g, DefaultProfileName(), true);
            break;
        }
        case Mode::kWait:
            break; // Create Profile's steps, Checking network status, Signing in run on their own
        case Mode::kJoinLive:
        {
            // hud's Join Xbox Live scene: its one button, B back where it was opened from.
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind == xui::PaneAction::kCancelled && g->joinBack)
            {
                auto back = g->joinBack;
                back();
            }
            else if (action.kind == xui::PaneAction::kChosen && !host::SignedIn(g->user))
            {
                auto toButton = [g] { GuideJoinLive(g, g->joinBack); };
                GuideCreateProfile(g, toButton);
            }
            else if (action.kind == xui::PaneAction::kChosen)
                GuideJoinLiveSignup(g);
            break;
        }
        case Mode::kSaveProfile:
        {
            // Save Profile: Join Xbox Live, Customize Profile, Done. B does nothing here (on the console it goes
            // back to the avatar choice, which this Guide does not have yet).
            const xui::PaneAction action = xui::PanePress(pressed);
            if (action.kind != xui::PaneAction::kChosen)
                break;
            if (action.index == 0)
                GuideJoinLive(g, [g] { GuideSaveProfile(g, 0); });
            else if (action.index == 1) // the dashboard's profile editor: another program (owner: stubbed)
                Log("System UI: Guide: Save Profile > Customize Profile leads to the dashboard: not here");
            else
                GuideBack(g);
            break;
        }
        }
        return done();
    }


    // ---- The Guide's Community screen (owner's captures 7_47_01 ... 7_49_59) ----
    // The console's is a LIVE-delivered module (Guide.Friends.xex, not in the system update): drawn here in
    // gamerprofile.xex's full list pane (xui::ShowCommunity) from the live server's state (live/client.h).
    // Friends: "Add Friend", then friend requests, online friends, offline ones; Messages: newest first; Party: the
    // members or "Start a Party". LB / RB switch tabs. A row opens a message box of actions (Send Message, Invite to
    // Party, Accept / Decline, Reply, Delete, Join Party, Leave Party), text goes through the virtual keyboard.

    std::u16string Wide(const std::string& utf8)
    {
        const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
        std::wstring w(size_t(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), w.data(), n);
        return std::u16string(w.begin(), w.end());
    }

    // "9 hours ago" (the console's Last online / message times).
    std::u16string Ago(int64_t unix)
    {
        const int64_t seconds = std::max<int64_t>(0, int64_t(std::time(nullptr)) - unix);
        if (seconds < 60)
            return u"just now";
        if (seconds < 3600)
            return Wide(std::format("{} minute{} ago", seconds / 60, seconds / 60 == 1 ? "" : "s"));
        if (seconds < 86400)
            return Wide(std::format("{} hour{} ago", seconds / 3600, seconds / 3600 == 1 ? "" : "s"));
        if (seconds < 2 * 86400)
            return u"yesterday";
        return Wide(std::format("{} days ago", seconds / 86400));
    }

    std::u16string Presence(const live::Friend& f)
    {
        // "guide friends list.png": a request someone sent, and one sent to someone.
        if (f.request == "incoming")
            return u"Wants to be your friend";
        if (f.request == "outgoing")
            return u"Friend request pending";
        if (f.online)
        {
            // The title, then its rich presence under it (owner's 7_49_36: "COD: Black Ops II" / "At the main
            // menu"); a presence string's own lines are joined.
            std::string rich = f.rich;
            for (size_t at; (at = rich.find('\n')) != std::string::npos;)
                rich.replace(at, 1, " - ");
            return rich.empty() ? Wide(f.title) : Wide(f.title) + u"\n" + Wide(rich);
        }
        return f.lastSeen ? u"Last online " + Ago(f.lastSeen) : u"Offline";
    }

    std::u16string Gamertag(const std::string& tag)
    {
        return Wide(tag);
    }

    // ---- The real Community scene's rows (Guide.Friends.xex 17559's list classes; NOTES session 20) ----

    // "%d" in one of the module's strings.
    std::u16string FormatCount(std::u16string format, size_t n)
    {
        if (const size_t at = format.find(u"%d"); at != std::u16string::npos)
            format.replace(at, 2, Wide(std::to_string(n)));
        return format;
    }

    // FriendsList (FUN_9011A3B8 text, FUN_9011AE10 images): 0 the gamertag, 6 the gamer picture, 3 the status icon,
    // 1 the right column (string 79 a request received, 229 one sent, "Last online ..." / 169 Offline, the title
    // or 170 Online), 8 the rich presence under the title, 9 under the gamertag the name and motto ("%s - %s",
    // owner's captures 7_47_01 / 7_49_36: "Hashim - artmaxgamer_89", ">:3").
    void FriendSlots(const live::Friend& f, const live::PublicProfile* profile, xui::CommunityRow& row)
    {
        row.slotText[0] = Gamertag(f.gamertag);
        if (profile && f.request.empty())
        {
            if (!profile->name.empty() && !profile->motto.empty())
                row.slotText[9] = Wide(profile->name + " - " + profile->motto);
            else
                row.slotText[9] = Wide(profile->name.empty() ? profile->motto : profile->name);
        }
        row.pictureSlot = 6;
        if (!f.request.empty())
            row.slotImage[3] = "friendlist_friendinvite.png";
        else if (!f.online)
            row.slotImage[3] = "friend_offline.png";
        else
            row.slotImage[3] = f.party ? "party_joinable.png" : "friend_online.png";
        if (f.request == "incoming")
            row.slotText[1] = xui::FriendsString(79, u"Wants to be your friend");
        else if (f.request == "outgoing")
            row.slotText[1] = xui::FriendsString(229, u"Friend request pending");
        else if (!f.online)
            row.slotText[1] = f.lastSeen ? u"Last online " + Ago(f.lastSeen) : xui::FriendsString(169, u"Offline");
        else
        {
            row.slotText[1] = f.title.empty() ? xui::FriendsString(170, u"Online") : Wide(f.title);
            std::string rich = f.rich;
            for (size_t at; (at = rich.find('\n')) != std::string::npos;)
                rich.replace(at, 1, " - ");
            if (!rich.empty())
                row.slotText[8] = Wide(rich);
        }
    }

    // MessageList (FUN_9011E030 text, FUN_9011E338 images): 0 the sender, 1 the text (or the type's default:
    // 79 a friend request, 86 a game invite), 3 the type's icon; a read message is a checked item (XM_GET_ITEMCHECK,
    // flag 0x10: MessageListItem's NormalCheck / FocusCheck draw its icons at half opacity).
    void MessageSlots(const live::Message& m, xui::CommunityRow& row)
    {
        row.checked = m.read;
        row.slotText[0] = Gamertag(m.fromGamertag);
        if (m.kind == "friend_request")
        {
            row.slotText[1] = m.text.empty() ? xui::FriendsString(79, u"Wants to be your friend") : Wide(m.text);
            row.slotImage[3] = "friendinvite.png";
        }
        else if (m.kind == "game_invite")
        {
            row.slotText[1] = m.text.empty() ? xui::FriendsString(86, u"Wants to play with you") : Wide(m.text);
            row.slotImage[3] = "gameinvite.png";
        }
        else if (m.kind == "chat_invite")
        {
            row.slotText[1] = xui::ChatString(10, u"Wants to Chat");
            row.slotImage[3] = "sharedres://ico_32x_Mail.png";
        }
        else if (m.kind == "party_invite")
        {
            row.slotText[1] = row.line2;
            row.slotImage[3] = "ico_32x_PartyInvite.png";
        }
        else
        {
            // INFER: a voice message without text shows Guide.Friends string 258 ("%1 sent you a voice message.").
            std::u16string line = Wide(m.text.substr(0, 60));
            if (line.empty() && m.attachment == "voice")
            {
                line = xui::FriendsString(258, u"%1 sent you a voice message.");
                if (const size_t at = line.find(u"%1"); at != std::u16string::npos)
                    line.replace(at, 2, Gamertag(m.fromGamertag));
            }
            row.slotText[1] = line;
            row.slotImage[3] = "sharedres://ico_32x_Mail.png";
        }
    }

    // PartyList (FUN_90127D48 text, FUN_90127F70 images): 11 the gamertag, 1 the title (170 Online without one),
    // 10 the gamer picture, 3 the presence icon (FUN_901156E0: player_online.png, the green controller, for a
    // member in a game, owner's "in a party.png"; the person on the dashboard), 2 the voice icon (FUN_90127F70 with
    // FUN_90137428: 0 PartyMute.png muted, 1 Voice.png talking, 3 Headset.png a headset, nothing without one as the
    // capture without a headset shows; 2 VoiceDisable.png, voice not allowed, does not happen on our LIVE), 8 / 12
    // the leader's Leader.png and Gold.png. Was empty for a member with a microphone who was not talking (owner,
    // 2026-10-16): our own row never showed one.
    // A party member's voice icon (slot 2) now: this PC's from its default recording device and its sound level,
    // another member's from the voice frames heard from them (their microphone is open, and how loud).
    std::string VoiceIcon(uint64_t xuid, bool self)
    {
        const auto has = [xuid](const std::vector<uint64_t>& xuids) {
            return std::find(xuids.begin(), xuids.end(), xuid) != xuids.end(); };
        if (self)
            return !live::voice::HasMicrophone() ? ""
                   : live::voice::Muted()       ? "PartyMute.png"
                   : live::voice::LocalTalking() ? "Voice.png"
                                                 : "Headset.png";
        return has(live::voice::Talking()) ? "Voice.png" : has(live::voice::Headsets()) ? "Headset.png" : "";
    }

    // The title in a party row (FUN_90127D48 slot 1): XamGetCachedTitleName of the member's title (this console's
    // running title for the user's own row), the name the console keeps from the title's SPA, e.g. "Minecraft" (the
    // owner's real capture; TU46's SPA string 0x8000), not the client name a port signs in with ("Minecraft: Xbox 360
    // Edition"). Ours: the running title's SPA name, else a title the user's profile has played, else the server's.
    std::u16string CachedTitleName(const live::PartyMember& m, bool self, const std::vector<host::PlayedTitle>& played)
    {
        if (self)
            if (std::u16string name = host::TitleName(); !name.empty())
                return name;
        for (const host::PlayedTitle& t : played)
            if (t.titleId == m.titleId && !t.name.empty())
                return t.name;
        return Wide(m.title);
    }

    void PartyMemberSlots(const live::PartyMember& m, bool leader, bool self, const std::u16string& title,
                          xui::CommunityRow& row)
    {
        row.slotText[11] = Gamertag(m.gamertag);
        row.slotText[1] = title.empty() ? xui::FriendsString(170, u"Online") : title;
        row.pictureSlot = 10;
        row.slotImage[3] = m.titleId != 0 && m.titleId != 0xFFFE07D1 ? "player_online.png" : "friend_online.png";
        if (const std::string voice = VoiceIcon(m.xuid, self); !voice.empty())
            row.slotImage[2] = voice;
        if (leader)
        {
            row.slotImage[8] = "Leader.png";
            row.slotImage[12] = "Gold.png";
        }
    }

    // "Last met 42 days ago" (FUN_901250A8: minutes, then hours from 60 minutes, days from 24 hours; strings
    // 131 / 132, 129 / 130, 127 "Last met yesterday" / 128; 169 Offline for a time it cannot place).
    std::u16string LastMet(int64_t met)
    {
        const int64_t seconds = int64_t(std::time(nullptr)) - met;
        if (met <= 0 || seconds < 0)
            return xui::FriendsString(169, u"Offline");
        int64_t n = seconds / 60;
        size_t index;
        const char16_t* fallback;
        if (n < 60)
        {
            n = std::max<int64_t>(n, 1);
            index = n == 1 ? 131 : 132;
            fallback = n == 1 ? u"Last met %d minute ago" : u"Last met %d minutes ago";
        }
        else if (n < 1440)
        {
            n /= 60;
            index = n == 1 ? 129 : 130;
            fallback = n == 1 ? u"Last met %d hour ago" : u"Last met %d hours ago";
        }
        else
        {
            n /= 1440;
            index = n == 1 ? 127 : 128;
            fallback = n == 1 ? u"Last met yesterday" : u"Last met %d days ago";
        }
        return FormatCount(xui::FriendsString(index, fallback), size_t(n));
    }

    // PlayersList (FUN_90125BE8 text, FUN_90124DF8 images; btn_RecentPlayers): text 0 the gamertag, 1 the title they
    // were met in, 2 "Last met ..."; images 0 the gamer picture, 1 the skin's "Reputation" visual at frame
    // (100 / 20 + rep - 1) * 20 / 100 of its 20 (XPROFILE_GAMERCARD_REP 0-100: 0 none ... 20 five stars), 2 the
    // status (player_online.png, player_offline.png; our LIVE has no away / busy / joinable sessions), 3 a review's
    // PreferredPlayer / NegativeFeedback (none: no player reviews on our LIVE).
    void PlayerSlots(const live::RecentPlayer& p, const live::PublicProfile* profile, xui::CommunityRow& row)
    {
        row.slotText[0] = Gamertag(p.gamertag);
        row.slotText[1] = Wide(p.title);
        row.slotText[2] = LastMet(p.met);
        row.pictureSlot = 0;
        const int rep = profile ? int(std::clamp(profile->reputation, 0.0f, 100.0f)) : 0;
        row.slotVisual[1] = { "Reputation", (100 / 20 + rep - 1) * 20 / 100 };
        row.slotImage[2] = p.online ? "player_online.png" : "player_offline.png";
    }

    void GuideKeyboard(const std::shared_ptr<GuideSession>& g, const std::u16string& title,
                       const std::u16string& description, size_t maxLength,
                       std::function<void(const std::u16string&)> done, const std::u16string& text = u"",
                       bool afterUnloading = false, bool gamertag = false)
    {
        g->mode = GuideSession::Mode::kKeyboard;
        g->keyboardDone = std::move(done);
        xui::ShowKeyboard(title, description, text, maxLength, afterUnloading, gamertag);
    }

    // A message box of actions over the Community screen; Back (or B) returns to it.
    void GuideCommunityBox(const std::shared_ptr<GuideSession>& g, const std::u16string& title,
                           const std::u16string& text, std::vector<std::pair<std::u16string, std::function<void()>>> buttons,
                           uint32_t focus, xui::MessageIcon icon)
    {
        g->mode = GuideSession::Mode::kCommunityBox;
        g->boxFocus = focus;
        g->boxActions.clear();
        std::vector<std::u16string> labels;
        for (auto& [label, action] : buttons)
        {
            labels.push_back(label);
            g->boxActions.push_back(std::move(action));
        }
        g->boxButtons = labels.size();
        Log("System UI: Community: \"{}\" / \"{}\"", Utf8(title), Utf8(text));
        xui::ShowMessageBox(title, text, labels, focus, icon);
    }

    // Our server's answer for a gamertag no account has (live_server.py "no such gamertag").
    bool IsNoSuchGamertag(const std::optional<std::string>& error)
    {
        return error && error->find("no such gamertag") != std::string::npos;
    }

    // The outcome of a request: a box with OK, then back to the tab.
    void GuideCommunityResult(const std::shared_ptr<GuideSession>& g, const std::u16string& title,
                              const std::optional<std::string>& error, const std::u16string& success)
    {
        GuideCommunityBox(g, title, error ? Wide("Sorry, that didn't work: " + *error + ".") : success,
                          { { u"OK", nullptr } });
    }

    // Why a profile name cannot be used, in XAM's words (sharedres://LiveProfile.xus 7-12, as createprofile.xex shows
    // them), or empty: the console's rules (letters, digits, single spaces, a letter first) and no other profile on
    // the console with that name.
    std::u16string ProfileNameProblem(const std::u16string& name)
    {
        const auto letter = [](char16_t c) { return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z'); };
        if (name.empty())
            return u"Your profile must have a name.";
        if (!letter(name[0]))
            return u"Your profile name must begin with a letter.";
        if (!std::all_of(name.begin(), name.end(),
                         [&](char16_t c) { return letter(c) || (c >= u'0' && c <= u'9') || c == u' '; }))
            return u"Your profile name can consist only of letters, numbers, and spaces.";
        if (name.find(u"  ") != std::u16string::npos)
            return u"Your profile name cannot contain two spaces in a row.";
        if (name.back() == u' ')
            return u"Your profile name cannot end with a space.";
        const std::string utf8 = Utf8(name);
        for (const guide::Profile& p : host::Profiles())
            if (_stricmp(p.gamertag.c_str(), utf8.c_str()) == 0)
                return u"The profile name '" + name + u"' is already in use. Please enter another name.";
        return u"";
    }

    // The name createprofile.xex offers: "Player%u" with the lowest number no profile on the console has.
    std::u16string DefaultProfileName()
    {
        for (uint32_t n = 1;; n++)
            if (const std::u16string name = Wide("Player" + std::to_string(n)); ProfileNameProblem(name).empty())
                return name;
    }

    // Create Profile (the signed-out Guide's button, the sign-in pane's row before Download Profile; createprofile.xex,
    // as the owner's console shows it): "Select a Device" for the profile (this PC's drive, the one device; B goes to
    // `back`), the virtual keyboard ("Enter Profile Name", up to 15 characters, "Player1" or the next free number
    // already typed; B back to the devices), then its wait scene "Creating profile", "Signing in" (the new offline
    // profile signs in to the Guide's controller), "Updating profile", one second each, then Save Profile ("You now
    // have your very own offline profile"): Join Xbox Live, Customize Profile, Done (the Guide's blades, now the
    // profile's). The console's avatar choice between the waits and Save Profile (Guide.AvatarMiniCreator.xex, 3D
    // avatars) is not here yet. A name it cannot take: a box with XAM's reason, OK opens the keyboard again on that
    // text.
    void GuideCreateProfile(const std::shared_ptr<GuideSession>& g, std::function<void()> back)
    {
        g->createBack = std::move(back);
        ULARGE_INTEGER freeBytes{}, totalBytes{};
        GetDiskFreeSpaceExW(L".", &freeBytes, &totalBytes, nullptr);
        xui::DeviceEntry drive;
        // The upright storage icon (ico_64x_BuiltInMU), as the owner's console shows its own storage in "Select a
        // Device" ("create profile.mp4"); owner's Patch Notes: not the tilted drive or USB.
        drive.kind = 2; // the memory unit's icon
        drive.name = u"Hard Drive";
        drive.freeBytes = freeBytes.QuadPart;
        drive.totalBytes = totalBytes.QuadPart;
        Log("System UI: Guide: Create Profile: Select a Device");
        g->mode = GuideSession::Mode::kDevice;
        xui::ShowDeviceSelector({ drive }, 0);
    }

    // Create Profile's steps after the name (the session's mutex held): the wait scene's texts a second each, the
    // profile signing in during "Signing in", then Save Profile. The Guide may close meanwhile; the profile stays.
    void GuideCreateProfileSteps(const std::shared_ptr<GuideSession>& g, uint64_t xuid, const std::u16string& name)
    {
        g->mode = GuideSession::Mode::kWait;
        xui::ShowProfileWait(xui::CreateProfileString(11, u"Creating profile"));
        std::thread([g, xuid, name] {
            auto step = [&g](size_t text, const char16_t* fallback) {
                std::lock_guard lock(g->mutex);
                if (g->ui->Closed())
                    return false;
                xui::ShowProfileWait(xui::CreateProfileString(text, fallback));
                return true;
            };
            Sleep(1000);
            {
                std::lock_guard lock(g->mutex);
                const std::vector<guide::Profile> profiles = host::Profiles();
                for (size_t i = 0; i < profiles.size(); i++)
                    if (profiles[i].xuid == xuid && !host::UserOfXuid(xuid))
                    {
                        host::SignIn(g->user, i);
                    }
            }
            if (!step(33, u"Signing in"))
                return;
            Sleep(1000);
            if (!step(39, u"Updating profile"))
                return;
            Sleep(1000);
            std::lock_guard lock(g->mutex);
            if (g->ui->Closed())
                return;
            Log("System UI: Guide: Create Profile: Save Profile for {}", Utf8(name));
            GuideSaveProfile(g, 0);
        }).detach();
    }

    // ---- Games & Apps > Recent (hud.xex's QuickLaunch.xur and its QL* list classes) ----

    std::mutex g_recentMutex;
    guide::RecentSources g_recent;

    uint32_t RunningTitle()
    {
        std::lock_guard lock(g_recentMutex);
        return g_recent.runningTitleId;
    }

    // XamFormatDateString's short date as the US console shows it (owner: "6/29/2017").
    std::u16string ShortDate(uint64_t fileTime)
    {
        FILETIME utc{ DWORD(fileTime), DWORD(fileTime >> 32) }, local{};
        SYSTEMTIME t{};
        FileTimeToLocalFileTime(&utc, &local);
        FileTimeToSystemTime(&local, &t);
        return Wide(std::format("{}/{}/{}", t.wMonth, t.wDay, t.wYear));
    }

    // The rows as hud's list classes make them. Games & Apps (QLRecentlyPlayedList, 0x913FBBB0): the profile's titles
    // played in the enumerator's order (12 asked, at most 6 shown), without the system's (0x584Axxxx, 0x584807DC,
    // 0x5848085B; 0x913FB448 / 0x913FB4C8): name, hud string 9 "%1!u! of %2!u! Achievements", the gamerscore, the
    // tile. Downloads (QLRecentlyDownloadedList): packages installed in the last 28 days, newest first, at most 6
    // (0x913F6F58, 0x913F63C0, 0x913F5B00): name and XamFormatDateString of the date. All (QLAllGamesList): content
    // types 2 (not the system's 0x5848xxxx / 0x584E07D2), 0x4000, 0x5000, 0x7000 and 0xD0000, alphabetical
    // (XamUniSortCmpString, 0x913FBB98). Both skip 0x584807DC / 0x5848085B.
    void GuideRecent(const std::shared_ptr<GuideSession>& g)
    {
        xui::QuickLaunchInfo info;
        for (auto& titles : g->recentTitles)
            titles.clear();
        info.signedIn = host::SignedIn(g->user).has_value();
        if (info.signedIn)
        {
            const std::u16string format = xui::HudString(9, u"%1!u! of %2!u! Achievements");
            std::function<std::vector<host::PlayedTitle>(uint32_t)> source;
            {
                std::lock_guard lock(g_recentMutex);
                source = g_recent.played;
            }
            for (const host::PlayedTitle& t : source ? source(g->user) : host::PlayedTitles(g->user))
            {
                if ((t.titleId >> 16) == 0x584A || t.titleId == 0x584807DC || t.titleId == 0x5848085B)
                    continue;
                if (info.played.size() == 12)
                    break;
                std::u16string line2 = format;
                auto put = [&line2](const char16_t* key, uint32_t value) {
                    if (const size_t at = line2.find(key); at != std::u16string::npos)
                        line2.replace(at, std::char_traits<char16_t>::length(key), Wide(std::to_string(value)));
                };
                put(u"%1!u!", t.earned);
                put(u"%2!u!", t.achievements);
                xui::QuickLaunchRow row;
                row.name = t.name;
                row.line2 = line2;
                row.right = Wide(std::to_string(t.gamerscore));
                row.picture = t.tile;
                info.played.push_back(std::move(row));
                g->recentTitles[0].push_back(t.titleId);
            }
        }
        std::vector<guide::InstalledContent> content;
        {
            std::lock_guard lock(g_recentMutex);
            if (g_recent.installed)
                content = g_recent.installed();
        }
        std::erase_if(content, [](const guide::InstalledContent& c) {
            return c.titleId == 0x584807DC || c.titleId == 0x5848085B;
        });
        FILETIME nowTime{};
        GetSystemTimeAsFileTime(&nowTime);
        const uint64_t now = uint64_t(nowTime.dwHighDateTime) << 32 | nowTime.dwLowDateTime;
        constexpr uint64_t kTwentyEightDays = 28ull * 24 * 3600 * 10000000;
        std::vector<guide::InstalledContent> recent;
        for (const guide::InstalledContent& c : content)
            if (c.installed + kTwentyEightDays >= now)
                recent.push_back(c);
        std::stable_sort(recent.begin(), recent.end(),
                         [](const guide::InstalledContent& a, const guide::InstalledContent& b) { return a.installed > b.installed; });
        if (recent.size() > 6)
            recent.resize(6);
        for (const guide::InstalledContent& c : recent)
        {
            info.downloads.push_back({ c.name, u"", ShortDate(c.installed), c.thumbnail, c.trial });
            g->recentTitles[1].push_back(c.titleId);
        }
        std::vector<guide::InstalledContent> all;
        for (const guide::InstalledContent& c : content)
        {
            const uint32_t type = c.contentType;
            if (type == 2 ? ((c.titleId >> 16) != 0x5848 && c.titleId != 0x584E07D2)
                          : (type == 0x4000 || type == 0x5000 || type == 0x7000 || type == 0xD0000))
                all.push_back(c);
        }
        std::stable_sort(all.begin(), all.end(), [](const guide::InstalledContent& a, const guide::InstalledContent& b) {
            return CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, reinterpret_cast<const wchar_t*>(a.name.c_str()),
                                  int(a.name.size()), reinterpret_cast<const wchar_t*>(b.name.c_str()),
                                  int(b.name.size())) == CSTR_LESS_THAN;
        });
        for (const guide::InstalledContent& c : all)
        {
            info.all.push_back({ c.name, u"", u"", c.thumbnail, c.trial });
            g->recentTitles[2].push_back(c.titleId);
        }
        Log("System UI: Guide: Recent ({} played, {} downloads, {} in All)", info.played.size(), info.downloads.size(),
            info.all.size());
        g->mode = GuideSession::Mode::kRecent;
        xui::ShowQuickLaunch(info);
    }

    // Save Profile for the Guide's signed-in profile (Create Profile's last scene; back from its Join Xbox Live).
    void GuideSaveProfile(const std::shared_ptr<GuideSession>& g, uint32_t focus)
    {
        const auto profile = host::SignedIn(g->user);
        if (!profile)
            return GuideBack(g);
        g->mode = GuideSession::Mode::kSaveProfile;
        xui::ShowSaveProfile(Wide(profile->gamertag), host::GamerPicture(profile->xuid), focus);
    }

    // createprofile.xex asks for the name with XamShowKeyboardUI after XamShowDeviceSelectorUI: coming from the
    // device selector (`afterUnloading`), the selector's scene goes, the big panel stays empty while vk.xex loads, then
    // the keyboard shows in it (owner's "create profile.mp4").
    void GuideProfileName(const std::shared_ptr<GuideSession>& g, const std::u16string& text, bool afterUnloading)
    {
        g->back = [g] { GuideCreateProfile(g, g->createBack); };
        GuideKeyboard(g, xui::CreateProfileString(15, u"Enter Profile Name"),
                      u"Enter a profile name. Your profile name can contain up to 15 characters.", 15,
                      [g](const std::u16string& entered) {
                          std::string error;
                          std::u16string problem = ProfileNameProblem(entered);
                          const auto xuid = problem.empty() ? host::CreateProfile(Utf8(entered), error) : std::nullopt;
                          if (problem.empty() && !xuid)
                              problem = Wide(error + ".");
                          if (!xuid)
                              return GuideCommunityBox(g, xui::CreateProfileString(13, u"Profile"), problem,
                                                       { { u"OK", [g, entered] { GuideProfileName(g, entered); } } });
                          g->back = nullptr;
                          GuideCreateProfileSteps(g, *xuid, entered);
                      },
                      text, afterUnloading);
    }

    // Join Xbox Live for an offline profile (the profile blade's Join Xbox Live, Save Profile's first button, the own
    // Profile's row, "Xbox Live Required"): hud.xex's InfoUpsellLive.xur, one big Join Xbox Live button that calls
    // XamShowLiveSignupUI (hud 0x913F05B8); B goes to `back`. With nobody signed in (XamShowLiveUpsellUI from a
    // signed-out dashboard) the button is Create Profile, as XamShowLiveSignupUI is then.
    void GuideJoinLive(const std::shared_ptr<GuideSession>& g, std::function<void()> back)
    {
        g->joinBack = std::move(back);
        Log("System UI: Guide: Join Xbox Live");
        g->mode = GuideSession::Mode::kJoinLive;
        xui::ShowJoinLive();
    }

    // XamShowLiveSignupUI, as the owner's console shows it (Guide.txt 70-74): the signup is another program
    // (Title.NewLiveSignup.xex), so createprofile.xex first asks "Exit Session" (its strings 2 / 5, Yes / No, No
    // focused; No: back to the button), then its wait scene says "Checking network status" (string 0, at least 1 s,
    // owner) while our server is tried. Not reachable: "Can't Connect" (22 / 21); Test Connection is the dashboard's
    // network test (another program: a stub), B back to the button. Reachable: the signup (Welcome to Xbox Live,
    // Microsoft account, email, password: Guide.txt 111-116).
    // It is Xbox LIVE's signup runs as the console's does (owner, 2026-10-22: Title.NewLiveSignup.xex itself, recompiled
    // in the dashboard's runtime; host::LaunchLiveSignup). A runtime that cannot run it (a game started on its own)
    // makes the profile an Xbox LIVE account at once (host::JoinLive: a generated gamertag, as the signup gives) and
    // signs it in to our server.
    void GuideJoinLiveSignup(const std::shared_ptr<GuideSession>& g)
    {
        auto toButton = [g] { GuideJoinLive(g, g->joinBack); };
        g->back = toButton;
        GuideCommunityBox(
            g, xui::CreateProfileString(2, u"Exit Session"),
            xui::CreateProfileString(5, u"To connect to Xbox Live, you must exit your current session. If you are "
                                        u"playing a game, you will lose any unsaved progress.\n\nAre you sure you "
                                        u"want to exit?"),
            { { xui::CommonString(298, u"Yes"),
                [g, toButton] {
                    if (g->connecting)
                        return;
                    g->connecting = true;
                    g->mode = GuideSession::Mode::kWait;
                    xui::ShowProfileWait(xui::CreateProfileString(0, u"Checking network status"));
                    const uint32_t user = g->user;
                    const auto shown = std::chrono::steady_clock::now() + std::chrono::seconds(1);
                    std::thread([g, user, shown, toButton] {
                        const bool reachable = live::Connect();
                        SleepUntil(shown);
                        Log("System UI: Guide: Join Xbox Live: network {}", reachable ? "reachable" : "not reachable");
                        if (!reachable)
                        {
                            std::lock_guard lock(g->mutex);
                            g->connecting = false;
                            if (g->ui->Closed())
                                return;
                            g->back = toButton;
                            GuideCommunityBox(
                                g, xui::CreateProfileString(22, u"Can't Connect"),
                                xui::CreateProfileString(21, u"Can't connect to Xbox Live. Select Test Connection to "
                                                             u"troubleshoot your connection.\n\nFor more info, go to "
                                                             u"www.xbox.com/support."),
                                { { xui::CreateProfileString(38, u"Test Connection"),
                                    [toButton] {
                                        Log("System UI: Guide: Test Connection leads to the dashboard: not here");
                                        toButton();
                                    } } },
                                0, xui::MessageIcon::kError);
                            return;
                        }
                        // The console's way: the session ends and Xbox LIVE's signup runs (host::LaunchLiveSignup does
                        // not return then). Where this runtime cannot run it, the signup's work in one step (above).
                        if (host::LaunchLiveSignup(user))
                            return;
                        const auto before = host::SignedIn(user);
                        const std::u16string tag = before ? Wide(before->gamertag) : u"";
                        const auto error = host::JoinLive(user);
                        const bool online = !error && WaitForLive(user);
                        const auto joined = host::SignedIn(user);
                        const std::u16string liveTag = joined ? Wide(joined->gamertag) : tag;
                        std::lock_guard lock(g->mutex);
                        g->connecting = false;
                        if (g->ui->Closed())
                            return;
                        g->back = [g] { GuideBack(g); };
                        if (error)
                            return GuideCommunityResult(g, xui::HudString(15, u"Join Xbox Live"), error, u"");
                        // The signup's CongratsScene: "Your free account is now active." with the gamertag.
                        std::u16string text =
                            liveTag == tag
                                ? tag + u" is now a member of Xbox Live."
                                : u"Your free account is now active.\n\nYour gamertag: " + liveTag +
                                      u"\n\nYou can change it once for free. After signup, go to the Social hub, "
                                      u"select your avatar, and then select Change Gamertag.";
                        if (!online)
                            text += u"\n\nIt could not sign in to Xbox Live yet. Use Connect to Xbox Live in the "
                                    u"Guide to try again.";
                        GuideCommunityBox(g, xui::HudString(15, u"Join Xbox Live"), text, { { u"OK", nullptr } });
                    }).detach();
                } },
              { xui::CommonString(120, u"No"), toButton } },
            1, xui::MessageIcon::kWarning);
    }

    void GuideCompose(const std::shared_ptr<GuideSession>& g, uint32_t focus);

    // Send Message / Reply: the composer to `to`, on Edit Text.
    void GuideSendMessage(const std::shared_ptr<GuideSession>& g, uint64_t to, const std::string& gamertag)
    {
        g->composeTo = { { to, gamertag } };
        g->composeText.clear();
        GuideCompose(g, 2);
    }

    // A player's Profile (owner's captures 7_47_09: a friend, 7_47_50: another player; xui::ShowGamerProfile): the
    // gamercard from our Xbox LIVE (their profile and, for a friend, presence) and the console's menu (rows per
    // FriendOptionsScene's modes, below). The Personal Profile's View Friends needs a friend (our LIVE's friends_of).
    void GuideProfile(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t tab)
    {
        const uint32_t user = g->user;
        g->mode = GuideSession::Mode::kProfile;
        g->profileView = GuideSession::ProfileView::kPlayer;
        g->back = nullptr;
        g->profileXuid = xuid;
        g->profileTab = tab;
        const std::vector<live::Friend> friends = live::Friends(user);
        const auto f = std::find_if(friends.begin(), friends.end(), [&](const live::Friend& x) { return x.xuid == xuid; });
        const bool isFriend = f != friends.end() && f->request.empty();
        const auto profile = live::GetProfile(user, xuid);
        const std::string tag = profile ? profile->gamertag : f != friends.end() ? f->gamertag : std::string();

        xui::GamerCardInfo card;
        card.gamertag = Gamertag(tag);
        if (profile)
        {
            card.gamerscore = profile->gamerscore;
            card.zone = profile->zone;
            card.reputation = profile->reputation / 20;
            card.motto = Wide(profile->motto);
            card.picture = profile->picture;
            // The Personal Profile tab (7_47_15: name, location, bio under the motto; blank when not set, 7_47_56).
            card.name = Wide(profile->name);
            card.location = Wide(profile->location);
            card.bio = Wide(profile->bio);
            SetTenure(card, profile->tenure);
        }
        if (isFriend)
        {
            card.online = f->online;
            card.title = Wide(f->title);
            std::string rich = f->rich;
            for (size_t at; (at = rich.find('\n')) != std::string::npos;)
                rich.replace(at, 1, " - ");
            card.presence = Wide(rich);
            if (!f->online && f->lastSeen)
                card.offlineSeconds = std::max<int64_t>(0, int64_t(std::time(nullptr)) - f->lastSeen);
        }

        std::vector<xui::ProfileRow> rows;
        g->rowActions.clear();
        auto add = [&](const std::u16string& text, std::function<void()> action) {
            rows.push_back({ text, bool(action) });
            g->rowActions.push_back(std::move(action));
        };
        if (tab == 0)
        {
            // Guide.Friends' FriendOptionsScene rows (table 0x90100E48, A-press FUN_901140C8): mode 0 a received request,
            // 1 a sent request, 2 a friend, 3 anyone else; FUN_90113218 / FUN_90113298 pick it. Rows our LIVE cannot
            // offer are left out as the console leaves them out (Send Gift without gifting, View Activity Feed without
            // its service URL, the title's custom actions) or greyed (Invite to Game outside a session, Private
            // Chat).
            const bool received = f != friends.end() && f->request == "incoming";
            const bool sent = f != friends.end() && f->request == "outgoing";
            const std::optional<live::Party> party = live::CurrentParty(user);
            const bool inMyParty = party && std::any_of(party->members.begin(), party->members.end(),
                                                        [&](const live::PartyMember& m) { return m.xuid == xuid; });
            const auto me = host::SignedIn(user);
            const bool leader = party && me && party->leader == me->onlineXuid;
            bool local = false;
            for (uint32_t u = 0; u < 4; u++)
                if (const auto other = host::SignedIn(u); other && other->onlineXuid == xuid)
                    local = true;
            if (f == friends.end())
                add(u"Send Friend Request", [g, user, tag] {
                    GuideCommunityResult(g, u"Send Friend Request", live::AddFriend(user, tag),
                                         u"A friend request was sent to " + Gamertag(tag) + u".");
                });
            if (received)
            {
                add(u"Accept Friend Request", [g, user, xuid, tag] {
                    GuideCommunityResult(g, u"Friend Request", live::AcceptFriend(user, xuid),
                                         Gamertag(tag) + u" is now your friend.");
                });
                add(u"Decline Friend Request", [g, user, xuid] {
                    live::DeclineFriend(user, xuid);
                    GuideCommunity(g, g->tab, g->communityFocus);
                });
            }
            // Invite to Game: while the user plays in a joinable session (the console greys it otherwise). Sent, it
            // raises XAM's "Game invite sent" toast and the Profile stays (Guide.Friends 0x90108B08:
            // XNotifyQueueUI(0x16)); no message box.
            add(xui::FriendsString(224, u"Invite to Game"),
                host::CurrentGameSession(user) ? std::function<void()>([g, user, xuid] {
                    if (const auto error = host::InviteToGame(user, xuid))
                        return GuideCommunityResult(g, xui::FriendsString(224, u"Invite to Game"), error, u"");
                    xui::QueueNotification(xui::kNotifyGameInviteSent, user, u"");
                })
                                               : std::function<void()>());
            // Invite to Party: not for a member of my party, a full party (8) or a profile signed in here.
            if (!inMyParty && !local && !(party && party->members.size() >= 8))
                add(u"Invite to Party", [g, user, xuid] {
                    if (host::ConsoleParty())
                    {
                        // the console's party (it makes the party and toasts "Party invite sent" itself)
                        if (const auto error = host::ConsolePartyInvite(user, xuid))
                            return GuideCommunityResult(g, u"Invite to Party", error, u"");
                        return GuideCommunity(g, g->tab, g->communityFocus);
                    }
                    if (!live::CurrentParty(user))
                        live::CreateParty(user);
                    if (const auto error = live::InviteToParty(user, xuid))
                        return GuideCommunityResult(g, u"Invite to Party", error, u"");
                    xui::QueueNotification(xui::kNotifyPartyInviteSent, user, u"");
                    GuideCommunity(g, GuideSession::Tab::kParty);
                });
            // Join Session In Progress: a friend in a joinable game of this title (their presence's session), after
            // the invite rows as in Guide.Friends' friend menu (row 10 of the template at 0x90100E48, string 117).
            // Joining closes the Guide: the title takes it from there (TU46: "Joining game" from its menus).
            if (isFriend && f->joinable && f->sessionId)
                add(xui::FriendsString(117, u"Join Session In Progress"), [g, user, xuid, session = f->sessionId] {
                    if (host::JoinGame(user, xuid, session, false))
                        return GuideClose(g, "Join Session In Progress");
                    GuideCommunityBox(g, xui::FriendsString(117, u"Join Session In Progress"),
                                      xui::FriendsString(71, u"Couldn't join the session in progress."),
                                      { { u"OK", nullptr } });
                });
            // Kick from Party: the leader, for another member of the party.
            if (inMyParty && leader && !local)
                add(u"Kick from Party", [g, user, xuid] {
                    if (const auto error = live::KickFromParty(user, xuid))
                        return GuideCommunityResult(g, u"Kick from Party", error, u"");
                    GuideCommunity(g, GuideSession::Tab::kParty);
                });
            // Join Party: a friend who is in a party I am not in.
            if (isFriend && f->party && !inMyParty)
                add(u"Join Party", [g, user, xuid] {
                    if (const auto error = live::JoinFriendsParty(user, xuid))
                        return GuideCommunityResult(g, u"Join Party", error, u"");
                    GuideCommunity(g, GuideSession::Tab::kParty);
                });
            // Invite to Private Chat: an online player (the server's private chats; the invitee gets "Wants to Chat"),
            // then the Chat screen with the chat.
            if (isFriend && f->online)
                add(u"Invite to Private Chat", [g, user, xuid] {
                    if (const auto error = live::InviteToChat(user, xuid))
                        return GuideCommunityResult(g, u"Invite to Private Chat", error, u"");
                    GuideChat(g);
                });
            else
                add(u"Invite to Private Chat", nullptr);
            add(u"Send Message", [g, xuid, tag] { GuideSendMessage(g, xuid, tag); });
            add(u"Compare Games", [g, xuid] { GuideCompareGames(g, xuid, 0); });
            add(u"Submit Player Review", [g, xuid] { GuidePlayerReview(g, xuid, 0); });
            add(u"File Complaint", [g, xuid] { GuideComplaint(g, xuid, 0); });
            // Mute / Unmute (strings 163 / 247): always available; the console keeps the list in XAM (XMsg 0x5800C /
            // 0x5800D), here for the run.
            const bool muted = MutedPlayers().count(xuid) != 0;
            add(muted ? u"Unmute" : u"Mute", [g, xuid, tab, muted] {
                if (muted)
                    MutedPlayers().erase(xuid);
                else
                    MutedPlayers().insert(xuid);
                Log("System UI: Guide: player {:016X} {}", xuid, muted ? "unmuted" : "muted");
                // XAM's toast (owner's captures 3_25_29 / 3_25_36: "Hijack Assassin muted" / "unmuted").
                if (const auto profile = live::GetProfile(g->user, xuid))
                    xui::QueueNotification(muted ? xui::kNotifyUnmuted : xui::kNotifyMuted, g->user,
                                           Wide(profile->gamertag));
                GuideProfile(g, xuid, tab);
            });
            if (sent)
                add(u"Cancel Friend Request", [g, user, xuid] {
                    live::RemoveFriend(user, xuid);
                    GuideCommunity(g, g->tab, g->communityFocus);
                });
            if (isFriend)
                add(u"Remove Friend", [g, user, xuid, tag] {
                    GuideCommunityBox(g, u"Remove Friend", u"Remove " + Gamertag(tag) + u" from your friends list?",
                                      { { u"Remove", [g, user, xuid] {
                                            live::RemoveFriend(user, xuid);
                                            GuideCommunity(g, g->tab, g->communityFocus);
                                        } },
                                        { u"Cancel", nullptr } });
                });
        }
        else
        {
            // View Friends: Guide.Friends.xex's FofScene.xur ("%s's Friends", string 76; owner's 7_47_34) with the
            // friend's friends from our LIVE (friends_of), for a friend only.
            if (xui::CommunitySceneAvailable() && isFriend)
                add(u"View Friends", [g, xuid, tag] { GuideFriendsOf(g, xuid, tag); });
            else
                add(u"View Friends", nullptr);
            // View Bio: Guide.Friends.xex's Bio.xur ("%s's bio", string 21; owner's 7_47_21) when it is there.
            if (xui::CommunitySceneAvailable())
                add(u"View Bio", [g, tag, bio = profile ? profile->bio : std::string()] {
                    std::u16string heading = xui::FriendsString(21, u"%s's bio");
                    if (const size_t at = heading.find(u"%s"); at != std::u16string::npos)
                        heading.replace(at, 2, Gamertag(tag));
                    g->mode = GuideSession::Mode::kBio;
                    xui::GuideKeepPosition();
                    xui::ShowBio(heading, Wide(bio));
                });
            else
                add(u"View Bio", nullptr);
        }
        Log("System UI: Profile of {} ({:016X}{}), tab {}", tag, xuid, isFriend ? ", friend" : "", tab);
        xui::ShowGamerProfile({ u"Gamer Profile", u"Personal Profile" }, tab, rows, 0, card,
                              tab == 0 ? xui::ProfilePanel::kExtended : xui::ProfilePanel::kPersonal);
    }

    // The tenure number (years on Xbox LIVE) of a card: the console's own crown<N>.png from our server's tenure
    // content (imported from the system update's FFFE07DF00000001), N clamped to 19 as XAM does (0x81729310).
    void SetTenure(xui::GamerCardInfo& card, int years)
    {
        card.tenure = years;
        if (years > 0)
            card.tenureBadge = live::GetContent("tenure", "crown" + std::to_string(std::min(years, 19)) + ".png");
    }

    // The signed-in player's own gamercard: the profile's dashboard GPD (gamerscore, zone, rep, motto, Personal
    // Profile) and gamer picture.
    xui::GamerCardInfo OwnGamerCard(uint32_t user)
    {
        xui::GamerCardInfo card;
        const auto profile = host::SignedIn(user);
        if (!profile)
            return card;
        const guide::Gamercard g = host::ReadGamercard(profile->xuid);
        card.gamertag = Gamertag(profile->gamertag);
        card.picture = host::GamerPicture(profile->xuid);
        card.gamerscore = g.gamerscore.value_or(0);
        card.zone = g.zone;
        card.reputation = g.reputation;
        card.online = host::OnLive(user);
        card.motto = g.motto;
        card.name = g.name;
        card.location = g.location;
        card.bio = g.bio;
        if (card.online)
            if (const auto own = live::GetProfile(user, profile->onlineXuid)) // the server knows the online XUID
                SetTenure(card, own->tenure);
        return card;
    }

    // Empty texts of the own card read as gamerprofile.xex's "(No motto)" ... (GamerProfile_Custom.xus #82-85).
    xui::GamerCardInfo WithPlaceholders(xui::GamerCardInfo card)
    {
        if (card.motto.empty())
            card.motto = xui::GamerProfileString(84, u"(No motto)");
        if (card.name.empty())
            card.name = xui::GamerProfileString(85, u"(No name)");
        if (card.location.empty())
            card.location = xui::GamerProfileString(83, u"(No location)");
        if (card.bio.empty())
            card.bio = xui::GamerProfileString(82, u"(No bio)");
        return card;
    }

    // The player's own Profile (owner's capture 7_42_05; gamerprofile.xex's GamerCardScene with its own menus): the
    // card with the Personal Profile under it, and meOnlineButtonGroup on our Xbox LIVE, else meOfflineButtonGroup.
    // Edit Profile works; the others (games played, reputation, game defaults, sign-in preferences, account
    // security, exercise info, joining Xbox LIVE) are not here yet and greyed.
    void GuideOwnProfile(const std::shared_ptr<GuideSession>& g, uint32_t focus)
    {
        const uint32_t user = g->user;
        if (!host::SignedIn(user))
            return GuideBack(g);
        g->mode = GuideSession::Mode::kProfile;
        g->profileView = GuideSession::ProfileView::kMe;
        g->back = nullptr;
        g->rowActions.clear();
        std::vector<xui::ProfileRow> rows;
        auto add = [&](const char16_t* text, std::function<void()> action) {
            rows.push_back({ text, bool(action) });
            g->rowActions.push_back(std::move(action));
        };
        const bool online = host::OnLive(user);
        add(u"View Games", nullptr);
        add(u"Edit Profile", [g] { GuideEditProfile(g, 0); });
        if (online)
            add(u"View Rep", nullptr);
        add(u"Game Defaults", nullptr);
        add(u"Sign-in Preferences", nullptr);
        const uint32_t joinRow = uint32_t(rows.size());
        add(online ? u"Account Security" : u"Join Xbox Live",
            online ? std::function<void()>() : [g, joinRow] { GuideJoinLive(g, [g, joinRow] { GuideOwnProfile(g, joinRow); }); });
        if (host::liveKey && host::setLiveKey) // OURS: this console's LIVE key (our server binds accounts to it)
        {
            const uint32_t keyRow = uint32_t(rows.size());
            add(u"Xbox LIVE Key", [g, keyRow] { GuideLiveKey(g, 0, keyRow); });
        }
        add(u"Manage Exercise Info", nullptr);
        Log("System UI: own Profile of user {} ({})", user, online ? "on Xbox LIVE" : "offline");
        xui::ShowGamerProfile({}, 0, rows, std::min<uint32_t>(focus, uint32_t(rows.size()) - 1),
                              WithPlaceholders(OwnGamerCard(user)), xui::ProfilePanel::kPersonal);
    }

    // ---- Xbox LIVE Key (OURS: the own Profile's "Xbox LIVE Key" row) ----
    //
    // This console's LIVE key, which our server binds the player's accounts to (the key that first signs an account in
    // owns it): a page on the feedback pages' frame (the Profile's rows at the bottom, a message at the top left, the
    // focused row's description on the right) showing the key in groups of four, with Change Key (the virtual keyboard,
    // 32 hex digits; spaces and dashes are ignored), Make a New Key (after a question: accounts stay with the old key)
    // and Copy Key (the PC's clipboard). A change is kept by the runtime (host::setLiveKey) for the next connection; a
    // player on Xbox LIVE is signed in again with it at once.

    // The key as groups of 4, `separator` between them.
    std::string GroupedKey(const std::string& key, const char* separator)
    {
        std::string out;
        for (size_t i = 0; i < key.size(); i += 4)
            out += (i ? separator : "") + key.substr(i, 4);
        return out;
    }

    // What the keyboard returned -> the 32 hex digits in upper case (spaces, tabs and dashes dropped); false when it
    // is anything else.
    bool NormalizeLiveKey(const std::u16string& text, std::string& key)
    {
        key.clear();
        for (char16_t c : text)
        {
            if (c == u' ' || c == u'-' || c == u'\t')
                continue;
            if (!((c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f') || (c >= u'A' && c <= u'F')))
                return false;
            key += char(c >= u'a' && c <= u'f' ? c - 32 : c);
        }
        return key.size() == 32;
    }

    bool CopyToClipboard(const std::string& text)
    {
        if (!OpenClipboard(nullptr))
            return false;
        bool ok = false;
        EmptyClipboard();
        if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1))
        {
            if (void* p = GlobalLock(memory))
            {
                std::memcpy(p, text.c_str(), text.size() + 1);
                GlobalUnlock(memory);
                ok = SetClipboardData(CF_TEXT, memory) != nullptr;
            }
            if (!ok)
                GlobalFree(memory);
        }
        CloseClipboard();
        return ok;
    }

    void GuideLiveKeyResult(const std::shared_ptr<GuideSession>& g, uint32_t row, uint32_t profileRow,
                            const std::u16string& text)
    {
        g->back = [g, row, profileRow] { GuideLiveKey(g, row, profileRow); };
        GuideCommunityBox(g, u"Xbox Live Key", text, { { u"OK", nullptr } });
    }

    // Keeps `key` as the console's LIVE key; a user on Xbox LIVE is signed in again (live::SetKey dropped the
    // connection), with "Signing in" meanwhile as Connect to Xbox Live shows it, and told how that went.
    void GuideApplyLiveKey(const std::shared_ptr<GuideSession>& g, const std::string& key, uint32_t row,
                           uint32_t profileRow, const std::string& oldKey, bool made)
    {
        if (!host::setLiveKey(key))
            return GuideLiveKeyResult(g, row, profileRow,
                                      u"The key could not be saved in the Key Vault; it stays as it was. Try again.");
        Log("System UI: Guide: LIVE key {}", made ? "made" : "changed");
        const std::u16string result =
            made ? Wide("Your new key is " + GroupedKey(key, " ") + ".\n\nYour old key was " + GroupedKey(oldKey, " ") +
                        ". Keep it: your accounts stay with it.")
                 : std::u16string(u"The key was changed.");
        const uint32_t user = g->user;
        const auto profile = host::SignedIn(user);
        if (!profile || !profile->liveEnabled)
            return GuideLiveKeyResult(g, row, profileRow, result + u" It is used from the next connection.");
        g->connecting = true;
        xui::GuideKeepPosition();
        g->mode = GuideSession::Mode::kWait;
        xui::ShowSignInStatus(SignInRow(*profile));
        const auto shown = std::chrono::steady_clock::now() + kLiveSignInShown;
        std::thread([g, user, shown, row, profileRow, result] {
            const auto error = live::Reconnect(user);
            const bool online = !error && WaitForLive(user);
            SleepUntil(shown);
            std::lock_guard lock(g->mutex);
            g->connecting = false;
            if (g->ui->Closed())
                return;
            std::u16string text = result;
            if (online)
                text += u" You are signed in to Xbox Live with it.";
            else
            {
                const std::string why = error ? *error : std::string("not signed in");
                Log("System UI: Guide: signing in with the new LIVE key failed: {}", why);
                if (why == "not connected")
                    text += u" Xbox Live could not be reached: the key is used at the next connection.";
                else
                    text += Wide(" Xbox Live did not sign you in with it (" + why +
                                 "): accounts that belong to another key stay with that key.");
            }
            GuideLiveKeyResult(g, row, profileRow, text);
        }).detach();
    }

    void GuideLiveKey(const std::shared_ptr<GuideSession>& g, uint32_t focus, uint32_t profileRow)
    {
        if (!host::liveKey)
            return GuideOwnProfile(g, profileRow);
        const std::string key = host::liveKey();
        g->mode = GuideSession::Mode::kFeedback;
        g->profileXuid = 0;
        g->feedbackConduct = false;
        g->feedbackBack = [g, profileRow] { GuideOwnProfile(g, profileRow); };
        g->rowActions.clear();
        std::vector<xui::ProfileRow> rows;
        xui::ProfilePage page;
        page.rowsAtBottom = true;
        auto add = [&](const char16_t* text, const char16_t* description, std::function<void()> action) {
            rows.push_back({ text, true });
            g->rowActions.push_back(std::move(action));
            page.rowDescriptions.push_back(description);
        };
        add(u"Change Key", u"Type in the key of another PC (32 hex digits) to use its Xbox Live accounts here.",
            [g, key, profileRow] {
                g->back = [g, profileRow] { GuideLiveKey(g, 0, profileRow); };
                GuideKeyboard(g, u"Xbox Live Key", u"Enter the 32 hex digits. Spaces and dashes are ignored.", 47,
                              [g, key, profileRow](const std::u16string& text) {
                                  std::string now;
                                  if (!NormalizeLiveKey(text, now))
                                      return GuideLiveKeyResult(g, 0, profileRow,
                                                                u"That is not a key. A key is 32 hex digits (0-9 and "
                                                                u"A-F); spaces and dashes are ignored.");
                                  if (now == key)
                                      return GuideLiveKey(g, 0, profileRow);
                                  GuideApplyLiveKey(g, now, 0, profileRow, key, false);
                              },
                              Wide(GroupedKey(key, " ")));
            });
        add(u"Make a New Key", u"A new random key. Your accounts stay with the old key.", [g, key, profileRow] {
            g->back = [g, profileRow] { GuideLiveKey(g, 1, profileRow); };
            GuideCommunityBox(g, u"Make a New Key",
                              u"Your Xbox Live accounts belong to the key they were first signed in with. With a new "
                              u"key they stay with the old one, and you cannot sign in to them until you enter the old "
                              u"key again. Make a new key?",
                              { { u"Make a New Key",
                                  [g, key, profileRow] {
                                      std::random_device random;
                                      std::string now;
                                      for (int i = 0; i < 4; i++)
                                          now += std::format("{:08X}", uint32_t(random()));
                                      GuideApplyLiveKey(g, now, 1, profileRow, key, true);
                                  } },
                                { u"Cancel", nullptr } },
                              1, xui::MessageIcon::kWarning);
        });
        add(u"Copy Key", u"Copies the key to this PC's clipboard.", [g, key, profileRow] {
            GuideLiveKeyResult(g, 2, profileRow,
                               CopyToClipboard(key) ? u"The key was copied to the clipboard."
                                                    : u"The key could not be copied to the clipboard.");
        });
        page.info = Wide("Your Xbox Live accounts belong to this key:\n\n" + GroupedKey(key.substr(0, 16), " ") + "\n" +
                         GroupedKey(key.substr(16), " "));
        Log("System UI: Xbox LIVE Key of user {}", g->user);
        xui::GuideKeepPosition();
        xui::ShowGamerProfile({}, 0, rows, std::min<uint32_t>(focus, uint32_t(rows.size()) - 1),
                              WithPlaceholders(OwnGamerCard(g->user)), xui::ProfilePanel::kPersonal, u"Xbox Live Key",
                              page);
    }

    // Edit Profile (7_42_23; 808_editProfile.xur): on our Xbox LIVE its onlineButtonGroup (Gamertag, Gamer Picture,
    // Gamer Zone, Motto, Avatar, Name, Location, Bio), else offlineButtonGroup (Gamer Picture, Profile Name, Avatar).
    // Motto, Name, Location and Bio open the keyboard on the current text (7_42_57) and are saved to the profile and
    // sent to our Xbox LIVE; changing the gamertag (a paid service), pictures, zones and avatars is not here yet.
    void GuideEditProfile(const std::shared_ptr<GuideSession>& g, uint32_t focus)
    {
        const uint32_t user = g->user;
        if (!host::SignedIn(user))
            return GuideBack(g);
        g->mode = GuideSession::Mode::kProfile;
        g->profileView = GuideSession::ProfileView::kEdit;
        g->back = nullptr;
        g->rowActions.clear();
        std::vector<xui::ProfileRow> rows;
        auto add = [&](const char16_t* text, std::function<void()> action) {
            rows.push_back({ text, bool(action) });
            g->rowActions.push_back(std::move(action));
        };
        const xui::GamerCardInfo card = OwnGamerCard(user);
        // A text setting: the keyboard (title, prompt and limit from gamerprofile.xex's strings), then saved; Back
        // or Done returns to this row.
        auto edit = [&](uint32_t row, uint32_t setting, size_t titleString, const char16_t* title,
                        size_t promptString, const char16_t* prompt, size_t maxLength, const std::u16string& current) {
            return [g, user, row, setting, titleString, title, promptString, prompt, maxLength, current] {
                g->back = [g, row] { GuideEditProfile(g, row); };
                GuideKeyboard(g, xui::GamerProfileString(titleString, title),
                              xui::GamerProfileString(promptString, prompt), maxLength,
                              [g, user, row, setting, current, titleString, title](const std::u16string& text) {
                                  if (text == current)
                                      return GuideEditProfile(g, row);
                                  const auto error = host::WriteGamercard(user, setting, text);
                                  if (!error)
                                      return GuideEditProfile(g, row);
                                  // Saved on the console; our Xbox LIVE did not take it (it gets it at the next
                                  // sign-in).
                                  GuideCommunityBox(g, xui::GamerProfileString(titleString, title),
                                                    Wide("Your profile was saved, but Xbox Live didn't get the "
                                                         "change: " + *error + "."),
                                                    { { u"OK", nullptr } });
                              },
                              current);
            };
        };
        if (host::OnLive(user))
        {
            add(u"Gamertag", nullptr);
            add(u"Gamer Picture", nullptr);
            add(u"Gamer Zone", [g, zone = card.zone] { GuideGamerZone(g, zone ? zone - 1 : 0); });
            add(u"Motto", edit(3, guide::kSettingMotto, 32, u"Motto", 31,
                               u"Your motto can contain up to 21 characters.", 21, card.motto));
            add(u"Avatar", nullptr);
            add(u"Name", edit(5, guide::kSettingName, 34, u"Name", 33,
                              u"Your name is visible to anyone who views your profile.", 129, card.name));
            add(u"Location", edit(6, guide::kSettingLocation, 30, u"Location", 29,
                                  u"Your location is visible to anyone who views your profile.", 40, card.location));
            add(u"Bio", edit(7, guide::kSettingBio, 28, u"Bio", 27,
                             u"Enter some information about yourself. Your bio is visible to anyone viewing your "
                             u"profile.", 499, card.bio));
        }
        else
        {
            add(u"Gamer Picture", nullptr);
            add(u"Profile Name", nullptr);
            add(u"Avatar", nullptr);
        }
        Log("System UI: Edit Profile of user {}", user);
        xui::ShowGamerProfile({}, 0, rows, std::min<uint32_t>(focus, uint32_t(rows.size()) - 1),
                              WithPlaceholders(card), xui::ProfilePanel::kPersonal, u"Edit Profile");
    }

    // Gamer Zone (7_42_50; SelectGamerzone.xur through xui::ShowGamerZone), from Edit Profile on our Xbox LIVE: the
    // focus starts on the profile's zone; A saves the focused one (host::WriteGamercard), Y shows More Info,
    // B goes back to Edit Profile's Gamer Zone row.
    void GuideGamerZone(const std::shared_ptr<GuideSession>& g, uint32_t focus)
    {
        const uint32_t user = g->user;
        if (!host::SignedIn(user))
            return GuideBack(g);
        g->mode = GuideSession::Mode::kProfile;
        g->profileView = GuideSession::ProfileView::kZone;
        g->back = nullptr;
        Log("System UI: Gamer Zone of user {}", user);
        xui::ShowGamerZone(WithPlaceholders(OwnGamerCard(user)), focus);
    }

    // A zone chosen (1-4, the list's order): saved as XPROFILE_GAMERCARD_ZONE and sent to our Xbox LIVE; back on Edit
    // Profile's Gamer Zone row.
    void GuideSetGamerZone(const std::shared_ptr<GuideSession>& g, uint32_t zone)
    {
        const uint32_t user = g->user;
        Log("System UI: gamer zone of user {} -> {}", user, zone);
        if (zone == OwnGamerCard(user).zone)
            return GuideEditProfile(g, 2);
        const auto error = host::WriteGamercard(user, guide::kSettingZone,
                                                         std::u16string(1, char16_t(u'0' + zone)));
        if (!error)
            return GuideEditProfile(g, 2);
        g->back = [g] { GuideEditProfile(g, 2); };
        GuideCommunityBox(g, u"Gamer Zone",
                          Wide("Your profile was saved, but Xbox Live didn't get the change: " + *error + "."),
                          { { u"OK", nullptr } });
    }

    void GuideFriendActions(const std::shared_ptr<GuideSession>& g, const live::Friend& f)
    {
        // A friend or a friend request opens the player's Profile (7_47_01 -> 7_47_09), a request with its Accept /
        // Decline (received) or Cancel Friend Request (sent) rows: FriendOptionsScene modes 0 / 1.
        if (f.request.empty() || f.request == "incoming" || f.request == "outgoing")
        {
            g->profileFromCommunity = true;
            return GuideProfile(g, f.xuid, 0);
        }
        const uint32_t user = g->user;
        const uint64_t xuid = f.xuid;
        const std::string tag = f.gamertag;
        std::vector<std::pair<std::u16string, std::function<void()>>> buttons;
        if (f.request == "incoming")
        {
            buttons.push_back({ u"Accept Friend Request", [g, user, xuid, tag] {
                GuideCommunityResult(g, u"Friend Request", live::AcceptFriend(user, xuid),
                                     Gamertag(tag) + u" is now your friend.");
            } });
            buttons.push_back({ u"Decline Friend Request", [g, user, xuid] {
                live::DeclineFriend(user, xuid);
                GuideCommunity(g, g->tab, g->communityFocus);
            } });
        }
        else if (f.request == "outgoing")
            buttons.push_back({ u"Cancel Friend Request", [g, user, xuid] {
                live::RemoveFriend(user, xuid);
                GuideCommunity(g, g->tab, g->communityFocus);
            } });
        else
        {
            buttons.push_back({ u"Send Message", [g, xuid, tag] { GuideSendMessage(g, xuid, tag); } });
            buttons.push_back({ u"Invite to Party", [g, user, xuid] {
                // The console starts a party if needed, invites and says so with its "Party invite sent" toast.
                if (host::ConsoleParty())
                {
                    if (const auto error = host::ConsolePartyInvite(user, xuid))
                        return GuideCommunityResult(g, u"Invite to Party", error, u"");
                    return GuideCommunity(g, g->tab, g->communityFocus);
                }
                if (!live::CurrentParty(user))
                    live::CreateParty(user);
                if (const auto error = live::InviteToParty(user, xuid))
                    return GuideCommunityResult(g, u"Invite to Party", error, u"");
                xui::QueueNotification(xui::kNotifyPartyInviteSent, user, u"");
                GuideCommunity(g, GuideSession::Tab::kParty);
            } });
            buttons.push_back({ u"Remove Friend", [g, user, xuid, tag] {
                GuideCommunityBox(g, u"Remove Friend", u"Remove " + Gamertag(tag) + u" from your friends list?",
                                  { { u"Remove", [g, user, xuid] {
                                        live::RemoveFriend(user, xuid);
                                        GuideCommunity(g, g->tab, g->communityFocus);
                                    } },
                                    { u"Cancel", nullptr } });
            } });
        }
        buttons.push_back({ u"Back", nullptr });
        GuideCommunityBox(g, Gamertag(tag), Presence(f), std::move(buttons));
    }

    // A friend's (or anyone's) gamercard from our Xbox LIVE: their profile and, for a friend, presence.
    xui::GamerCardInfo PlayerCard(uint32_t user, uint64_t xuid, const std::string& fallbackTag)
    {
        const std::vector<live::Friend> friends = live::Friends(user);
        const auto f = std::find_if(friends.begin(), friends.end(), [&](const live::Friend& x) { return x.xuid == xuid; });
        const auto profile = live::GetProfile(user, xuid);
        xui::GamerCardInfo card;
        card.gamertag = Gamertag(profile ? profile->gamertag : fallbackTag);
        if (profile)
        {
            card.gamerscore = profile->gamerscore;
            card.zone = profile->zone;
            card.reputation = profile->reputation / 20;
            card.motto = Wide(profile->motto);
            card.picture = profile->picture;
            SetTenure(card, profile->tenure);
        }
        if (f != friends.end() && f->request.empty())
        {
            card.online = f->online;
            if (!f->online && f->lastSeen)
                card.offlineSeconds = std::max<int64_t>(0, int64_t(std::time(nullptr)) - f->lastSeen); // "Offline for 3 hours"
        }
        return card;
    }

    // A message ("guide message.png"): when it came and when it expires over Reply / View Profile / Delete / Block
    // Communications (greyed: no blocking on our LIVE), the sender's gamercard and the text on the right. A party
    // invitation has Join Party in Reply's place. B: back to Messages.
    void GuideVoiceMail(const std::shared_ptr<GuideSession>& g, bool canRecord, std::vector<uint8_t> frames,
                        std::function<void(const std::vector<uint8_t>* voice)> done);

    void GuideMessageActions(const std::shared_ptr<GuideSession>& g, const live::Message& m)
    {
        const uint32_t user = g->user;
        if (!m.read)
            live::MarkMessageRead(user, m.id);
        g->mode = GuideSession::Mode::kMessage;
        g->back = nullptr;
        g->rowActions.clear();
        std::vector<xui::ProfileRow> rows;
        auto add = [&](const std::u16string& text, std::function<void()> action) {
            rows.push_back({ text, bool(action) });
            g->rowActions.push_back(std::move(action));
        };
        const uint64_t from = m.from;
        const std::string tag = m.fromGamertag;
        std::u16string text = Wide(m.text);
        // The rows by type (Guide.Friends.xex's MessageOptionsScene table 0x901025E0: a party invite Join Party,
        // Decline Party, Reply, View Profile, Block; a friend request Accept / Decline Friend Request, Reply, View
        // Profile, Block; a message Reply, View Profile, Delete, Block), the title and icon by MessageTitle.
        auto withTag = [&](size_t index, const char16_t* fallback) {
            std::u16string t = xui::FriendsString(index, fallback);
            if (const size_t at = t.find(u"%s"); at != std::u16string::npos)
                t.replace(at, 2, Gamertag(tag));
            return t;
        };
        auto remove = [g, user, id = m.id] {
            live::DeleteMessage(user, id);
            GuideCommunity(g, GuideSession::Tab::kMessages, g->communityFocus);
        };
        auto reply = [g, from, tag] { GuideSendMessage(g, from, tag); };
        auto viewProfile = [g, from] {
            g->profileFromCommunity = true;
            GuideProfile(g, from, 0);
        };
        std::u16string title = xui::FriendsString(243, u"Message");
        std::string icon = "sharedres://ico_32x_Mail.png";
        if (m.kind == "party_invite")
        {
            const std::string party = m.text;
            text = withTag(180, u"%s wants you to join an Xbox Live Party.");
            title = xui::FriendsString(242, u"Party Invite");
            icon = "ico_32x_PartyInvite.png";
            add(xui::FriendsString(4, u"Join Party"), [g, user, party, from] {
                // a console's invite (or any, inside Native Dashboard): the console's party joins it
                const auto error = host::ConsoleParty() ? host::ConsolePartyJoin(user, from) : live::JoinParty(user, party);
                if (error)
                    return GuideCommunityResult(g, u"Join Party", error, u"");
                GuideCommunity(g, GuideSession::Tab::kParty);
            });
            add(xui::FriendsString(53, u"Decline Party"), remove);
            add(xui::FriendsString(214, u"Reply"), reply);
            add(xui::FriendsString(255, u"View Profile"), viewProfile);
        }
        else if (m.kind == "chat_invite")
        {
            // A private chat invitation ("Wants to Chat"): Join Chat (that chat's channel becomes the active one),
            // Decline (End Chat on the invitation), Reply, View Profile. INFER: the rows (not read from
            // Guide.Friends' message table).
            const std::string chat = m.text;
            text = Gamertag(tag) + u" " + xui::ChatString(10, u"Wants to Chat");
            title = xui::ChatString(10, u"Wants to Chat");
            icon = "sharedres://ico_32x_Mail.png";
            add(xui::ChatString(11, u"Join Chat"), [g, user, chat] {
                if (const auto error = live::JoinChat(user, chat))
                    return GuideCommunityResult(g, xui::ChatString(11, u"Join Chat"), error, u"");
                GuideSetChannel(g, "chat:" + chat);
                GuideChat(g);
            });
            add(u"Decline", [g, user, chat, remove] {
                live::LeaveChat(user, chat);
                remove();
            });
            add(xui::FriendsString(214, u"Reply"), reply);
            add(xui::FriendsString(255, u"View Profile"), viewProfile);
        }
        else if (m.kind == "game_invite" && m.sessionId)
        {
            // Accept: the title joins the inviter's session (XN_LIVE_INVITE_ACCEPTED) and the Guide closes; the
            // invite is read.
            text = Gamertag(tag) + u" has invited you to play" + (m.titleId ? u" " + host::TitleName() : u"") + u".";
            title = xui::FriendsString(240, u"Game Invite");
            icon = "gameinvite.png";
            add(xui::FriendsString(2, u"Accept Game Invite"), [g, user, from, session = m.sessionId, id = m.id] {
                if (host::JoinGame(user, from, session, true))
                {
                    live::DeleteMessage(user, id);
                    return GuideClose(g, "game invite accepted");
                }
                GuideCommunityBox(g, xui::FriendsString(240, u"Game Invite"),
                                  xui::FriendsString(65, u"Couldn't accept game invite. The invitation is no longer "
                                                         u"available."),
                                  { { u"OK", nullptr } });
            });
            add(xui::FriendsString(52, u"Decline Game Invite"), remove);
            add(xui::FriendsString(214, u"Reply"), reply);
            add(xui::FriendsString(255, u"View Profile"), viewProfile);
        }
        else if (m.kind == "friend_request")
        {
            text = withTag(78, u"%s wants to be your friend.");
            title = xui::FriendsString(239, u"Friend Request");
            icon = "friendinvite.png";
            add(xui::FriendsString(1, u"Accept Friend Request"), [g, user, from, tag] {
                GuideCommunityResult(g, u"Friend Request", live::AcceptFriend(user, from),
                                     Gamertag(tag) + u" is now your friend.");
            });
            add(xui::FriendsString(51, u"Decline Friend Request"), [g, user, from, remove] {
                live::DeclineFriend(user, from);
                remove();
            });
            add(xui::FriendsString(214, u"Reply"), reply);
            add(xui::FriendsString(255, u"View Profile"), viewProfile);
        }
        else
        {
            // A message's rows (types 3 / 4: Play Voice, View Picture, Reply, View Profile, Delete, Block; the first
            // two only with that attachment, sub_901214E0's flags 4 / 0x800). Play Voice: Voice Mail playing it.
            if (m.attachment == "voice")
                add(xui::FriendsString(207, u"Play Voice"), [g, user, m] {
                    std::string error;
                    auto frames = live::MessageVoice(user, m.id, &error);
                    if (!frames)
                        return GuideCommunityResult(g, xui::FriendsString(207, u"Play Voice"), error, u"");
                    GuideVoiceMail(g, false, std::move(*frames), [g, m](const std::vector<uint8_t>*) {
                        GuideMessageActions(g, m);
                    });
                });
            add(xui::FriendsString(214, u"Reply"), reply);
            add(xui::FriendsString(255, u"View Profile"), viewProfile);
            add(xui::FriendsString(55, u"Delete"), remove);
        }
        // Block Communications (action 5: sub_9010A150 with its block flag): the message deleted and its sender's
        // messages no longer delivered (our LIVE's block list).
        add(xui::FriendsString(22, u"Block Communications"), [g, user, from, id = m.id] {
            live::DeleteMessage(user, id);
            if (const auto error = live::BlockCommunications(user, from))
                return GuideCommunityResult(g, xui::FriendsString(22, u"Block Communications"), error, u"");
            GuideCommunity(g, GuideSession::Tab::kMessages, g->communityFocus);
        });
        // Received when, as the console writes it (7/01/2015, 20:21), and the 30 days our LIVE keeps a message.
        const std::time_t sent = std::time_t(m.sent);
        std::tm local{};
        localtime_s(&local, &sent);
        const int64_t left = std::max<int64_t>(0, (int64_t(m.sent) + 30 * 86400 - int64_t(std::time(nullptr))) / 86400);
        xui::ProfilePage page;
        page.info = Wide(std::format("Message Received\n{}/{:02}/{}\n{:02}:{:02}\nExpires in {} day{}",
                                     local.tm_mon + 1, local.tm_mday, local.tm_year + 1900, local.tm_hour,
                                     local.tm_min, left, left == 1 ? "" : "s"));
        page.textTitle = u"Message Text";
        page.text = text;
        page.icon = icon;
        Log("System UI: Guide: message {} from {}", m.id, tag);
        xui::ShowGamerProfile({}, 0, rows, 0, PlayerCard(user, from, tag), xui::ProfilePanel::kExtended, title, page);
    }

    // The status person before a friend's presence (owner's 7_47_01: green online, orange offline; XAM's
    // ico_32x_Friend.png is 235 grey, so the factors give those colours).
    constexpr const char* kStatusIcon = "sharedres://ico_32x_Friend.png";
    constexpr uint32_t kStatusOnline = 0xFF9BE825, kStatusOffline = 0xFFF34D1A;

    void GuideCreateMessage(const std::shared_ptr<GuideSession>& g)
    {
        // Messages > Create New: the console's type list first (Guide.Friends.xex's MessageType.xur, owner's
        // 7_50_28; descriptions strings 42 / 38 / 41 / 40 / 39): Message -> the composer, Party Invite -> the Friends
        // tab to pick who (in a party), Friend Request -> the gamertag. Private chat and game invites are greyed:
        // our LIVE has neither (the console greys Game Invite outside a game too). Without the scene: the composer.
        const uint32_t user = g->user;
        auto compose = [g] {
            g->composeTo.clear();
            g->composeText.clear();
            GuideCompose(g, 0);
        };
        const bool inParty = live::CurrentParty(user).has_value();
        const std::vector<xui::MessageTypeEntry> entries = {
            { true, xui::FriendsString(42, u"Send a message to one or more people.") },
            { false, xui::FriendsString(38, u"Invite someone to chat one-on-one.") },
            { inParty, xui::FriendsString(41, u"Invite someone to your party.") },
            { false, xui::FriendsString(40, u"Invite others to play a game.") },
            { true, xui::FriendsString(39, u"Ask another player to join your friends list.") },
        };
        g->rowActions = {
            compose,
            nullptr,
            [g] { GuideCommunity(g, GuideSession::Tab::kFriends); },
            nullptr,
            [g, user] {
                GuideKeyboard(g, xui::FriendsString(12, u"Enter a Gamertag"), xui::FriendsString(11, u"Enter a gamertag."),
                              15,
                              [g, user](const std::u16string& text) {
                                  const std::string tag = Utf8(text);
                                  const auto error = tag.empty() ? std::nullopt : live::AddFriend(user, tag);
                                  if (tag.empty() || IsNoSuchGamertag(error))
                                      return GuideCommunity(g, GuideSession::Tab::kMessages, g->communityFocus);
                                  GuideCommunityResult(g, u"Friend Request", error,
                                                       u"A friend request was sent to " + text + u".");
                              },
                              u"", false, true);
            },
        };
        g->mode = GuideSession::Mode::kMessageType;
        g->back = nullptr;
        xui::GuideKeepPosition();
        if (!xui::ShowMessageCreate(entries, 0))
            compose();
    }

    // The composer ("guide send message.png", header "Message"): Change Gamertags, Add Voice and Add Picture (greyed:
    // our LIVE carries text only), Edit Text and, at the bottom, Send Message; "To:" and the text on the right. B
    // Cancel goes back to the Messages tab.
    std::u16string ComposeToText(const std::shared_ptr<GuideSession>& g)
    {
        std::u16string to;
        for (const auto& [xuid, tag] : g->composeTo)
            to += (to.empty() ? u"" : u", ") + Gamertag(tag); // RecipientsId: the names joined (FUN_9012AA88)
        return to;
    }

    // A gamertag typed in Enter Gamertags (or the composer's row without the scene): a friend joins the recipients.
    void GuideRecipientKeyboard(const std::shared_ptr<GuideSession>& g)
    {
        const uint32_t user = g->user;
        const bool scene = xui::CommunitySceneAvailable();
        GuideKeyboard(g, xui::FriendsString(12, u"Enter a Gamertag"), xui::FriendsString(11, u"Enter a gamertag."), 15,
                      [g, user, scene](const std::u16string& text) {
                          auto back = [g, scene] { scene ? GuideRecipients(g, 0) : GuideCompose(g, 0); };
                          const std::string tag = Utf8(text);
                          if (tag.empty())
                              return back();
                          for (const live::Friend& f : live::Friends(user))
                              if (f.request.empty() && _stricmp(f.gamertag.c_str(), tag.c_str()) == 0)
                              {
                                  const bool chosen = std::any_of(g->composeTo.begin(), g->composeTo.end(),
                                                                  [&](const auto& r) { return r.first == f.xuid; });
                                  if (!chosen)
                                      g->composeTo.push_back({ f.xuid, f.gamertag });
                                  return scene ? GuideRecipients(g, 0) : GuideCompose(g, 2);
                              }
                          g->back = back;
                          GuideCommunityBox(g, xui::FriendsString(10, u"Enter Gamertags"),
                                            text + u" isn't on your friends list.", { { u"OK", nullptr } });
                      },
                      u"", false, true);
        g->back = [g, scene] { scene ? GuideRecipients(g, 0) : GuideCompose(g, 0); };
    }

    // Enter Gamertags (Guide.Friends.xex's MessageRecipients.xur, MessageRecipientsScene): Enter Gamertag, then the
    // friends with check marks on the chosen ones (A toggles), the focused friend's gamercard; B back to the
    // composer with them.
    void GuideRecipients(const std::shared_ptr<GuideSession>& g, uint32_t focus)
    {
        const uint32_t user = g->user;
        g->mode = GuideSession::Mode::kRecipients;
        g->back = nullptr;
        g->rowActions.clear();
        std::vector<xui::RecipientEntry> entries;
        g->rowActions.push_back([g] { GuideRecipientKeyboard(g); });
        uint32_t index = 1;
        for (const live::Friend& f : live::Friends(user))
        {
            if (!f.request.empty())
                continue;
            xui::RecipientEntry e;
            e.gamertag = Gamertag(f.gamertag);
            e.checked = std::any_of(g->composeTo.begin(), g->composeTo.end(),
                                    [&](const auto& r) { return r.first == f.xuid; });
            e.card = PlayerCard(user, f.xuid, f.gamertag);
            entries.push_back(std::move(e));
            g->rowActions.push_back([g, xuid = f.xuid, tag = f.gamertag, index] {
                auto& to = g->composeTo;
                const auto it = std::find_if(to.begin(), to.end(), [&](const auto& r) { return r.first == xuid; });
                if (it != to.end())
                    to.erase(it);
                else if (to.size() < 100) // the module's limit
                    to.push_back({ xuid, tag });
                GuideRecipients(g, index);
            });
            index++;
        }
        xui::GuideKeepPosition();
        xui::ShowMessageRecipients(entries, focus);
    }

    // The composer ("guide send message.png"; Guide.Friends.xex's NewMessage.xur when it is there): the recipients
    // row (Enter Gamertags / Change Gamertags), Add Voice and Add Picture (greyed: our LIVE carries text only), Add /
    // Edit Text and, at the bottom, Send Message (greyed until there are recipients and text, as the module's
    // FUN_9012AD50); "To:" and the text on the right. B Cancel goes back to the Messages tab.
    // Voice Mail's view now (VoiceMailScene's buttons, info and warning by its state).
    xui::VoiceMailView VoiceMailView(const std::shared_ptr<GuideSession>& g)
    {
        const GuideSession::VoiceMail& vm = g->voiceMail;
        using Doing = GuideSession::VoiceMail::Doing;
        xui::VoiceMailView view;
        const bool busy = vm.doing != Doing::kIdle;
        view.record = vm.canRecord && !busy;
        view.play = vm.has && !busy;
        view.stop = busy;
        view.focus = vm.focus;
        view.progress = vm.progress;
        // txtInfo: string 8 for the composer, 7 for a received message (sub_90104A88).
        view.info = vm.canRecord ? xui::VoiceMailString(8, u"Record and play back your voice message, up to 15 seconds "
                                                           u"long.")
                                 : xui::VoiceMailString(7, u"Use the controls below to play the voice message.");
        // txtWarning: 12 while the composer is idle (sub_90104A28), hidden while busy (sub_901042C0 / 47C8), 11
        // after 5 s of recording without sound (sub_90104C40 -> 0x90104980), hidden once sound was heard.
        if (vm.doing == Doing::kRecording ? vm.warning == 1 : !busy && vm.canRecord)
            view.warning = vm.doing == Doing::kRecording
                ? xui::VoiceMailString(11, u"No audio detected. Remember to connect and unmute your headset.")
                : xui::VoiceMailString(12, u"Remember to connect and unmute your headset or Kinect Sensor.");
        return view;
    }

    void GuideVoiceMailTicker(const std::shared_ptr<GuideSession>& g);

    // Play (sub_901047C8's btnPlay: the voice, Stop focused) or Record (btnRecord: up to 15 s).
    void GuideVoiceMailStart(const std::shared_ptr<GuideSession>& g, bool record)
    {
        GuideSession::VoiceMail& vm = g->voiceMail;
        using Doing = GuideSession::VoiceMail::Doing;
        if (record)
        {
            live::voice::StartMailRecording();
            vm.doing = Doing::kRecording;
            vm.recordStarted = std::chrono::steady_clock::now();
            vm.warning = 0;
        }
        else
        {
            live::voice::StartMailPlayback(vm.frames);
            vm.doing = Doing::kPlaying;
        }
        vm.progress = 0;
        vm.focus = 1; // Stop
        xui::UpdateVoiceMail(VoiceMailView(g));
        GuideVoiceMailTicker(g);
    }

    // Done or B (sub_901047C8's btnAccept / btnBack): stops; the composer keeps what was recorded (its result 3 and
    // the length), a received message's voice goes back as it was.
    void GuideVoiceMailClose(const std::shared_ptr<GuideSession>& g)
    {
        GuideSession::VoiceMail& vm = g->voiceMail;
        live::voice::StopMail();
        if (vm.doing == GuideSession::VoiceMail::Doing::kRecording)
            vm.frames = live::voice::MailRecording();
        vm.doing = GuideSession::VoiceMail::Doing::kIdle;
        auto done = std::move(vm.done);
        vm.done = nullptr;
        if (done)
            done(vm.canRecord && vm.has && !vm.frames.empty() ? &vm.frames : nullptr);
    }

    // Every 100 ms while it plays or records (VoiceMailScene's timer 0x44C, sub_90104CC8): the progress bar, then
    // the end (Play focused, the bar full); the "no audio" warning while recording (sub_90104C40).
    void GuideVoiceMailTicker(const std::shared_ptr<GuideSession>& g)
    {
        if (g->voiceMail.ticker)
            return;
        g->voiceMail.ticker = true;
        std::thread([g] {
            for (;;)
            {
                Sleep(100);
                std::lock_guard lock(g->mutex);
                GuideSession::VoiceMail& vm = g->voiceMail;
                using Doing = GuideSession::VoiceMail::Doing;
                if (g->ui->Closed() || g->mode != GuideSession::Mode::kVoiceMail || vm.doing == Doing::kIdle)
                {
                    if (g->ui->Closed() || g->mode != GuideSession::Mode::kVoiceMail)
                        live::voice::StopMail();
                    vm.ticker = false;
                    return;
                }
                const live::voice::MailStatus m = live::voice::Mail();
                const bool active = vm.doing == Doing::kRecording ? m.recording : m.playing;
                if (active)
                {
                    vm.progress = m.total ? int(uint64_t(m.frames) * 100 / m.total) : 0;
                    if (vm.doing == Doing::kRecording)
                    {
                        if (m.frames)
                            vm.has = true;
                        if (m.heard)
                            vm.warning = 2;
                        else if (vm.warning == 0 &&
                                 std::chrono::steady_clock::now() - vm.recordStarted > std::chrono::seconds(5))
                            vm.warning = 1;
                    }
                }
                else
                {
                    if (vm.doing == Doing::kRecording)
                    {
                        vm.frames = live::voice::MailRecording();
                        vm.has = !vm.frames.empty();
                    }
                    vm.doing = Doing::kIdle;
                    vm.progress = 100;
                    vm.focus = vm.has ? 2 : 0; // Play (sub_90104CC8), Record when nothing was recorded
                }
                xui::UpdateVoiceMail(VoiceMailView(g));
            }
        }).detach();
    }

    // XamShowVoiceMailUI as the Guide calls it: `canRecord` for the composer's Add / Modify Voice (Record focused,
    // what it has playable), else a received message's Play Voice (it plays at once). `done` gets the voice the
    // composer keeps (nullptr: none).
    void GuideVoiceMail(const std::shared_ptr<GuideSession>& g, bool canRecord, std::vector<uint8_t> frames,
                        std::function<void(const std::vector<uint8_t>* voice)> done)
    {
        g->mode = GuideSession::Mode::kVoiceMail;
        GuideSession::VoiceMail& vm = g->voiceMail;
        vm.canRecord = canRecord;
        vm.frames = std::move(frames);
        vm.has = !vm.frames.empty();
        vm.doing = GuideSession::VoiceMail::Doing::kIdle;
        vm.warning = 0;
        vm.progress = 0;
        vm.focus = canRecord ? 0 : 2;
        vm.done = std::move(done);
        Log("System UI: Guide: Voice Mail ({}, {} ms of voice)", canRecord ? "record" : "play",
            vm.frames.size() / live::voice::kPayloadBytes * 20);
        xui::ShowVoiceMail(VoiceMailView(g));
        if (!canRecord && vm.has)
            GuideVoiceMailStart(g, false);
    }

    // ---- Chat (Guide.ChatAndMessenger.xex: QuickChatRootScene / ChatSessionList / QuickChatOptionsScene; strings its
    // Strings.xus) ----

    uint64_t OwnOnlineXuid(uint32_t user)
    {
        const auto me = host::SignedIn(user);
        return me ? me->onlineXuid : 0;
    }

    // The other players of a chat (members first, then the invited), the user left out.
    std::vector<live::ChatMember> ChatOthers(const live::Chat& c, uint64_t me)
    {
        std::vector<live::ChatMember> out;
        for (const auto* list : { &c.members, &c.invited })
            for (const live::ChatMember& m : *list)
                if (m.xuid != me)
                    out.push_back(m);
        return out;
    }

    // ChatSessionList's rows (0x90104760 text, 0x90104A80 / 0x90104B90 images): the title's game channel (its
    // name; 19 "Game"), the party's (XamStrings 0x127 "Xbox Live Party"), then each private chat: the other player
    // and its state (10 "Wants to Chat" for an invitation, 26 "Invite sent" while nobody else joined, 23 "Now
    // chatting" on its channel, else 24 "Away from chat"). The active channel has the speaker. OURS: no Kinect rows,
    // and the game row shows while a game (not the dashboard) runs.
    std::vector<xui::ChatRow> ChatRowsFor(const std::shared_ptr<GuideSession>& g)
    {
        const uint32_t user = g->user;
        const uint64_t me = OwnOnlineXuid(user);
        const std::string channel = live::VoiceChannel(user);
        const bool inParty = live::CurrentParty(user).has_value();
        auto& rows = g->chat.rows;
        rows.clear();
        std::vector<xui::ChatRow> out;
        constexpr const char* kSpeaker = "ico_32x_speaker_highlight.png";
        if (!host::TitleIsDashboard())
        {
            xui::ChatRow r;
            r.line1 = host::TitleName();
            r.line2 = xui::ChatString(19, u"Game");
            r.icon = "ico_64x_gameChannel.png";
            if (channel == "game")
                r.smallIcon = kSpeaker;
            out.push_back(r);
            rows.push_back({ GuideSession::ChatRows::Kind::kGame, "" });
        }
        {
            xui::ChatRow r;
            r.line1 = xui::CommonString(295, u"Xbox Live Party");
            r.icon = "ico_64x_partyChannel.png";
            if (channel == "party" && inParty)
                r.smallIcon = kSpeaker;
            out.push_back(r);
            rows.push_back({ GuideSession::ChatRows::Kind::kParty, "" });
        }
        for (const live::Chat& c : live::Chats(user))
        {
            const auto others = ChatOthers(c, me);
            const bool invited = std::any_of(c.invited.begin(), c.invited.end(), [me](const auto& m) { return m.xuid == me; });
            const bool joined = std::any_of(c.members.begin(), c.members.end(), [me](const auto& m) { return m.xuid != me; });
            xui::ChatRow r;
            for (const live::ChatMember& m : others)
                r.line1 += (r.line1.empty() ? u"" : u", ") + Gamertag(m.gamertag);
            if (invited)
            {
                r.line2 = xui::ChatString(10, u"Wants to Chat");
                r.icon = "ico_64x_voiceChatInvite.png";
            }
            else
            {
                r.line2 = !joined ? xui::ChatString(26, u"Invite sent")
                          : channel == "chat:" + c.id ? xui::ChatString(23, u"Now chatting")
                                                      : xui::ChatString(24, u"Away from chat");
                r.icon = "ico_64x_quickchat.png";
            }
            if (channel == "chat:" + c.id)
                r.smallIcon = kSpeaker;
            if (!others.empty())
                if (const auto profile = live::GetProfile(user, others.front().xuid))
                    r.picture = profile->picture;
            out.push_back(r);
            rows.push_back({ GuideSession::ChatRows::Kind::kChat, c.id });
        }
        return out;
    }

    void GuideChat(const std::shared_ptr<GuideSession>& g, uint32_t focus)
    {
        g->mode = GuideSession::Mode::kChat;
        xui::ShowChatList(ChatRowsFor(g), focus);
    }

    // The channel the user's voice goes to (and comes from): the party, a private chat, or the game's own chat
    // (the server's voice off: the title's voice chat has the headset, Party Options' Game Chat).
    void GuideSetChannel(const std::shared_ptr<GuideSession>& g, const std::string& channel)
    {
        if (const auto error = live::SetVoiceChannel(g->user, channel))
            Log("System UI: Chat: voice channel {}: {}", channel, *error);
        live::voice::SetGameChat(channel == "game");
        Log("System UI: Chat: the voice channel is {}", channel);
    }

    // QuickChatOptionsScene: Join Chat (an invitation, or a chat whose channel is not the active one), End Chat
    // (string 6; declines an invitation), Page Gamer (16: the invitation sent again to a player who has not joined),
    // View Profile; the other player's gamercard.
    void GuideChatOptions(const std::shared_ptr<GuideSession>& g, const std::string& id, uint32_t focus)
    {
        const uint32_t user = g->user;
        const uint64_t me = OwnOnlineXuid(user);
        const auto chats = live::Chats(user);
        const auto c = std::find_if(chats.begin(), chats.end(), [&](const live::Chat& x) { return x.id == id; });
        if (c == chats.end())
            return GuideChat(g);
        g->mode = GuideSession::Mode::kChatOptions;
        g->chat.options = id;
        const auto others = ChatOthers(*c, me);
        g->chat.optionsPlayer = others.empty() ? 0 : others.front().xuid;
        const bool invited = std::any_of(c->invited.begin(), c->invited.end(), [me](const auto& m) { return m.xuid == me; });
        const bool pending = std::any_of(c->invited.begin(), c->invited.end(), [me](const auto& m) { return m.xuid != me; });
        const bool enabled[4] = { invited || live::VoiceChannel(user) != "chat:" + id, true, !invited && pending,
                                  g->chat.optionsPlayer != 0 };
        xui::GamerCardInfo card = g->chat.optionsPlayer ? PlayerCard(user, g->chat.optionsPlayer,
                                                                     others.front().gamertag)
                                                        : xui::GamerCardInfo{};
        xui::ShowChatOptions(card, enabled, focus);
    }

    void GuideChatOption(const std::shared_ptr<GuideSession>& g, uint32_t index)
    {
        const uint32_t user = g->user;
        const std::string id = g->chat.options;
        const uint64_t player = g->chat.optionsPlayer;
        const uint64_t me = OwnOnlineXuid(user);
        const auto chats = live::Chats(user);
        const auto c = std::find_if(chats.begin(), chats.end(), [&](const live::Chat& x) { return x.id == id; });
        const bool invited = c != chats.end() &&
            std::any_of(c->invited.begin(), c->invited.end(), [me](const auto& m) { return m.xuid == me; });
        switch (index)
        {
        case 0: // Join Chat
            if (invited)
                if (const auto error = live::JoinChat(user, id))
                    return GuideCommunityResult(g, xui::ChatString(11, u"Join Chat"), error, u"");
            GuideSetChannel(g, "chat:" + id);
            return GuideChat(g);
        case 1: // End Chat
            if (const auto error = live::LeaveChat(user, id))
                return GuideCommunityResult(g, xui::ChatString(6, u"End Chat"), error, u"");
            live::voice::SetGameChat(live::VoiceChannel(user) == "game");
            return GuideChat(g);
        case 2: // Page Gamer
            if (const auto error = live::InviteToChat(user, player, id))
                return GuideCommunityResult(g, xui::ChatString(16, u"Page Gamer"), error, u"");
            return GuideChat(g);
        case 3: // View Profile
            g->profileFromCommunity = false;
            return GuideProfile(g, player, 0);
        }
    }

    // ---- Beacons & Activity (Guide.Beacons.xex: its Lua RootScene, MyBeacons, MyRecentGames, WhatsHot,
    // TitlePicker, GameDetails, SetBeacon; strings its Strings.xus) ----

    std::u16string BeaconsFormat(size_t index, const char16_t* fallback, std::initializer_list<std::u16string> args)
    {
        // Util.Format: {1}, {2} ... and %s in order.
        std::u16string t = xui::BeaconsString(index, fallback);
        int n = 1;
        for (const std::u16string& a : args)
        {
            const std::u16string key = u"{" + Wide(std::to_string(n++)) + u"}";
            if (const size_t at = t.find(key); at != std::u16string::npos)
                t.replace(at, key.size(), a);
            else if (const size_t pc = t.find(u"%s"); pc != std::u16string::npos)
                t.replace(pc, 2, a);
        }
        return t;
    }

    // MyRecentGames / WhatsHot's heat lines (strings 13-16: "%s online", "%s recently played"; the singular and
    // plural forms are the same in English).
    std::u16string HeatOnline(size_t n)
    {
        return n ? BeaconsFormat(n == 1 ? 13 : 14, u"%s online", { Wide(std::to_string(n)) }) : u"";
    }
    std::u16string HeatRecent(size_t n)
    {
        return n ? BeaconsFormat(n == 1 ? 15 : 16, u"%s recently played", { Wide(std::to_string(n)) }) : u"";
    }
    std::u16string BeaconsPlatform()
    {
        return xui::BeaconsString(54, u"Xbox 360"); // Util.GetTitlePlatformString: our games are all Xbox 360's
    }

    // Fetches what the tabs show (blocking requests: off the Guide's thread). INFER: My Activity is the user's 5
    // last games (string 41), Friends' Activity the games their friends played, most friends first, at most 10.
    void BeaconsFetch(const std::shared_ptr<GuideSession>& g)
    {
        const uint32_t user = g->user;
        GuideSession::Beacons data;
        const auto me = host::SignedIn(user);
        const uint64_t myXuid = me ? me->onlineXuid : 0;
        if (auto mine = live::Beacons(user, myXuid))
            data.mine = *mine;
        data.friends = live::Friends(user);
        std::erase_if(data.friends, [](const live::Friend& f) { return !f.request.empty(); });
        std::map<uint32_t, std::vector<uint8_t>> tiles;
        std::map<uint32_t, std::u16string> names;
        for (const host::PlayedTitle& t : host::PlayedTitles(user))
        {
            tiles[t.titleId] = t.tile;
            names[t.titleId] = t.name;
        }
        auto game = [&](uint32_t id, const std::string& name) {
            GuideSession::Beacons::Game gm;
            gm.titleId = id;
            gm.name = names.contains(id) ? names[id] : Wide(name);
            if (tiles.contains(id))
                gm.tile = tiles[id];
            return gm;
        };
        std::map<uint32_t, std::string> friendTitleNames;
        for (const live::Friend& f : data.friends)
        {
            if (auto titles = live::Titles(user, f.xuid))
                for (const live::TitlePlayed& t : *titles)
                {
                    data.friendPlayed[f.xuid][t.titleId] = t.lastPlayed;
                    friendTitleNames.try_emplace(t.titleId, t.name);
                }
            if (f.online && f.titleId)
            {
                data.friendPlayed[f.xuid].try_emplace(f.titleId, std::time(nullptr));
                friendTitleNames.try_emplace(f.titleId, f.title);
            }
        }
        if (auto fb = live::FriendsWithBeacons(user))
            for (const live::FriendBeacons& b : *fb)
                data.friendBeacons[b.xuid] = b.beacons;
        auto heat = [&](GuideSession::Beacons::Game& gm) {
            for (const live::Friend& f : data.friends)
            {
                if (data.friendPlayed[f.xuid].contains(gm.titleId))
                    gm.played.push_back(f.xuid);
                if (f.online && f.titleId == gm.titleId)
                    gm.playing.push_back(f.xuid);
            }
        };
        {
            std::vector<live::TitlePlayed> list;
            if (auto titles = live::Titles(user, myXuid))
                list = *titles;
            // The profile's own played titles (its GPD) the server has not heard of.
            for (const host::PlayedTitle& t : host::PlayedTitles(user))
                if (std::none_of(list.begin(), list.end(), [&](const auto& x) { return x.titleId == t.titleId; }))
                    list.push_back({ t.titleId, Utf8(t.name), 0, 0, 0, 0, 0 });
            // The game running now is one the user is playing (the console's profile has it as played from its
            // launch; this runtime's server record may not have it yet).
            if (const uint32_t running = RunningTitle(); running && (running >> 16) != 0xFFFE &&
                std::none_of(list.begin(), list.end(), [running](const auto& t) { return t.titleId == running; }))
                list.insert(list.begin(), { running, Utf8(host::TitleName()), 0, 0, 0, 0, int64_t(std::time(nullptr)) });
            std::erase_if(list, [](const live::TitlePlayed& t) { return (t.titleId >> 16) == 0xFFFE || !t.titleId; });
            std::stable_sort(list.begin(), list.end(),
                             [](const auto& a, const auto& b) { return a.lastPlayed > b.lastPlayed; });
            for (const live::TitlePlayed& t : list)
            {
                GuideSession::Beacons::Game gm = game(t.titleId, t.name);
                gm.lastPlayed = t.lastPlayed;
                heat(gm);
                data.myGames.push_back(std::move(gm));
            }
        }
        for (const auto& [id, name] : friendTitleNames)
        {
            if ((id >> 16) == 0xFFFE || !id)
                continue;
            GuideSession::Beacons::Game gm = game(id, name);
            heat(gm);
            for (const uint64_t x : gm.played)
                gm.lastPlayed = std::max(gm.lastPlayed, data.friendPlayed[x][id]);
            data.friendsGames.push_back(std::move(gm));
        }
        std::stable_sort(data.friendsGames.begin(), data.friendsGames.end(), [](const auto& a, const auto& b) {
            return a.played.size() != b.played.size() ? a.played.size() > b.played.size() : a.lastPlayed > b.lastPlayed;
        });
        if (data.friendsGames.size() > 10)
            data.friendsGames.resize(10);
        data.loaded = true;
        Log("System UI: Beacons: {} beacons, {} of the user's games, {} friends' games ({} friends)", data.mine.size(),
            data.myGames.size(), data.friendsGames.size(), data.friends.size());
        std::lock_guard lock(g->mutex);
        data.scene = g->beacons.scene;
        data.tab = g->beacons.tab;
        g->beacons = std::move(data);
    }

    const GuideSession::Beacons::Game* BeaconGame(const GuideSession::Beacons& b, uint32_t titleId)
    {
        for (const auto* list : { &b.myGames, &b.friendsGames })
            for (const auto& gm : *list)
                if (gm.titleId == titleId)
                    return &gm;
        return nullptr;
    }

    xui::BeaconTab BeaconTabData(const GuideSession::Beacons& b, int tab)
    {
        xui::BeaconTab t;
        t.waiting = !b.loaded;
        if (tab == 0)
        {
            // MyBeacons: "Set Beacon" (greyed with 3 set), then the beacons (MyBeacons.lua's GetText / GetImage).
            t.description = xui::BeaconsString(1, u"Beacons tell your Xbox Live and Facebook friends that you want "
                                                  u"them to join you on Xbox Live.");
            const bool full = b.mine.size() >= 3;
            xui::BeaconRow add;
            add.text = xui::BeaconsString(46, u"Set Beacon");
            add.slot[1] = full ? xui::BeaconsString(4, u"You've set all 3 of your beacons.")
                               : xui::BeaconsString(3, u"You'll be told when friends want to do the same thing.");
            add.image = "ico_64x_add.png";
            add.enabled = !full;
            t.rows.push_back(add);
            for (const live::Beacon& beacon : b.mine)
            {
                xui::BeaconRow row;
                const auto* gm = BeaconGame(b, beacon.titleId);
                row.text = gm ? gm->name : Wide(std::format("{:08X}", beacon.titleId));
                row.slot[1] = Wide(beacon.text);
                if (gm)
                {
                    row.picture = gm->tile;
                    row.slot[2] = HeatRecent(gm->played.size());
                    row.slot[3] = HeatOnline(gm->playing.size());
                }
                t.rows.push_back(row);
            }
            return t;
        }
        const auto& games = tab == 1 ? b.myGames : b.friendsGames;
        t.description = tab == 1 ? xui::BeaconsString(41, u"Your last 5 games and apps, along with who's been playing "
                                                           u"them.")
                                 : xui::BeaconsString(64, u"The games and apps your friends have been playing.");
        for (size_t i = 0; i < games.size() && (tab != 1 || i < 5); i++)
        {
            xui::BeaconRow row;
            row.text = games[i].name;
            row.slot[1] = BeaconsPlatform();
            row.slot[2] = HeatRecent(games[i].played.size());
            row.slot[3] = HeatOnline(games[i].playing.size());
            row.picture = games[i].tile;
            t.rows.push_back(row);
        }
        if (b.loaded && t.rows.empty())
            t.status = tab == 1 ? xui::BeaconsString(31, u"You don't have any recent activity.")
                                : xui::BeaconsString(65, u"Your friends haven't been playing any games or apps.");
        return t;
    }

    void GuideBeacons(const std::shared_ptr<GuideSession>& g, int tab, uint32_t focus, bool refetch)
    {
        g->mode = GuideSession::Mode::kBeacons;
        auto& b = g->beacons;
        b.scene = 0;
        b.tab = tab;
        if (refetch)
            b.loaded = false;
        std::vector<xui::BeaconTab> tabs;
        for (int i = 0; i < 3; i++)
            tabs.push_back(BeaconTabData(b, i));
        xui::ShowBeacons(tabs, tab, focus);
        if (!refetch)
            return;
        std::thread([g] {
            BeaconsFetch(g);
            std::lock_guard lock(g->mutex);
            if (g->ui->Closed() || g->mode != GuideSession::Mode::kBeacons || g->beacons.scene != 0)
                return;
            for (int i = 0; i < 3; i++)
                xui::UpdateBeaconTab(i, BeaconTabData(g->beacons, i));
        }).detach();
    }

    // "Played {1} days ago" ... "Playing now" (strings 32-40) for a friend's last time in a game.
    std::u16string PlayedAgo(int64_t when, bool now)
    {
        if (now)
            return xui::BeaconsString(40, u"Playing now");
        if (when <= 0)
            return u""; // the server has no time for it (not "Played 692 months ago")
        const int64_t s = std::max<int64_t>(0, int64_t(std::time(nullptr)) - when);
        const auto n = [](int64_t v) { return Wide(std::to_string(v)); };
        if (s >= 60LL * 86400)
            return BeaconsFormat(38, u"Played {1} months ago", { n(s / (30LL * 86400)) });
        if (s >= 30LL * 86400)
            return BeaconsFormat(39, u"Played {1} month ago", { n(1) });
        if (s >= 2LL * 86400)
            return BeaconsFormat(32, u"Played {1} days ago", { n(s / 86400) });
        if (s >= 86400)
            return xui::BeaconsString(33, u"Played yesterday");
        if (s >= 2 * 3600)
            return BeaconsFormat(34, u"Played {1} hours ago", { n(s / 3600) });
        if (s >= 3600)
            return BeaconsFormat(35, u"Played {1} hour ago", { n(1) });
        if (s >= 120)
            return BeaconsFormat(36, u"Played {1} minutes ago", { n(s / 60) });
        return BeaconsFormat(37, u"Played {1} minute ago", { n(1) });
    }

    // GameDetails: a game's friends (who played it, who is in it now, their beacon for it).
    void GuideBeaconGame(const std::shared_ptr<GuideSession>& g, const GuideSession::Beacons::Game& gm)
    {
        auto& b = g->beacons;
        b.scene = 2;
        b.detailGame = gm;
        b.detailFriends = gm.played;
        xui::BeaconListInfo info;
        info.details = true;
        info.title = gm.name;
        info.platform = BeaconsPlatform();
        info.tile = gm.tile;
        info.description = xui::BeaconsString(23, u"Your friends' activity in this game.");
        for (const uint64_t x : gm.played)
        {
            xui::BeaconRow row;
            const auto f = std::find_if(b.friends.begin(), b.friends.end(), [x](const auto& f) { return f.xuid == x; });
            row.text = f != b.friends.end() ? Gamertag(f->gamertag) : u"";
            const bool now = std::find(gm.playing.begin(), gm.playing.end(), x) != gm.playing.end();
            row.slot[2] = PlayedAgo(b.friendPlayed[x][gm.titleId], now);
            if (now)
                row.slotImage[2] = "friend_online.png";
            for (const live::Beacon& beacon : b.friendBeacons[x])
                if (beacon.titleId == gm.titleId)
                    row.slot[1] = beacon.text.empty() ? xui::BeaconsString(46, u"Set Beacon") : Wide(beacon.text);
            if (const auto profile = live::GetProfile(g->user, x))
                row.picture = profile->picture;
            info.rows.push_back(row);
        }
        if (info.rows.empty())
            info.status = xui::BeaconsString(25, u"You don't have any friends who've tried this activity.");
        xui::ShowBeaconList(info);
    }

    // TitlePicker: the user's games to set a beacon for (most recently played first).
    void GuideBeaconTitles(const std::shared_ptr<GuideSession>& g)
    {
        auto& b = g->beacons;
        b.scene = 1;
        b.pickerTitles.clear();
        xui::BeaconListInfo info;
        for (const auto& gm : b.myGames)
        {
            if (std::any_of(b.mine.begin(), b.mine.end(), [&](const live::Beacon& x) { return x.titleId == gm.titleId; }))
                continue; // it has one: My Beacons edits it
            xui::BeaconRow row;
            row.text = gm.name;
            row.slot[1] = BeaconsPlatform();
            row.picture = gm.tile;
            info.rows.push_back(row);
            b.pickerTitles.push_back(gm.titleId);
        }
        if (info.rows.empty())
            info.status = xui::BeaconsString(31, u"You don't have any recent activity.");
        xui::ShowBeaconList(info);
    }

    // SetBeacon: the comment, then Set Beacon (a new one) or Update / Remove Beacon; the result's toast (strings
    // 51 / 52, 61 / 62, 44 / 45; errors 50, 60, 43 with the status), back to My Beacons.
    void GuideSetBeacon(const std::shared_ptr<GuideSession>& g, const GuideSession::Beacons::Game& gm, bool edit,
                        const std::u16string& comment, uint32_t focus)
    {
        auto& b = g->beacons;
        b.scene = 3;
        b.setGame = gm;
        b.edit = edit;
        b.comment = comment;
        b.actions.clear();
        const uint32_t user = g->user;
        auto done = [g, user](const std::u16string& toast) {
            xui::QueueNotification(xui::kNotifyBeacons, user, toast);
            GuideBeacons(g, 0);
        };
        auto failed = [g](size_t index, const char16_t* fallback, const std::string& error) {
            GuideCommunityBox(g, xui::BeaconsString(10, u"Beacons"),
                              BeaconsFormat(index, fallback, { Wide(error) }), { { u"OK", nullptr } });
            g->back = [g] { GuideBeacons(g, 0); };
        };
        const auto name = gm.name;
        const uint32_t titleId = gm.titleId;
        xui::SetBeaconInfo info;
        info.edit = edit;
        info.comment = edit ? xui::BeaconsString(17, u"Edit Comment") : xui::BeaconsString(0, u"Add Comment");
        info.share = edit ? xui::BeaconsString(63, u"Update Social Networks") : xui::BeaconsString(53, u"Share to social networks");
        info.description = xui::BeaconsString(47, u"Include a comment with your beacon or share your beacon with "
                                                  u"friends outside Xbox Live.");
        info.title = gm.name;
        info.tile = gm.tile;
        info.platform = BeaconsPlatform();
        info.recent = HeatRecent(gm.played.size());
        info.online = HeatOnline(gm.playing.size());
        if (!comment.empty())
        {
            info.commentHeader = xui::BeaconsString(12, u"Comment");
            info.commentText = BeaconsFormat(11, u"\"%s\"", { comment });
        }
        auto set = [g, user, titleId, name, done, failed, edit] {
            const std::string text = Utf8(g->beacons.comment);
            if (const auto error = live::SetBeacon(user, titleId, "Game", text))
                return edit ? failed(60, u"Sorry, couldn't update your beacon. Try again later.\n\nStatus code: {1}", *error)
                            : failed(50, u"Sorry, couldn't set your beacon. Try again later.\n\nStatus code: {1}", *error);
            done(edit ? BeaconsFormat(62, u"Beacon updated for \\n%s", { name })
                      : BeaconsFormat(52, u"Beacon set for \\n%s", { name }));
        };
        if (edit)
        {
            info.actions = { xui::BeaconsString(59, u"Update Beacon"), xui::BeaconsString(42, u"Remove Beacon") };
            b.actions = { set, [user, titleId, name, done, failed] {
                              if (const auto error = live::DeleteBeacon(user, titleId))
                                  return failed(43, u"Sorry, couldn't remove your beacon. Try again later.\n\nStatus "
                                                    u"code: {1}", *error);
                              done(BeaconsFormat(45, u"Beacon removed for \\n%s", { name }));
                          } };
        }
        else
        {
            info.actions = { xui::BeaconsString(46, u"Set Beacon") };
            b.actions = { set };
        }
        info.focus = focus;
        g->mode = GuideSession::Mode::kBeacons;
        xui::ShowSetBeacon(info);
    }

    void GuideCompose(const std::shared_ptr<GuideSession>& g, uint32_t focus)
    {
        const uint32_t user = g->user;
        g->mode = GuideSession::Mode::kCompose;
        g->back = nullptr;
        g->rowActions.clear();
        const bool scene = xui::CommunitySceneAvailable();
        std::vector<xui::ProfileRow> rows;
        auto add = [&](const std::u16string& text, std::function<void()> action, bool enabled = true) {
            rows.push_back({ text, bool(action) && enabled });
            g->rowActions.push_back(std::move(action));
        };
        const bool haveTo = !g->composeTo.empty(), haveText = !g->composeText.empty(),
                   haveVoice = !g->composeVoice.empty();
        add(haveTo ? xui::FriendsString(160, u"Change Gamertags") : xui::FriendsString(10, u"Enter Gamertags"),
            [g, scene] {
                if (scene)
                    return GuideRecipients(g, 0);
                GuideRecipientKeyboard(g);
            });
        // Add Voice, Modify Voice once it has one (Guide.Friends 0x9012AD50: string 0xA2): Voice Mail recording.
        add(haveVoice ? xui::FriendsString(162, u"Modify Voice") : xui::FriendsString(17, u"Add Voice"), [g] {
            GuideVoiceMail(g, true, g->composeVoice, [g](const std::vector<uint8_t>* voice) {
                if (voice)
                    g->composeVoice = *voice;
                else
                    g->composeVoice.clear();
                GuideCompose(g, 1);
            });
        });
        add(haveText ? xui::FriendsString(161, u"Edit Text") : xui::FriendsString(13, u"Add Text"), [g] {
            GuideKeyboard(g, xui::FriendsString(13, u"Add Text"), xui::FriendsString(14, u"Enter your message."), 250,
                          [g](const std::u16string& text) {
                              g->composeText = text;
                              GuideCompose(g, text.empty() ? 2 : 4);
                          }, g->composeText);
            g->back = [g] { GuideCompose(g, 2); };
        });
        add(xui::FriendsString(9, u"Add Picture"), nullptr);
        add(xui::FriendsString(226, u"Send Message"), [g, user] {
            g->back = [g] { GuideCompose(g, 4); };
            if (g->composeTo.empty())
                return GuideCommunityBox(g, u"Send Message", u"Choose who gets the message (Change Gamertags).",
                                         { { u"OK", nullptr } });
            if (g->composeText.empty() && g->composeVoice.empty())
                return GuideCommunityBox(g, u"Send Message", u"Add text or voice first.", { { u"OK", nullptr } });
            std::vector<uint64_t> to;
            for (const auto& r : g->composeTo)
                to.push_back(r.first);
            const auto error = live::SendLiveMessage(user, to, Utf8(g->composeText), "text", 0, 0,
                                                     g->composeVoice.empty() ? nullptr : &g->composeVoice);
            const std::u16string names = ComposeToText(g);
            g->back = nullptr;
            if (!error)
            {
                g->composeText.clear();
                g->composeVoice.clear();
                g->composeTo.clear();
                g->tab = GuideSession::Tab::kMessages;
            }
            GuideCommunityResult(g, u"Send Message", error, u"Your message was sent to " + names + u".");
        }, !scene || (haveTo && (haveText || haveVoice))); // sub_9012AD50: text, voice or a picture
        xui::ProfilePage page;
        page.card = false;
        page.to = ComposeToText(g);
        page.textTitle = u"Message Text:";
        page.text = g->composeText;
        page.rowIcons = scene ? std::vector<std::string>{ "ico_64x_friend.png", "ico_64x_VoiceAttach.png",
                                                          "ico_64x_addEditText.png", "ico_64x_PhotoAttach.png", "" }
                              : std::vector<std::string>{ "ico_64x_friend.png", "hud.hud/ico_32x_volume.png",
                                                          "builtin:Pencil", "ico_32x_camera.PNG", "builtin:SendMail" };
        page.bottomRow = 4;
        page.legendB = u"Cancel";
        page.icon = "sharedres://ico_32x_Mail.png";
        g->tab = GuideSession::Tab::kMessages;
        xui::ShowGamerProfile({}, 0, rows, focus, {}, xui::ProfilePanel::kExtended,
                              xui::FriendsString(243, u"Message"), page);
    }

    // While the Party tab shows its members: every 150 ms their voice icons as they are now (a default recording
    // device appearing, talking, muted), redrawn in place (xui::SetCommunityRowImage); the list used to keep the icons
    // it was built with (owner, 2026-10-16: no microphone right after Start a Party, "talking" left over after an
    // invite). Ends when the Guide closes or leaves the Party tab.
    void GuideVoiceTicker(const std::shared_ptr<GuideSession>& g)
    {
        if (g->voiceTicker)
            return;
        g->voiceTicker = true;
        std::thread([g] {
            for (;;)
            {
                Sleep(150);
                std::lock_guard lock(g->mutex);
                if (g->ui->Closed() || g->mode != GuideSession::Mode::kCommunity ||
                    g->tab != GuideSession::Tab::kParty || g->partyVoice.empty())
                {
                    g->voiceTicker = false;
                    return;
                }
                for (GuideSession::PartyVoice& p : g->partyVoice)
                    if (std::string icon = VoiceIcon(p.xuid, p.self); icon != p.icon &&
                        xui::SetCommunityRowImage(uint32_t(GuideSession::Tab::kParty), p.row, 2, icon))
                        p.icon = std::move(icon);
            }
        }).detach();
    }

    void GuideCommunity(const std::shared_ptr<GuideSession>& g, GuideSession::Tab tab, uint32_t focus)
    {
        const uint32_t user = g->user;
        g->mode = GuideSession::Mode::kCommunity;
        g->back = nullptr;
        g->tab = tab;
        g->rowActions.clear();
        std::vector<xui::CommunityRow> rows;
        std::u16string message, footer, legendX, legendY;
        int counterFrom = -1, sceneButtons = 0;
        g->rowX.clear();
        g->rowY.clear();
        g->partyVoice.clear();
        std::vector<xui::CommunityTab> tabs;
        if (!host::OnLive(user))
            message = u"Sign in to Xbox Live to see your friends, messages and party.";
        else
        {
            // The tab strip's counts: party members, friends online, new messages, recent players online.
            auto friends = live::Friends(user);
            const std::vector<live::RecentPlayer> players = live::RecentPlayers(user);
            size_t playersOnline = 0;
            for (const auto& p : players)
                playersOnline += p.online;
            auto messages = live::Messages(user);
            std::stable_sort(messages.begin(), messages.end(),
                             [](const live::Message& a, const live::Message& b) { return a.sent > b.sent; }); // newest first
            const auto party = live::CurrentParty(user);
            size_t online = 0, unread = 0;
            for (const auto& f : friends)
                online += f.online && f.request.empty();
            for (const auto& m : messages)
                unread += !m.read;
            const size_t members = party ? party->members.size() : 0;
            const auto count = [](size_t n) { return Wide(std::to_string(n)); };
            const bool partyTab = tab == GuideSession::Tab::kParty, friendsTab = tab == GuideSession::Tab::kFriends,
                       messagesTab = tab == GuideSession::Tab::kMessages, playersTab = tab == GuideSession::Tab::kPlayers;
            tabs = { { "sharedres://ico_32x_StartParty.png",
                       partyTab ? Wide(std::format("Xbox Live Party ({})", members)) : count(members) },
                     { "sharedres://ico_32x_Friend.png",
                       friendsTab ? Wide(std::format("Friends ({} Online)", online)) : count(online) },
                     { "sharedres://ico_32x_Mail.png",
                       messagesTab ? Wide(std::format("Messages ({} New)", unread)) : count(unread) },
                     { "sharedres://ico_32x_controller.png",
                       playersTab ? Wide(std::format("Players ({} Online)", playersOnline)) : count(playersOnline) } };
            // The real scene's strip (Guide.Friends.xex strings 183 / 80 / 148 / 206 and "%d" on every tab).
            const size_t counts[4] = { members, online, unread, playersOnline };
            const size_t labels[4] = { 183, 80, 148, 206 };
            const char16_t* const labelFallbacks[4] = { u"Xbox Live Party (%d)", u"Friends (%d Online)",
                                                        u"Messages (%d New)", u"Players (%d Online)" };
            for (size_t i = 0; i < 4; i++)
            {
                tabs[i].label = FormatCount(xui::FriendsString(labels[i], labelFallbacks[i]), counts[i]);
                tabs[i].count = count(counts[i]);
            }

            if (friendsTab)
            {
                // Y Change Sort: requests and online friends first, or by gamertag only.
                const bool byName = g->sortByName;
                std::stable_sort(friends.begin(), friends.end(), [byName](const live::Friend& a, const live::Friend& b) {
                    auto rank = [](const live::Friend& f) {
                        return f.request == "outgoing" ? 0 : f.request == "incoming" ? 1 : f.online ? 2 : 3;
                    };
                    if (!byName && rank(a) != rank(b))
                        return rank(a) < rank(b);
                    return _stricmp(a.gamertag.c_str(), b.gamertag.c_str()) < 0;
                });
                footer = byName ? u"Sorted by gamertag" : u"Sorted by online status";
                legendY = u"Change Sort";
                counterFrom = 1;
                // "guide friends.png": Add Friend with the person and its circled plus.
                xui::CommunityRow add;
                add.line1 = u"Add Friend";
                add.icon = "builtin:AddFriend";
                // FriendsList item 0 (FUN_9011A3B8 / FUN_9011AE10): string 7 and the package's AddFriend.png.
                add.slotText[0] = xui::FriendsString(7, u"Add Friend");
                add.slotImage[2] = "AddFriend.png";
                rows.push_back(add);
                g->rowX.push_back(nullptr);
                g->rowActions.push_back([g, user] {
                    // Owner's Patch Notes (2026-10-22): the keyboard says "Enter a Gamertag" / "Enter a gamertag." only
                    // (Guide.Friends' strings 12 / 11), with a gamertag's keys only; a gamertag nobody has gives no box.
                    GuideKeyboard(g, xui::FriendsString(12, u"Enter a Gamertag"),
                                  xui::FriendsString(11, u"Enter a gamertag."), 15,
                                  [g, user](const std::u16string& text) {
                                      const std::string tag = Utf8(text);
                                      const auto error = tag.empty() ? std::nullopt : live::AddFriend(user, tag);
                                      if (tag.empty() || IsNoSuchGamertag(error))
                                          return GuideCommunity(g, g->tab, g->communityFocus);
                                      GuideCommunityResult(g, xui::FriendsString(7, u"Add Friend"), error,
                                                           u"A friend request was sent to " + text + u".");
                                  },
                                  u"", false, true);
                });
                for (const live::Friend& f : friends)
                {
                    xui::CommunityRow row;
                    row.line1 = Gamertag(f.gamertag);
                    row.right = Presence(f);
                    if (f.request.empty())
                    {
                        row.status = kStatusIcon;
                        row.statusColor = f.online ? kStatusOnline : kStatusOffline;
                    }
                    else
                    {
                        // An envelope: light for a request sent, dark for one to answer.
                        row.status = "sharedres://ico_32x_Mail.png";
                        row.statusColor = f.request == "incoming" ? 0xFF656D72 : 0xFFB9BFC3;
                    }
                    if (f.request == "incoming")
                    {
                        row.legendX = u"Accept Friend Request";
                        g->rowX.push_back([g, user, xuid = f.xuid, tag = f.gamertag] {
                            GuideCommunityResult(g, u"Friend Request", live::AcceptFriend(user, xuid),
                                                 Gamertag(tag) + u" is now your friend.");
                        });
                    }
                    else
                        g->rowX.push_back(nullptr);
                    const auto profile = live::GetProfile(user, f.xuid);
                    if (profile)
                    {
                        row.picture = profile->picture;
                        row.line2 = Wide(profile->motto);
                    }
                    FriendSlots(f, profile ? &*profile : nullptr, row);
                    rows.push_back(std::move(row));
                    g->rowActions.push_back([g, f] { GuideFriendActions(g, f); });
                }
            }
            else if (messagesTab)
            {
                // 7_50_04: "Create New" first, Y Create New.
                legendY = u"Create New";
                // "guide messages.png": Create New, then the sender, an envelope (dark: not read yet) and the text;
                // X Delete.
                legendX = u"Delete";
                xui::CommunityRow create;
                create.line1 = u"Create New";
                create.slotText[0] = xui::FriendsString(43, u"Create New"); // MessageList item 0 (FUN_9011E030)
                rows.push_back(create);
                g->rowActions.push_back([g] { GuideCreateMessage(g); });
                g->rowX.push_back(nullptr);
                for (const live::Message& m : messages)
                {
                    xui::CommunityRow row;
                    row.line1 = Gamertag(m.fromGamertag);
                    row.line2 = m.kind == "party_invite" ? u"Party invitation" : Wide(m.text.substr(0, 60));
                    row.status = m.kind == "party_invite" ? "sharedres://ico_32x_StartParty.png"
                                                          : "sharedres://ico_32x_Mail.png";
                    row.statusColor = m.read ? 0xFFA9AFB3 : 0xFF333A40;
                    MessageSlots(m, row);
                    rows.push_back(std::move(row));
                    g->rowActions.push_back([g, m] { GuideMessageActions(g, m); });
                    g->rowX.push_back([g, user, id = m.id] {
                        live::DeleteMessage(user, id);
                        GuideCommunity(g, g->tab, xui::PaneFocus());
                    });
                }
            }
            else if (partyTab)
            {
                if (!party)
                {
                    // "start a party.png": the one row, the explanation under it.
                    xui::CommunityRow start;
                    start.line1 = xui::FriendsString(234, u"Start a Party");
                    rows.push_back(start);
                    sceneButtons = 1;
                    g->rowActions.push_back([g, user] {
                        const auto error = live::CreateParty(user);
                        if (error)
                            return GuideCommunityResult(g, u"Start a Party", error, u"");
                        GuideCommunity(g, GuideSession::Tab::kParty);
                    });
                    message = xui::FriendsString(195, u"Start a new party. A party is a group of players that can "
                                                      u"play games and chat together.");
                }
                else
                {
                    // "in a party.png": Invite Players to Party, Invite Party to Game (greyed: no game session to
                    // invite to yet), Party Options with the chat channel, then the members (picture, gamertag, the
                    // controller when in a game, the title, the leader's mark); X Leave Party, Y Chat Channel.
                    legendX = u"Leave Party";
                    legendY = u"Chat Channel";
                    sceneButtons = 3; // btnInvite, btnInviteParty, btnSettings over the member list
                    xui::CommunityRow invite;
                    invite.line1 = xui::FriendsString(114, u"Invite Players to Party");
                    rows.push_back(invite);
                    g->rowActions.push_back([g] { GuideCommunity(g, GuideSession::Tab::kFriends); });
                    xui::CommunityRow game;
                    game.line1 = u"Invite Party to Game";
                    game.enabled = false;
                    rows.push_back(game);
                    g->rowActions.push_back([] {});
                    xui::CommunityRow options;
                    options.line1 = std::u16string(u"Party Options:  ") +
                                    (live::voice::GameChat() ? u"Game Chat" : u"Party Chat");
                    rows.push_back(options);
                    g->rowActions.push_back([g] { GuidePartyOptions(g, 0); });
                    const auto me = host::SignedIn(user);
                    const auto played = host::PlayedTitles(user);
                    for (const live::PartyMember& m : party->members)
                    {
                        const bool self = me && me->onlineXuid == m.xuid;
                        const std::u16string title = CachedTitleName(m, self, played);
                        g->partyVoice.push_back({ uint32_t(rows.size()), m.xuid, self, VoiceIcon(m.xuid, self) });
                        xui::CommunityRow row;
                        row.member = true;
                        row.leader = m.xuid == party->leader;
                        row.line1 = Gamertag(m.gamertag);
                        row.right = title;
                        if (m.titleId != 0 && m.titleId != 0xFFFE07D1) // in a game, not on the dashboard
                        {
                            row.status = "sharedres://ico_32x_controller.png";
                            row.statusColor = 0xFF92C542;
                        }
                        if (const auto profile = live::GetProfile(user, m.xuid))
                            row.picture = profile->picture;
                        PartyMemberSlots(m, row.leader, self, title, row);
                        rows.push_back(std::move(row));
                        const uint64_t xuid = m.xuid;
                        if (me && me->onlineXuid == xuid)
                            g->rowActions.push_back([] {});
                        else
                            g->rowActions.push_back([g, xuid] {
                                g->profileFromCommunity = true;
                                GuideProfile(g, xuid, 0);
                            });
                    }
                }
            }
            else if (playersTab)
            {
                // 7_50_12: the players met (our LIVE's recent_players: the same party, or the same game at the same
                // time), newest first; A their Profile, X Send Feedback (no player reviews on our LIVE: nothing),
                // Y Add Friend (a friend request to the focused player).
                legendX = xui::FriendsString(222, u"Send Feedback");
                legendY = xui::FriendsString(7, u"Add Friend");
                std::set<uint64_t> known;
                for (const live::Friend& f : friends)
                    known.insert(f.xuid);
                for (const live::RecentPlayer& p : players)
                {
                    xui::CommunityRow row;
                    row.line1 = Gamertag(p.gamertag);
                    row.right = Wide(p.title) + u"\n" + LastMet(p.met);
                    row.status = kStatusIcon;
                    row.statusColor = p.online ? kStatusOnline : kStatusOffline;
                    const auto profile = live::GetProfile(user, p.xuid);
                    if (profile)
                        row.picture = profile->picture;
                    PlayerSlots(p, profile ? &*profile : nullptr, row);
                    rows.push_back(std::move(row));
                    g->rowActions.push_back([g, xuid = p.xuid] {
                        g->profileFromCommunity = true;
                        GuideProfile(g, xuid, 0);
                    });
                    g->rowX.push_back(nullptr);
                    if (known.contains(p.xuid)) // a friend already, or a request either way
                        g->rowY.push_back(nullptr);
                    else
                        g->rowY.push_back([g, user, tag = p.gamertag] {
                            GuideCommunityResult(g, xui::FriendsString(7, u"Add Friend"), live::AddFriend(user, tag),
                                                 u"A friend request was sent to " + Gamertag(tag) + u".");
                        });
                }
            }
        }
        Log("System UI: Guide: Community tab {} ({} rows)", int(tab), rows.size());
        xui::GuideKeepPosition();
        // The Party and Messages tabs list one-line rows, half the Friends / Players rows' height (captures 7_49_59,
        // 7_50_04, partychat.mp4: 28 units against 46; owner 2026-10-16).
        const bool oneLine = tab == GuideSession::Tab::kParty || tab == GuideSession::Tab::kMessages;
        xui::CommunityOptions options;
        options.footer = footer;
        options.legendX = legendX;
        options.legendY = legendY;
        options.layout = oneLine ? xui::CommunityLayout::kOneLine : xui::CommunityLayout::kTwoLine;
        options.counterFrom = counterFrom;
        options.sceneButtons = sceneButtons;
        xui::ShowCommunity(u"Community", tabs, uint32_t(tab),
                           rows, std::min<uint32_t>(focus, rows.empty() ? 0 : uint32_t(rows.size() - 1)), message,
                           options);
        if (!g->partyVoice.empty())
            GuideVoiceTicker(g);
    }

    // Party Options ("party settings party chat.png", "... game chat.png", "... invite only.png"): Chat Channel
    // (Party Chat / Game Chat), Party Status (Open to Friends / Invite Only; the leader's to change) and Leave Party,
    // under the "Party Options" header without tabs.
    void GuidePartyOptions(const std::shared_ptr<GuideSession>& g, uint32_t focus)
    {
        const auto party = live::CurrentParty(g->user);
        if (!party)
            return GuideCommunity(g, GuideSession::Tab::kParty);
        g->mode = GuideSession::Mode::kPartyOptions;
        g->back = nullptr;
        {
            // Guide.Friends.xex's PartySettings.xur: strings 174 / 82 (channel), 267 / 266 (the leader's Party
            // Status spinner), 119 / 118 (another member's status).
            const auto me = host::SignedIn(g->user);
            const bool leader = me && me->onlineXuid == party->leader;
            const std::u16string channel = live::voice::GameChat() ? xui::FriendsString(82, u"Game Chat")
                                                                   : xui::FriendsString(174, u"Party Chat");
            const std::u16string status =
                party->inviteOnly ? xui::FriendsString(leader ? 266 : 118, u"Invite Only")
                                  : xui::FriendsString(leader ? 267 : 119, u"Open to Friends");
            xui::GuideKeepPosition();
            g->partyScene = xui::ShowPartySettings(channel, status, leader, std::min<uint32_t>(focus, 2));
            if (g->partyScene)
                return;
        }
        std::vector<xui::CommunityRow> rows(3);
        rows[0].line1 = u"Chat Channel";
        rows[0].value = live::voice::GameChat() ? u"Game Chat" : u"Party Chat";
        rows[1].line1 = u"Party Status";
        rows[1].value = party->inviteOnly ? u"Invite Only" : u"Open to Friends";
        const auto me = host::SignedIn(g->user);
        rows[1].enabled = me && me->onlineXuid == party->leader;
        rows[2].line1 = u"Leave Party";
        xui::GuideKeepPosition();
        xui::CommunityOptions options;
        options.layout = xui::CommunityLayout::kOneLine;
        xui::ShowCommunity(u"Party Options", {}, 0, rows, std::min<uint32_t>(focus, 2), u"", options);
    }

    // A on (or left / right over) a Party Options row.
    void GuidePartyOption(const std::shared_ptr<GuideSession>& g, uint32_t index)
    {
        const uint32_t user = g->user;
        if (index == 0)
        {
            live::voice::SetGameChat(!live::voice::GameChat());
            Log("System UI: Guide: party chat channel: {}", live::voice::GameChat() ? "Game Chat" : "Party Chat");
            return GuidePartyOptions(g, 0);
        }
        if (index == 1)
        {
            const auto party = live::CurrentParty(user);
            const auto me = host::SignedIn(user);
            if (!party || !me || me->onlineXuid != party->leader)
                return; // only the leader sets who may join
            if (const auto error = live::SetPartyInviteOnly(user, !party->inviteOnly))
                Log("System UI: Guide: Party Status: {}", *error);
            return GuidePartyOptions(g, 1);
        }
        if (index == 2)
        {
            live::LeaveParty(user);
            GuideCommunity(g, GuideSession::Tab::kParty);
        }
    }

    // Y on the party tab: Party Chat <-> Game Chat.
    void GuideToggleChatChannel(const std::shared_ptr<GuideSession>& g)
    {
        live::voice::SetGameChat(!live::voice::GameChat());
        GuideCommunity(g, GuideSession::Tab::kParty, xui::PaneFocus());
    }

    // Compare Games (XamShowGamesUI with another player; gamerprofile.xex's GameShowcaseYouScene): the titles either
    // of us has played, theirs from our Xbox LIVE (titles_of, published at each sign-in), mine from my profile; the
    // other player's order first (most recent first), then mine they have not played. Gamerscores per title, the totals
    // from the two gamercards.
    void GuideCompareGames(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t focus)
    {
        const uint32_t user = g->user;
        const auto me = host::SignedIn(user);
        if (!me)
            return;
        const std::vector<live::TitleSummary> theirs = live::TitlesOf(user, xuid);
        const std::vector<host::PlayedTitle> mine = host::PlayedTitles(user);
        const auto profile = live::GetProfile(user, xuid);
        std::vector<xui::CompareGameRow> rows;
        g->compareTitles.clear();
        std::set<uint32_t> listed;
        auto score = [](uint32_t gamerscore) { return Wide(std::to_string(gamerscore)); };
        for (const live::TitleSummary& t : theirs)
        {
            xui::CompareGameRow row;
            row.name = Wide(t.name);
            row.theirs = score(t.gamerscore);
            row.mine = u"--"; // not played (owner's capture 3_14_10)
            row.tile = t.tile;
            GuideSession::CompareTitle title{ t.titleId, row.name, t.gamerscore, 0 };
            for (const host::PlayedTitle& m : mine)
                if (m.titleId == t.titleId)
                {
                    row.mine = score(m.gamerscore);
                    title.mine = m.gamerscore;
                    if (row.tile.empty())
                        row.tile = m.tile;
                }
            listed.insert(t.titleId);
            rows.push_back(std::move(row));
            g->compareTitles.push_back(std::move(title));
        }
        for (const host::PlayedTitle& m : mine)
            if (!listed.count(m.titleId))
            {
                rows.push_back({ m.name, u"--", score(m.gamerscore), m.tile });
                g->compareTitles.push_back({ m.titleId, m.name, 0, m.gamerscore });
            }
        g->profileXuid = xuid;
        g->mode = GuideSession::Mode::kCompareGames;
        g->rowActions.clear();
        Log("System UI: Guide: Compare Games with {:016X}: {} of theirs, {} of mine, {} rows", xuid, theirs.size(),
            mine.size(), rows.size());
        xui::GuideKeepPosition();
        xui::ShowCompareGames(profile ? profile->picture : std::vector<uint8_t>(), profile ? profile->gamerscore : 0,
                              host::GamerPicture(me->xuid), host::ReadGamercard(me->xuid).gamerscore.value_or(0), rows,
                              focus);
    }

    // A Compare Games title's achievements (gamerprofile.xex's YouAchievementsScene): mine from my profile's GPD
    // (in its order, with the SPA's images), theirs from our Xbox LIVE (title_achievements_of), matched by name; the
    // ones only they have (a title I have not played) in their order after.
    void GuideCompareAchievements(const std::shared_ptr<GuideSession>& g, uint32_t focus)
    {
        if (g->compareFocus >= g->compareTitles.size())
            return;
        const uint32_t user = g->user;
        const auto me = host::SignedIn(user);
        if (!me)
            return;
        const GuideSession::CompareTitle& title = g->compareTitles[g->compareFocus];
        const std::vector<live::AchievementSummary> theirs = live::TitleAchievementsOf(user, g->profileXuid,
                                                                                        title.titleId);
        std::vector<xui::AchievementEntry> mine;
        const std::vector<host::PlayedTitle> played = host::PlayedTitles(user);
        if (std::any_of(played.begin(), played.end(),
                        [&](const host::PlayedTitle& t) { return t.titleId == title.titleId; }))
            mine = host::PlayedTitleAchievements(user, title.titleId);
        std::vector<GuideSession::CompareAchievement>& list = g->compareAchievements;
        list.clear();
        std::vector<bool> matched(theirs.size());
        for (const xui::AchievementEntry& m : mine)
        {
            GuideSession::CompareAchievement a{ m.label, m.description, m.unachieved, m.gamerscore, false, m.earned,
                                               m.showUnachieved, m.image };
            for (size_t i = 0; i < theirs.size(); i++)
                if (!matched[i] && Wide(theirs[i].name) == m.label)
                {
                    matched[i] = true;
                    a.theirs = theirs[i].earned;
                    break;
                }
            list.push_back(std::move(a));
        }
        for (size_t i = 0; i < theirs.size(); i++)
            if (!matched[i])
                list.push_back({ Wide(theirs[i].name), Wide(theirs[i].description), Wide(theirs[i].unachieved),
                                 theirs[i].gamerscore, theirs[i].earned, false, theirs[i].shown, {} });
        std::vector<xui::CompareAchievementRow> rows;
        for (const GuideSession::CompareAchievement& a : list)
            rows.push_back({ a.name, a.theirs, a.mine, a.shown, a.gamerscore, a.image });
        const auto profile = live::GetProfile(user, g->profileXuid);
        g->mode = GuideSession::Mode::kCompareAchievements;
        g->rowActions.clear();
        Log("System UI: Guide: Compare achievements of {:08X} with {:016X}: {} of theirs, {} of mine, {} rows",
            title.titleId, g->profileXuid, theirs.size(), mine.size(), rows.size());
        xui::GuideKeepPosition();
        xui::ShowCompareAchievements(title.name, profile ? profile->picture : std::vector<uint8_t>(), title.theirs,
                                     host::GamerPicture(me->xuid), title.mine, rows, focus);
    }

    // View Friends (a friend's Personal Profile) / XamShowFofUI: Guide.Friends.xex's FofScene.xur ("%s's Friends",
    // string 76; owner's 7_47_34) with the friend's friends from our LIVE (friends_of).
    void GuideFriendsOf(const std::shared_ptr<GuideSession>& g, uint64_t xuid, const std::string& tag)
    {
        const uint32_t user = g->user;
        g->profileXuid = xuid;
        std::u16string heading = xui::FriendsString(76, u"%s's Friends");
        if (const size_t at = heading.find(u"%s"); at != std::u16string::npos)
            heading.replace(at, 2, Gamertag(tag));
        std::vector<xui::CommunityRow> rows;
        g->rowActions.clear();
        for (const live::Friend& f : live::FriendsOf(user, xuid))
        {
            xui::CommunityRow row;
            const auto profile = live::GetProfile(user, f.xuid);
            if (profile)
                row.picture = profile->picture;
            FriendSlots(f, profile ? &*profile : nullptr, row);
            rows.push_back(std::move(row));
            const auto me = host::SignedIn(user);
            const uint64_t other = f.xuid;
            if (me && me->onlineXuid == other)
                g->rowActions.push_back(nullptr); // yourself in their list
            else
                g->rowActions.push_back([g, other] {
                    g->profileFromCommunity = false;
                    GuideProfile(g, other, 0);
                });
        }
        Log("System UI: Guide: {}'s friends ({})", tag, rows.size());
        g->mode = GuideSession::Mode::kFriendsOf;
        xui::GuideKeepPosition();
        xui::ShowFriendsOf(heading, rows, 0);
    }

    // Settings > Preferences: hud.xex's Options.xur (Online Status, Notifications, Voice, Vibration; Family Timer
    // and Word Registration are left out as the console leaves them out without a family timer / outside Japan) and
    // the scene each opens. Changes are saved as they are made.
    const char* const kPreferenceScenes[5] = { "Options.xur", "OptionsOnline.xur", "OptionsNotifications.xur",
                                               "OptionsVoice.xur", "OptionsController.xur" };
    const char* const kOnlineStatuses[4] = { "online", "away", "busy", "offline" };

    std::vector<xui::SceneControl> PreferenceControls(const std::shared_ptr<GuideSession>& g, uint32_t scene)
    {
        const host::Preferences p = host::ReadPreferences(g->user);
        switch (scene)
        {
        case 0:
            return { { "btnOnlineStatus" }, { "btnNotifications" }, { "btnVoice" }, { "btnController" } };
        case 1:
        {
            std::vector<xui::SceneControl> c;
            for (uint32_t i = 0; i < 4; i++)
                c.push_back({ std::string("radbtn") + (i == 0 ? "Online" : i == 1 ? "Away" : i == 2 ? "Busy" :
                              "AppearOffline"), g->onlineStatus == kOnlineStatuses[i] });
            return c;
        }
        case 2:
            return { { "chkShow", p.notifyShow }, { "chkSound", p.notifySound }, { "chkShowMovies", p.notifyVideos } };
        case 3:
            return { { "sliderVolume", false, int(p.voiceVolume) }, { "sliderDucking", false, int(p.gameVolume) },
                     { "radbtnPlayHeadset", p.voiceOutput == 0 }, { "radbtnPlayTV", p.voiceOutput == 1 },
                     { "radbtnPlayBoth", p.voiceOutput == 2 } };
        default:
            return { { "chkVibration", p.vibration } };
        }
    }

    void GuidePreferences(const std::shared_ptr<GuideSession>& g, uint32_t scene, uint32_t focus)
    {
        if (!host::SignedIn(g->user))
            return;
        if (scene == 1)
        {
            // Online Status is our Xbox LIVE's (status); offline the scene shows Online.
            const auto status = live::OnlineStatus(g->user, "");
            g->onlineStatus = status ? *status : "online";
        }
        g->mode = GuideSession::Mode::kPreferences;
        g->prefScene = scene;
        const std::vector<xui::SceneControl> controls = PreferenceControls(g, scene);
        if (scene == 1)
            for (uint32_t i = 0; i < controls.size(); i++)
                if (controls[i].checked)
                    focus = i;
        std::vector<std::string> hidden;
        if (scene == 0)
            hidden = { "btnPlayTimer", "btnWordRegister" };
        else if (scene == 2)
            hidden = { "labelSoundDisabled" };
        xui::GuideKeepPosition();
        xui::ShowControlScene("hud.hud", kPreferenceScenes[scene], controls, hidden, focus);
    }

    // A (step 0) or left / right (step -1 / 1) on a Preferences control.
    void GuidePreferencePress(const std::shared_ptr<GuideSession>& g, uint32_t index, int step)
    {
        const uint32_t scene = g->prefScene;
        if (scene == 0)
        {
            if (step == 0 && index < 4)
                GuidePreferences(g, index + 1, 0);
            return;
        }
        host::Preferences p = host::ReadPreferences(g->user);
        if (scene == 1)
        {
            if (step != 0 || index >= 4)
                return;
            if (const auto now = live::OnlineStatus(g->user, kOnlineStatuses[index]))
                g->onlineStatus = *now;
            Log("System UI: Guide: online status {}", g->onlineStatus);
        }
        else if (scene == 2 && step == 0)
        {
            bool* flags[3] = { &p.notifyShow, &p.notifySound, &p.notifyVideos };
            if (index < 3)
                *flags[index] = !*flags[index];
        }
        else if (scene == 3)
        {
            if (index < 2 && step != 0)
            {
                uint32_t& volume = index == 0 ? p.voiceVolume : p.gameVolume;
                volume = uint32_t(std::clamp(int(volume) + step, 0, 10));
            }
            else if (index >= 2 && index < 5 && step == 0)
                p.voiceOutput = index - 2;
            else
                return;
        }
        else if (scene == 4 && step == 0)
            p.vibration = !p.vibration;
        else
            return;
        if (scene != 1)
            host::WritePreferences(g->user, p);
        const std::vector<xui::SceneControl> controls = PreferenceControls(g, scene);
        for (uint32_t i = 0; i < controls.size(); i++)
            xui::UpdateSceneControl(i, controls[i]);
    }

    // Submit Player Review and File Complaint (XamShowPlayerReviewUI / XamShowComplaintUI: XAM message 0x21009 to the
    // HUD, mode 0 / 1), as the user's captures (3_16_48 - 3_24_39) show them: a page on the Profile frame with a
    // message at the top left, the rows at the bottom (with icons on the first page), the player's gamercard and the
    // focused row's description on the right; File a Complaint's pages have X Code of Conduct. Review: Prefer This
    // Player (sent at once, the "is now a preferred player" toast), Avoid This Player (a reason: the console's
    // further pages are not captured; the categories as kurtsh.com 2008-04-01), What Is Rep?. Complaint: More
    // Information / File Complaint / Don't File, then Step 1 (the general reason), Step 2 (the specific reason),
    // Step 3 (Confirm Complaint: Don't File / File Complaint). Each sends to our Xbox LIVE (feedback) and goes back to
    // the Profile (or closes, opened by a title).
    struct FeedbackReason
    {
        const char16_t *name, *description, *complaint; // complaint: Step 3's name for it
    };
    struct FeedbackCategory
    {
        const char16_t *name, *description;
        std::vector<FeedbackReason> reasons;
    };
    const std::vector<FeedbackCategory>& AvoidReasons()
    {
        static const std::vector<FeedbackCategory> reasons = {
            { u"Communication", u"", { { u"Trash-talking", u"", u"" }, { u"Bothersome Language", u"", u"" },
                                       { u"Disruptive Voice", u"", u"" } } },
            { u"Game Behavior", u"", { { u"Overly Aggressive", u"", u"" }, { u"Unsporting Conduct", u"", u"" },
                                       { u"Quit Early", u"", u"" } } },
            { u"Player Skill", u"", { { u"Lacking Skill", u"", u"" }, { u"Too Good", u"", u"" },
                                      { u"Unfamiliar With Game", u"", u"" } } } };
        return reasons;
    }
    // The captures' texts. Step 3's complaint names: "Offensive Gamertag" is captured (3_23_23); the others follow it.
    const std::vector<FeedbackCategory>& ComplaintReasons()
    {
        static const std::vector<FeedbackCategory> reasons = {
            { u"Profile", u"The player's gamertag, personal picture, or personal info contains inappropriate material.",
              { { u"Gamertag", u"The player's gamertag is offensive or inappropriate.", u"Offensive Gamertag" },
                { u"Personal Picture", u"The player's personal picture is offensive or inappropriate.",
                  u"Offensive Personal Picture" },
                { u"Personal Info", u"The player's motto, name, location, or bio is offensive or inappropriate.",
                  u"Offensive Personal Info" },
                { u"Player Content", u"In-game content created by the player was offensive. Player content may consist "
                                     u"of images, game maps, characters, vehicles, and so on.",
                  u"Offensive Player Content" } } },
            { u"Text and Voice Communications", u"The player used vulgar, hateful, harassing, or threatening language "
                                                u"in voice or text communications.",
              { { u"Text Message", u"The player sent a vulgar, hateful, harassing, or threatening text message.",
                  u"Offensive Text Message" },
                { u"Voice Message", u"The player sent a vulgar, hateful, harassing, or threatening voice message.",
                  u"Offensive Voice Message" },
                { u"Voice Chat", u"The player used vulgar, hateful, harassing, or threatening language in voice chat.",
                  u"Offensive Voice Chat" },
                { u"In-Game Voice", u"The player used vulgar, hateful, harassing, or threatening language during "
                                    u"in-game communications.",
                  u"Offensive In-Game Voice" } } },
            { u"Video Communications", u"The player was vulgar, hateful, harassing, or threatening in video "
                                       u"communications.",
              { { u"Picture Message", u"The player sent a vulgar, hateful, harassing, or threatening picture message.",
                  u"Offensive Picture Message" },
                { u"Video Chat", u"The player used vulgar, hateful, harassing, or threatening language or gestures in "
                                 u"Video Kinect or in-game video chat.",
                  u"Offensive Video Chat" } } },
            { u"Tampering", u"The player tampered with a game, a console, Xbox Live, or the feedback system.",
              { { u"Feedback Tampering", u"The player misused the feedback system or attempted to influence player "
                                         u"feedback.", u"Feedback Tampering" },
                { u"System Tampering", u"The player altered, attempted to alter, or promoted altering a game, an Xbox "
                                       u"console, or Xbox Live.", u"System Tampering" },
                { u"Cheating", u"The player used known or unknown in-game or other exploits to influence the results "
                               u"of a game.", u"Cheating" } } } };
        return reasons;
    }

    struct FeedbackRow
    {
        std::u16string text;
        std::string icon; // the first pages' row icons
        std::u16string description;
        std::function<void()> action;
    };

    // One feedback page; `back` is B, `conduct` adds X Code of Conduct.
    void GuideFeedbackPage(const std::shared_ptr<GuideSession>& g, uint64_t xuid, const std::u16string& header,
                           const std::u16string& message, const std::vector<FeedbackRow>& rows, uint32_t focus,
                           std::function<void()> back, bool conduct)
    {
        g->profileXuid = xuid;
        g->mode = GuideSession::Mode::kFeedback;
        g->feedbackBack = std::move(back);
        g->feedbackConduct = conduct;
        g->feedbackAgain = [g, xuid, header, message, rows, conduct, back = g->feedbackBack](uint32_t f) {
            GuideFeedbackPage(g, xuid, header, message, rows, f, back, conduct);
        };
        g->rowActions.clear();
        std::vector<xui::ProfileRow> list;
        xui::ProfilePage page;
        page.info = message;
        page.rowsAtBottom = true;
        bool icons = false;
        for (const FeedbackRow& r : rows)
        {
            list.push_back({ r.text, true });
            g->rowActions.push_back(r.action);
            page.rowIcons.push_back(r.icon);
            page.rowDescriptions.push_back(r.description);
            icons = icons || !r.icon.empty();
        }
        if (!icons)
            page.rowIcons.clear();
        if (conduct)
            page.legendX = u"Code of Conduct";
        xui::GuideKeepPosition();
        xui::ShowGamerProfile({}, 0, list, std::min<uint32_t>(focus, uint32_t(rows.size() - 1)),
                              PlayerCard(g->user, xuid, ""), xui::ProfilePanel::kPersonal, header, page);
    }

    // A page of text over the feedback pages (What Is Rep?, More Information, Code of Conduct): Guide.Friends'
    // Bio.xur; B back to the page it came from.
    void GuideFeedbackText(const std::shared_ptr<GuideSession>& g, const std::u16string& heading,
                           const std::u16string& text)
    {
        g->feedbackFocus = xui::PaneFocus();
        g->mode = GuideSession::Mode::kFeedbackText;
        xui::GuideKeepPosition();
        if (!xui::ShowBio(heading, text))
            g->feedbackAgain(g->feedbackFocus);
    }

    // After the review or complaint: back to the player's Profile, or closed when a title opened the screen.
    void GuideFeedbackDone(const std::shared_ptr<GuideSession>& g, uint64_t xuid)
    {
        if (g->direct && g->feedbackDirect)
            return GuideBack(g);
        GuideProfile(g, xuid, 0);
    }

    void GuideSendFeedback(const std::shared_ptr<GuideSession>& g, uint64_t xuid, const char* kind,
                           const std::u16string& category, const std::u16string& reason)
    {
        if (const auto error = live::SendFeedback(g->user, xuid, kind, Utf8(category), Utf8(reason)))
            Log("System UI: Guide: {} about {:016X} not sent: {}", kind, xuid, *error);
        else
            Log("System UI: Guide: {} about {:016X} sent ({} / {})", kind, xuid, Utf8(category), Utf8(reason));
        GuideFeedbackDone(g, xuid);
    }

    void GuideAvoidReasons(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t category)
    {
        const FeedbackCategory& c = AvoidReasons()[category];
        std::vector<FeedbackRow> rows;
        for (const FeedbackReason& r : c.reasons)
            rows.push_back({ r.name, "", r.description, [g, xuid, category, name = r.name] {
                GuideSendFeedback(g, xuid, "avoid", AvoidReasons()[category].name, name);
            } });
        GuideFeedbackPage(g, xuid, u"Submit Player Review", u"Select the specific reason for avoiding this player.",
                          rows, 0, [g, xuid, category] { GuideAvoid(g, xuid, category); }, false);
    }

    // Avoid This Player's general reasons.
    void GuideAvoid(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t focus)
    {
        std::vector<FeedbackRow> rows;
        for (uint32_t i = 0; i < AvoidReasons().size(); i++)
            rows.push_back({ AvoidReasons()[i].name, "", AvoidReasons()[i].description,
                             [g, xuid, i] { GuideAvoidReasons(g, xuid, i); } });
        GuideFeedbackPage(g, xuid, u"Submit Player Review", u"Select the general reason for avoiding this player.",
                          rows, focus, [g, xuid] { GuidePlayerReview(g, xuid, 1); }, false);
    }

    void GuidePlayerReview(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t focus)
    {
        std::vector<FeedbackRow> rows = {
            { u"Prefer This Player", "guide.friends.friends/PreferredPlayer.png",
              u"This player will become a preferred player, which will increase your chances of playing together in "
              u"the future.\n\nSelecting this option will immediately submit a preferred player review.",
              [g, xuid] {
                  const auto profile = live::GetProfile(g->user, xuid);
                  if (profile)
                      xui::QueueNotification(xui::kNotifyPreferredPlayer, g->user, Wide(profile->gamertag));
                  GuideSendFeedback(g, xuid, "prefer", u"", u"");
              } },
            { u"Avoid This Player", "guide.friends.friends/NegativeFeedback.png",
              u"This player will become an avoided player, which will decrease your chances of playing together."
              u"\n\nIf you select this option, you will be asked for more information.",
              [g, xuid] { GuideAvoid(g, xuid, 0); } },
            { u"What Is Rep?", "builtin:RepQuestion", u"View more information about Rep.",
              [g] {
                  GuideFeedbackText(g, u"What Is Rep?",
                                    u"Rep is a player's reputation: the stars on the gamercard. Other players' reviews "
                                    u"raise it (preferred) or lower it (avoided).");
              } } };
        GuideFeedbackPage(g, xuid, u"Submit Player Review", u"Please select the type of review you would like to submit.",
                          rows, focus, [g, xuid] { GuideFeedbackDone(g, xuid); }, false);
    }

    // Step 3: Confirm Complaint.
    void GuideComplaintConfirm(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t category, uint32_t reason)
    {
        const FeedbackCategory& c = ComplaintReasons()[category];
        const FeedbackReason& r = c.reasons[reason];
        std::vector<FeedbackRow> rows = {
            { u"Don't File", "", u"Cancel complaint.", [g, xuid] { GuideFeedbackDone(g, xuid); } },
            { u"File Complaint", "", u"Submit the complaint to Xbox Live.\n\nAll complaints are reviewed by Xbox Live. "
                                     u"However, Xbox Live policy does not permit disclosure of the status or results of "
                                     u"individual complaints.",
              [g, xuid, category, reason] {
                  const FeedbackCategory& c = ComplaintReasons()[category];
                  GuideSendFeedback(g, xuid, "complaint", c.name, c.reasons[reason].name);
              } } };
        GuideFeedbackPage(g, xuid, u"Confirm Complaint: Step 3 of 3",
                          std::u16string(u"Do you want to file this complaint?\nComplaint:\n") + r.complaint, rows, 0,
                          [g, xuid, category, reason] { GuideComplaintReasons(g, xuid, category, reason); }, true);
    }

    // Step 2: the specific reason.
    void GuideComplaintReasons(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t category, uint32_t focus)
    {
        const FeedbackCategory& c = ComplaintReasons()[category];
        std::vector<FeedbackRow> rows;
        for (uint32_t i = 0; i < c.reasons.size(); i++)
            rows.push_back({ c.reasons[i].name, "", c.reasons[i].description,
                             [g, xuid, category, i] { GuideComplaintConfirm(g, xuid, category, i); } });
        GuideFeedbackPage(g, xuid, u"File Complaint: Step 2 of 3", u"Select the specific reason for filing a complaint.",
                          rows, focus, [g, xuid, category] { GuideComplaintSteps(g, xuid, category); }, true);
    }

    // Step 1: the general reason.
    void GuideComplaintSteps(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t focus)
    {
        std::vector<FeedbackRow> rows;
        for (uint32_t i = 0; i < ComplaintReasons().size(); i++)
            rows.push_back({ ComplaintReasons()[i].name, "", ComplaintReasons()[i].description,
                             [g, xuid, i] { GuideComplaintReasons(g, xuid, i, 0); } });
        GuideFeedbackPage(g, xuid, u"File Complaint: Step 1 of 3", u"Select the general reason for filing a complaint.",
                          rows, focus, [g, xuid] { GuideComplaint(g, xuid, 1); }, true);
    }

    void GuideComplaint(const std::shared_ptr<GuideSession>& g, uint64_t xuid, uint32_t focus)
    {
        std::vector<FeedbackRow> rows = {
            { u"More Information", "builtin:GavelQuestion",
              u"View more information about filing a complaint. File a complaint only if the player has violated the "
              u"Xbox Live Code of Conduct.",
              [g] { GuideFeedbackText(g, u"More Information", kCodeOfConduct); } },
            { u"File Complaint", "builtin:Gavel",
              u"File a complaint against this player.\n\nIf the player did not violate the Code of Conduct, consider "
              u"a player review.",
              [g, xuid] { GuideComplaintSteps(g, xuid, 0); } },
            { u"Don't File", "builtin:NoEntry", u"Don't file a complaint against this player.",
              [g, xuid] { GuideFeedbackDone(g, xuid); } } };
        GuideFeedbackPage(g, xuid, u"File a Complaint",
                          u"All complaints are reviewed by Xbox Live. However, Xbox Live policy does not permit "
                          u"disclosure of the status or results of individual complaints.",
                          rows, focus, [g, xuid] { GuideFeedbackDone(g, xuid); }, true);
    }

    // An achievement's details (AchievementDetailsScene): its description once either player has it (or it is not
    // secret: what to do to unlock it), else XAM's secret text.
    void GuideCompareAchievementDetails(const std::shared_ptr<GuideSession>& g)
    {
        if (g->compareAchievementFocus >= g->compareAchievements.size() || g->compareFocus >= g->compareTitles.size())
            return;
        const GuideSession::CompareAchievement& a = g->compareAchievements[g->compareAchievementFocus];
        const bool earned = a.theirs || a.mine;
        const bool hidden = !earned && !a.shown;
        g->mode = GuideSession::Mode::kAchievementDetails;
        xui::GuideKeepPosition();
        xui::ShowAchievementDetails(g->compareTitles[g->compareFocus].name, hidden ? u"Secret Achievement" : a.name,
                                    hidden ? u"Continue playing to unlock this secret achievement." :
                                    earned ? a.description : a.unachieved,
                                    a.gamerscore, a.image, earned, a.shown);
    }

    void GuideAchievements(const std::shared_ptr<GuideSession>& g, uint32_t focus)
    {
        // AchievementsNavButton (0x913E5F48): a partial profile gets this title's achievements; a full one the
        // dashboard's games list first ("guide achievements.png": the titles played, the most recent first, with
        // their tile, "93 of 93 Achievements" and the gamerscore earned; A a title's achievements, B back).
        if (!host::SignedIn(g->user))
            return;
        const std::vector<host::PlayedTitle> titles = host::PlayedTitles(g->user);
        g->achievementsFromGames = false;
        if (titles.empty())
        {
            const std::vector<xui::AchievementEntry> entries = host::TitleAchievements(g->user);
            g->mode = GuideSession::Mode::kAchievements;
            xui::GuideKeepPosition();
            xui::ShowAchievements(host::TitleName(), entries);
            return;
        }
        g->mode = GuideSession::Mode::kGames;
        g->rowActions.clear();
        std::vector<xui::CommunityRow> rows;
        for (size_t i = 0; i < titles.size(); i++)
        {
            const host::PlayedTitle& t = titles[i];
            xui::CommunityRow row;
            row.line1 = t.name;
            row.line2 = Wide(std::format("{} of {} Achievements", t.earned, t.achievements));
            row.right = Wide(std::to_string(t.gamerscore)) + u" \uE00A"; // the gamerscore glyph
            row.picture = t.tile;
            rows.push_back(std::move(row));
            g->rowActions.push_back([g, i, id = t.titleId, name = t.name] {
                g->gamesFocus = uint32_t(i);
                g->achievementsFromGames = true;
                g->mode = GuideSession::Mode::kAchievements;
                xui::GuideKeepPosition();
                xui::ShowAchievements(name, host::PlayedTitleAchievements(g->user, id));
            });
        }
        xui::CommunityOptions options;
        options.rightAligned = true;
        xui::GuideKeepPosition();
        xui::ShowCommunity(u"Achievements", {}, 0, rows, std::min<uint32_t>(focus, uint32_t(rows.size() - 1)), u"",
                           options);
    }

    // Opens the Guide as the runtime's system UI for `user`: its main blades, or (a title's XamShow*UI) the screen
    // `start` shows, where Back closes it. `fromButton`: opened by the Guide button (only for the log).
    void OpenGuide(uint32_t user, std::function<void(const std::shared_ptr<GuideSession>&)> start, bool fromButton)
    {
        if (!xui::SystemUiAvailable())
        {
            Log("System UI: Guide button: the Xbox Guide needs the console's system UI assets (system_ui/)");
            return;
        }
        auto session = std::make_shared<GuideSession>();
        session->user = user;
        std::string busy;
        session->ui = host::OpenSystemUi(user, [session](SystemUi& ui, uint32_t u, uint16_t pressed) {
            std::lock_guard lock(session->mutex);
            return GuideInput(ui, session, u, pressed);
        }, busy);
        if (!session->ui)
        {
            if (fromButton)
                Log("System UI: Guide button on controller {} ignored while the {} is open", user + 1, busy);
            else
                Log("System UI: Guide button on controller {}: another system UI is open", user + 1);
            return;
        }
        {
            std::lock_guard lock(g_mutex);
            g_current = session;
        }
        // Every opening starts at Xbox Home on the Home blade, however the last Guide was closed (the Guide button from
        // a scene left a kept position behind; owner, 2026-10-22). Within the Guide, B from a scene returns to its button.
        xui::GuideForgetPosition();
        if (start)
        {
            session->direct = true;
            start(session);
            return;
        }
        xui::ShowGuide(GuideInfoFor(user));
    }

    // A title's XamShow*UI for one of the Guide's Community screens: ERROR_SUCCESS once open (XN_SYS_UI 1 / 0 as for
    // the Guide); a user who is not on Xbox LIVE gets nothing (XAM 0x816C1718 needs sign-in state 2).
    uint32_t ShowCommunityUI(uint32_t user, std::function<void(const std::shared_ptr<GuideSession>&)> start)
    {
        if (user >= 4 || !host::SignedIn(user))
            return 0x525; // ERROR_NO_SUCH_USER
        if (!host::OnLive(user))
        {
            Log("System UI: user {} is not on Xbox LIVE: no Community UI", user);
            return 0;
        }
        OpenGuide(user, std::move(start), false);
        return 0;
    }
}

void guide::GuideButton(uint32_t user)
{
    std::shared_ptr<GuideSession> open;
    {
        std::lock_guard lock(g_mutex);
        open = g_current.lock();
    }
    if (!open || open->ui->Closed())
        return OpenGuide(user, {}, true);
    if (open->user == user)
    {
        if (open->ui->Close("the Guide button", user))
            host::EndSystemUiInput();
        return;
    }
    Log("System UI: Guide button on controller {} ignored while the {} is open", user + 1, "Xbox Guide");
}

void guide::LiveChanged(uint32_t user)
{
    std::shared_ptr<GuideSession> open;
    {
        std::lock_guard lock(g_mutex);
        open = g_current.lock();
    }
    if (!open || open->user != user)
        return;
    // Off the caller's thread (LIVE's event thread: the Community's lists make requests that thread answers).
    std::thread([open] {
        std::lock_guard lock(open->mutex);
        if (open->ui->Closed())
            return;
        if (open->mode == GuideSession::Mode::kMain)
            GuideRefresh(open);
        else if (open->mode == GuideSession::Mode::kCommunity)
            GuideCommunity(open, open->tab, xui::PaneFocus());
        else if (open->mode == GuideSession::Mode::kChat)
            xui::UpdateChatList(ChatRowsFor(open));
    }).detach();
}

uint32_t guide::ShowCommunity(uint32_t user, Tab tab)
{
    return ShowCommunityUI(user, [tab](const std::shared_ptr<GuideSession>& g) { GuideCommunity(g, tab); });
}

uint32_t guide::ShowFriendRequest(uint32_t user, uint64_t xuid)
{
    return ShowCommunityUI(user, [xuid](const std::shared_ptr<GuideSession>& g) {
        if (xuid == 0)
        {
            GuideCommunity(g, Tab::kFriends);
            if (!g->rowActions.empty())
                g->rowActions.front()(); // Add Friend
            return;
        }
        const auto profile = live::GetProfile(g->user, xuid);
        const std::string tag = profile ? profile->gamertag : std::string();
        GuideCommunityBox(g, u"Send Friend Request", u"Send a friend request to " + Wide(tag) + u"?",
                          { { u"Send Friend Request", [g, tag] {
                                GuideCommunityResult(g, u"Send Friend Request", live::AddFriend(g->user, tag),
                                                     u"A friend request was sent to " + Wide(tag) + u".");
                            } },
                            { u"Cancel", nullptr } });
    });
}

uint32_t guide::ShowGamerCard(uint32_t user, uint64_t xuid)
{
    if (const auto profile = user < 4 ? host::SignedIn(user) : std::nullopt;
        profile && (xuid == 0 || xuid == profile->xuid || xuid == profile->onlineXuid))
        return ShowOwnProfile(user);
    return ShowCommunityUI(user, [xuid](const std::shared_ptr<GuideSession>& g) { GuideProfile(g, xuid, 0); });
}

uint32_t guide::ShowOwnProfile(uint32_t user)
{
    if (user >= 4 || !host::SignedIn(user))
        return 0x525; // ERROR_NO_SUCH_USER
    OpenGuide(user, [](const std::shared_ptr<GuideSession>& g) { GuideOwnProfile(g); }, false);
    return 0;
}

void guide::SetRecentSources(RecentSources sources)
{
    std::lock_guard lock(g_recentMutex);
    g_recent = std::move(sources);
}

void guide::ShowCreateProfile(uint32_t user)
{
    OpenGuide(user, [](const std::shared_ptr<GuideSession>& g) { GuideCreateProfile(g, [g] { GuideBack(g); }); },
              false);
}

uint32_t guide::ShowLiveUpsell(uint32_t user)
{
    if (user >= 4)
        user = 0;
    if (host::SignedIn(user) && host::OnLive(user))
        return 0;
    OpenGuide(user, [](const std::shared_ptr<GuideSession>& g) { GuideJoinLive(g, [g] { GuideBack(g); }); }, false);
    return 0;
}

uint32_t guide::ShowLiveSignup(uint32_t user)
{
    if (user >= 4)
        user = 0;
    const auto profile = host::SignedIn(user);
    if (profile && host::OnLive(user))
        return 0;
    OpenGuide(user, [profile](const std::shared_ptr<GuideSession>& g) {
        if (!profile)
            return GuideCreateProfile(g, [g] { GuideBack(g); });
        g->joinBack = [g] { GuideBack(g); };
        GuideJoinLiveSignup(g);
    }, false);
    return 0;
}

uint32_t guide::ShowGames(uint32_t user, uint64_t xuid)
{
    const auto profile = user < 4 ? host::SignedIn(user) : std::nullopt;
    if (!profile)
        return 0x525; // ERROR_NO_SUCH_USER
    if (xuid == 0 || xuid == profile->xuid || xuid == profile->onlineXuid)
    {
        OpenGuide(user, [](const std::shared_ptr<GuideSession>& g) { GuideAchievements(g); }, false);
        return 0;
    }
    return ShowCommunityUI(user, [xuid](const std::shared_ptr<GuideSession>& g) {
        g->compareDirect = true;
        GuideCompareGames(g, xuid, 0);
    });
}

uint32_t guide::ShowProfileCreated(uint32_t user)
{
    if (user >= 4 || !host::SignedIn(user))
        return 0x525; // ERROR_NO_SUCH_USER
    std::shared_ptr<GuideSession> opened;
    OpenGuide(user, [&opened](const std::shared_ptr<GuideSession>& g) {
        opened = g;
        GuideSaveProfile(g, 0);
    }, false);
    return opened ? 0 : 5;
}

uint32_t guide::ShowFriendsOf(uint32_t user, uint64_t xuid, const std::string& gamertag)
{
    return ShowCommunityUI(user, [xuid, gamertag](const std::shared_ptr<GuideSession>& g) {
        g->fofDirect = true;
        std::string tag = gamertag;
        if (tag.empty())
            if (const auto profile = live::GetProfile(g->user, xuid))
                tag = profile->gamertag;
        GuideFriendsOf(g, xuid, tag);
    });
}

uint32_t guide::ShowJoinSessionInProgress(uint32_t user, uint64_t xuid)
{
    return ShowCommunityUI(user, [xuid](const std::shared_ptr<GuideSession>& g) {
        // Our Xbox LIVE has no joinable game sessions: the console's answer when the session cannot be joined
        // (Guide.Friends strings 115 "Join Session in Progress", 71 "Couldn't join the session in progress.").
        Log("System UI: Guide: join session in progress of {:016X}: no joinable session", xuid);
        g->back = [g] { GuideBack(g); };
        GuideCommunityBox(g, xui::FriendsString(115, u"Join Session in Progress"),
                          xui::FriendsString(71, u"Couldn't join the session in progress."), { { u"OK", nullptr } });
    });
}

uint32_t guide::ShowPreferences(uint32_t user)
{
    if (user >= 4 || !host::SignedIn(user))
        return 0x525; // ERROR_NO_SUCH_USER
    OpenGuide(user, [](const std::shared_ptr<GuideSession>& g) { GuidePreferences(g, 0, 0); }, false);
    return 0;
}

uint32_t guide::ShowFeedback(uint32_t user, uint64_t xuid, bool complaint)
{
    return ShowCommunityUI(user, [xuid, complaint](const std::shared_ptr<GuideSession>& g) {
        g->feedbackDirect = true;
        if (complaint)
            GuideComplaint(g, xuid, 0);
        else
            GuidePlayerReview(g, xuid, 0);
    });
}

uint32_t guide::ShowMessageCompose(uint32_t user, const std::vector<uint64_t>& recipients)
{
    return ShowCommunityUI(user, [recipients](const std::shared_ptr<GuideSession>& g) {
        if (recipients.size() == 1)
        {
            const auto profile = live::GetProfile(g->user, recipients.front());
            GuideSendMessage(g, recipients.front(), profile ? profile->gamertag : std::string());
            return;
        }
        const uint32_t user = g->user;
        GuideKeyboard(g, u"Send Message", u"Type your message.", 250, [g, user, recipients](const std::u16string& text) {
            GuideCommunityResult(g, u"Send Message", live::SendLiveMessage(user, recipients, Utf8(text)),
                                 u"Your message was sent.");
        });
    });
}

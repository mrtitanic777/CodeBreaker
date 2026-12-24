// tables/uri.h -- the URI schemes XamLaunchURI knows: which launch a title, which become another URI.
//
// Clean-room facts (docs/xbox360/runtime.md, 3.3): the schemes, title IDs and dashboard page names XAM 2.0.17559 resolves
// (its tables at 0x81637700 and 0x81637748), written down as behaviour rather than read from xam.xex.
#pragma once

#include <cstdint>

namespace tables
{
    // A scheme that launches a title: kind < 3 needs a trusted caller and becomes title:<id>:..., kind 3 app:<id>:....
    struct UriTitle
    {
        const char* scheme;
        uint32_t title;
        uint32_t kind;
    };

    inline constexpr UriTitle kUriTitles[] = {
        { "dash", 0xFFFE07D1, 1 },
        { "avatareditor", 0x584D07D1, 1 },
        { "zune", 0x5848085B, 3 },
        { "newlivesignup", 0xFFFE07DE, 1 },
    };

    // A scheme that becomes another URI: %s is the rest of the URI; trusted: any caller may use it; the online form
    // is used while signed in to Xbox LIVE, the offline one otherwise (nullptr: none).
    struct UriAlias
    {
        const char* scheme;
        bool trusted;
        const char* offline;
        const char* online;
    };

    inline constexpr UriAlias kUriAliases[] = {
        { "pam", false, "dash:pam:%s", nullptr },
        { "hub", false, "dash:pam:BuiltIn.Hub.xzp:%s", nullptr },
        { "epix", false, "hub:root:Epix:%s", nullptr },
        { "gamedetails", true, "hub:root:BuiltIn.ContentApp.xzp:gamedetails:MediaId=%s", "hub:root:Dash.MP.ContentExplorer.lex:gamedetails:MediaId=%s" },
        { "appdetails", true, "hub:root:BuiltIn.ContentApp.xzp:appdetails:%s", "hub:root:Dash.MP.ContentExplorer.lex:appdetails:%s" },
        { "contentdetails", true, "hub:root:BuiltIn.ContentApp.xzp:contentdetails:%s", "hub:root:Dash.MP.ContentExplorer.lex:contentdetails:%s" },
        { "contentlist", true, nullptr, "hub:root:Dash.MP.ContentExplorer.lex:contentlist:%s" },
        { "contentlibrary", true, "hub:root:BuiltIn.ContentApp.xzp:contentlibrary:%s", "hub:root:Dash.MP.ContentExplorer.lex:contentlibrary:%s" },
        { "gameslibrary", true, "contentlibrary:PackageType=1;%s", nullptr },
        { "applibrary", true, "contentlibrary:PackageType=2;%s", nullptr },
        { "gamesmp", true, nullptr, "hub:root:Dash.MP.ContentExplorer.lex:gamesmp:%s" },
        { "appsmp", true, nullptr, "hub:root:Dash.MP.ContentExplorer.lex:appsmp:%s" },
        { "userpins", true, nullptr, "hub:root:Dash.MP.ContentExplorer.lex:userpins:%s" },
        { "videosmp", true, nullptr, "hub:root:Dash.MP.ContentExplorer.lex:videosmp:%s" },
        { "search", true, nullptr, "pam:Dash.Search.xex:scene=results|%s" },
        { "moviedetails", true, nullptr, "pam:Dash.Search.xex:scene=details|itemtype=Movie|id=%s" },
        { "tvEpisodedetails", true, nullptr, "pam:Dash.Search.xex:scene=details|itemtype=TVEpisode|id=%s" },
        { "tvSeasondetails", true, nullptr, "pam:Dash.Search.xex:scene=details|itemtype=TVSeason|id=%s" },
        { "tvSeriesdetails", true, nullptr, "pam:Dash.Search.xex:scene=details|itemtype=TVSeries|id=%s" },
        { "tvShowdetails", true, nullptr, "pam:Dash.Search.xex:scene=details|itemtype=TVShow|id=%s" },
        { "webvideocollection", true, nullptr, "pam:Dash.Search.xex:scene=details|itemtype=WebVideoCollection|id=%s" },
        { "picturelibrary", false, "dash:library:picture:%s", nullptr },
        { "videolibrary", false, "dash:library:video:%s", nullptr },
        { "musiclibrary", false, "dash:library:music:%s", nullptr },
        { "networkhelp", true, "dash:networktroubleshooter", nullptr },
        { "mediaoverlay", false, nullptr, "dash:pamoverlay:BuiltIn.Hub.xzp:overlay:Dash.MP.ContentExplorer.lex:overlay:%s" },
        { "http", true, nullptr, "app:58480880:http:%s" },
        { "https", true, nullptr, "app:58480880:https:%s" },
        { "microsoftstore", true, nullptr, "pam:Dash.MP.MicrosoftStore.lex:%s" },
        { "newlivesignup", false, "app:FFFE07DE:%s", "app:FFFE07DE:%s" },
        { "activityfeed", false, nullptr, "hub:root:Dash.MP.ContentExplorer.lex:ActivityFeed:%s" },
        { "activitydetails", false, nullptr, "hub:root:Dash.MP.ContentExplorer.lex:ActivityDetails:%s" },
        { "activityalerts", false, nullptr, "hub:root:Dash.MP.ContentExplorer.lex:ActivityAlerts:%s" },
    };
}

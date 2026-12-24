# Live client: the ports' own Xbox LIVE replacement

Presence, friends, messages and parties from a server of the user's own choosing. The server is not part of
CodeBreaker, and the client is off unless one is named. A profile that signs in connects to the server
(127.0.0.1 for testing) and sends its status (the title it is in, party, online / offline). No Microsoft protocols,
no crossplay with real consoles.

- `live/client.h` — the API: `live::Start(config)` once (a background thread connects and reconnects),
  `SignIn` / `SignOut` / `SetPresence` per user index, cached `Friends` / `Messages` / `CurrentParty`, blocking
  requests (friend requests, messages, parties), an event handler for changes.
- `live/presence.h` — rich presence as LIVE showed it: the title's XLAST (its SPA's XSRC entry) turns the values
  the title sets (XUserSetContext(X_CONTEXT_PRESENCE, mode), other contexts, properties) into the text friends see
  ("Playing Alone\nRiding a pig"); the runtime sends it with `SetPresence`. Needs `system/xui` (inflate) in the
  same target. `RunTest(spaFile)` prints a SPA's modes formatted.
- `live.cmake` — `include()` it, add `${X360_LIVE_SOURCES}`, `${X360_LIVE_INCLUDE_DIRS}`, link `ws2_32`.
- nlohmann/json 3.10.5 (MIT): CodeBreaker's copy, `thirdparty/Bundled/nlohmann`.

The XAM side (XFriends*, XPresence*, XMessage*, XParty*, the LIVE sign-in) stays in the runtime's kernel. One
connection per running port; the server keeps the user's presence on whichever port signed in last.

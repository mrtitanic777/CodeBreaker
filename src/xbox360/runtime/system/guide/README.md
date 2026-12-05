# Guide library: the Xbox Guide's screens and behaviour (shared by every port)

The Xbox Guide as every port shows it: main blades, Sign In / Sign Out, Achievements, the Community (friends,
messages, party with voice over `system/live`), Profiles, Edit Profile, Gamer Zone, the dashboard items. Drawn by
`system/xui`.

- `guide/guide.h` — the entry points (`guide::GuideButton`, `guide::Show*` for the XamShow*UI calls).
- `guide/host.h` — what a runtime provides: `log.h` (Log / Fatal), xui and live in the same target, and the
  `guide::host` functions (system UI slot, profiles and sign-in, gamercard, the title's achievements, dashboard, tray).
- `guide.cmake` — `include()` it, then `target_sources(<runtime> PRIVATE ${X360_GUIDE_SOURCES})` and
  `target_include_directories(<runtime> PRIVATE ${X360_GUIDE_INCLUDE_DIR})`.

The runtime's host is `src/kernel/guide_host.cpp` (+ `OpenSystemUi` in `src/kernel/xam_ui.cpp`). Keep the library
runtime-neutral: anything a runtime must supply goes through its host interface.

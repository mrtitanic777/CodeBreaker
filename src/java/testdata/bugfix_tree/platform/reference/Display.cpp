void f() {
    // FIXED BUG display-flip
    // The flip must happen before Present() | else tearing
    g();   // CBJ-BUGFIX with-pipe | pipe in the middle | and more
}
// CBJ-BUGFIX marker is a meta reference and is skipped
// FIXED BUG markers neither
// CBJ-BUGFIX
// FIXED BUG    spaced-out-slug   ***/

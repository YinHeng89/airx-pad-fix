#pragma once

#include <string>

/* Copy for a mode-switch heads-up notification. Kept as a pure value so the
 * wording can be unit-tested without an Android runtime. */
struct ModeNotice {
    std::string title;
    std::string text;
};

/* Pure mapping: mode name -> notification title/body. */
ModeNotice buildModeNotice(const std::string& mode);

/* Post the notice through `cmd notification post` in a short-lived child
 * process. Returns true when the child was spawned (not when it succeeded).
 * The caller should have SIGCHLD set to SIG_IGN so the child is auto-reaped. */
bool postModeNotice(const ModeNotice& notice);

/* Show the notice body as a genuine transient on-screen toast (~3.5s).
 * Runs a tiny dex via app_process under the shell identity so Toast.makeText
 * is accepted on Android 14. The persistent shade notification from
 * postModeNotice is kept. Returns true when the child was spawned. */
bool postModeToast(const ModeNotice& notice);

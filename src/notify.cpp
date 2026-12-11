#include "notify.h"

#include <grp.h>
#include <sys/types.h>
#include <unistd.h>

#include <string>
#include <vector>

namespace {

/* Stable tag means every switch replaces the previous notification instead
 * of stacking a new one in the shade. */
constexpr const char* kTag = "airxpadfix_mode";
constexpr const char* kIcon = "@android:drawable/ic_input_get";
constexpr const char* kCmd = "/system/bin/cmd";
/* Real on-screen toast: a tiny dex run under app_process as the shell uid.
 * `cmd notification post ... toast` is NOT a toast on stock Android 14 - it
 * just creates a second persistent shade entry (verified on the AIR X). The
 * dex calls Toast.makeText() with a ContextWrapper overriding
 * getOpPackageName() to com.android.shell, which is required on Android 14
 * (otherwise NotificationManagerService rejects uid 2000 for package android).
 * start.sh stages this dex into /data/local/tmp (0644) so the shell uid can
 * read it even after supplementary groups are cleared; see below. */
constexpr const char* kAppProcess = "/system/bin/app_process";
constexpr const char* kToastClass = "com.airxpadfix.toast.ToastShow";
/* The dex lives in /data/local/tmp, copied there by start.sh (root) and
 * chmod 0644 so it is world-readable. This matters: postAsShell() clears all
 * supplementary groups via setgroups(0), so uid 2000 loses sdcard_rw and
 * CANNOT read a dex under /sdcard - app_process then fails silently. A dex in
 * /data/local/tmp needs no supplementary group and is the verified-working
 * path (manual adb shell test posted a real toast from here). */
constexpr const char* kToastClassPathArg = "-Djava.class.path=/data/local/tmp/toast.dex";

/* `cmd notification post` posts on behalf of com.android.shell (uid 2000).
 * The daemon runs as root (uid 0), and a notification posted as uid 0 is
 * silently dropped by NotificationManagerService - the command prints
 * "posting:" but nothing ever reaches the shade. Drop the child to the shell
 * identity before exec so the notice lands exactly as it does from an adb
 * shell. AID_SHELL is 2000 on Android. */
constexpr uid_t kShellUid = 2000;
constexpr gid_t kShellGid = 2000;

}  // namespace

ModeNotice buildModeNotice(const std::string& mode) {
    if (mode == "xbox") {
        return ModeNotice{
            "AirXPadFix · 模式已切换",
            "已切换到 Xbox 代理模式\nChiaki / PSPlay / 普通游戏可用"};
    }
    if (mode == "ds4") {
        return ModeNotice{
            "AirXPadFix · 模式已切换",
            "已切换到 DS4 模式\n官方 PS Remote Play 可用"};
    }
    /* classic and any unexpected value share the same safe fallback copy. */
    return ModeNotice{
        "AirXPadFix · 模式已切换",
        "已切换到 Classic 原始模式\n保持系统手柄身份"};
}

/* Shared spawner: fork, drop to the shell identity (root-posted notifications
 * are silently dropped by NotificationManagerService), then exec argv[0].
 * Returns true when the child was spawned. Caller ignores SIGCHLD so it is
 * auto-reaped and the daemon loop stays non-blocking. */
static bool postAsShell(const std::vector<std::string>& argv) {
    const pid_t child = ::fork();
    if (child < 0) return false;
    if (child == 0) {
        ::setgroups(0, nullptr);
        ::setgid(kShellGid);
        ::setuid(kShellUid);
        std::vector<char*> args;
        args.reserve(argv.size() + 1);
        for (const std::string& part : argv) {
            args.push_back(const_cast<char*>(part.c_str()));
        }
        args.push_back(nullptr);
        /* exec the caller-supplied program (argv[0] is also its argv[0]).
         * postModeNotice passes kCmd here; postModeToast passes app_process.
         * Hardcoding kCmd here used to turn the app_process args into a bogus
         * `cmd` subcommand ("Can't find service: -Djava.class.path=..."). */
        ::execv(argv[0].c_str(), args.data());
        ::_exit(127);
    }
    return true;
}

bool postModeNotice(const ModeNotice& notice) {
    return postAsShell({kCmd, "notification", "post",
                        "-t", notice.title,
                        "-i", kIcon,
                        kTag, notice.text});
}

bool postModeToast(const ModeNotice& notice) {
    /* app_process needs argv[0] = program name, then -Djava.class.path, then
     * the runtime dir, then the main class and its args. The child is dropped
     * to shell uid by postAsShell(); Toast.makeText then runs as com.android.shell
     * and shows a genuine floating toast for ~3.5s. The title is already in the
     * persistent notification from postModeNotice, so the toast carries only
     * the body text to stay compact. */
    return postAsShell({kAppProcess,
                        kToastClassPathArg,
                        "/system/bin",
                        kToastClass,
                        notice.text});
}

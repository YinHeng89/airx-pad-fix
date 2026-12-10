#include "notify.h"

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

bool postModeNotice(const ModeNotice& notice) {
    /* fork + execv keeps the daemon loop non-blocking. SIGCHLD is ignored by
     * the daemon (see main.cpp) so the short-lived child is auto-reaped. */
    const pid_t child = ::fork();
    if (child < 0) return false;
    if (child == 0) {
        std::vector<char*> args;
        args.push_back(const_cast<char*>(kCmd));
        args.push_back(const_cast<char*>("notification"));
        args.push_back(const_cast<char*>("post"));
        args.push_back(const_cast<char*>("-t"));
        args.push_back(const_cast<char*>(notice.title.c_str()));
        args.push_back(const_cast<char*>("-i"));
        args.push_back(const_cast<char*>(kIcon));
        args.push_back(const_cast<char*>(kTag));
        args.push_back(const_cast<char*>(notice.text.c_str()));
        args.push_back(nullptr);
        ::execv(kCmd, args.data());
        ::_exit(127);
    }
    return true;
}

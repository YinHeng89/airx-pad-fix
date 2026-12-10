#!/system/bin/sh
# 厂商 root 脚本执行器入口：转调内层内容目录里的实际脚本。
SELF_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1
INNER="$SELF_DIR/AirXPadFix/status.sh"
[ -f "$INNER" ] || INNER="/sdcard/Download/AirXPadFix/AirXPadFix/status.sh"
exec sh "$INNER"

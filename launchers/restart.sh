#!/system/bin/sh
# 厂商 root 脚本执行器入口：restart = 内层 stop 成功后 exec 内层 start。
SELF_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1
INNER_DIR="$SELF_DIR/AirXPadFix"
[ -f "$INNER_DIR/stop.sh" ] || INNER_DIR="/sdcard/Download/AirXPadFix/AirXPadFix"
if ! sh "$INNER_DIR/stop.sh"; then
    exit 1
fi
exec sh "$INNER_DIR/start.sh"

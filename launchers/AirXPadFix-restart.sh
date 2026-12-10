#!/system/bin/sh
# 外层入口：定位自身所在目录，再调用内层内容目录里的实际脚本。
SELF_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1
if ! sh "$SELF_DIR/AirXPadFix/stop.sh"; then
    exit 1
fi
exec sh "$SELF_DIR/AirXPadFix/start.sh"

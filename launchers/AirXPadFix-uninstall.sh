#!/system/bin/sh
# 外层入口：定位自身所在目录，再调用内层内容目录里的实际脚本。
SELF_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1
exec sh "$SELF_DIR/AirXPadFix/uninstall.sh"

#!/system/bin/sh
# 厂商 root 执行器会把本脚本单独复制到 /data/cache/ 根目录再执行，
# 找不到同目录内层时回退到真实安装位置。
SELF_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1
INNER="$SELF_DIR/AirXPadFix/uninstall.sh"
[ -f "$INNER" ] || INNER="/sdcard/Download/AirXPadFix/AirXPadFix/uninstall.sh"
exec sh "$INNER"

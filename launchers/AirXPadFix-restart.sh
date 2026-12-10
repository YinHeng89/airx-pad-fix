#!/system/bin/sh
# 厂商 root 执行器会把本脚本单独复制到 /data/cache/ 根目录再执行，
# 找不到同目录内层时回退到真实安装位置。
SELF_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1
INNER_DIR="$SELF_DIR/AirXPadFix"
[ -f "$INNER_DIR/stop.sh" ] || INNER_DIR="/sdcard/Download/AirXPadFix/AirXPadFix"
if ! sh "$INNER_DIR/stop.sh"; then
    exit 1
fi
exec sh "$INNER_DIR/start.sh"

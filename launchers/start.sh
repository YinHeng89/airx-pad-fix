#!/system/bin/sh
# 厂商 root 脚本执行器入口：执行器把外层目录复制到 /data/cache/AirXPadFix/
# 后固定执行标准名 start.sh，故此处转调内层内容目录里的实际脚本。
# 优先用同目录内层（整目录被复制的情况）；否则回退到真实安装位置。
SELF_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1
INNER="$SELF_DIR/AirXPadFix/start.sh"
[ -f "$INNER" ] || INNER="/sdcard/Download/AirXPadFix/AirXPadFix/start.sh"
exec sh "$INNER"

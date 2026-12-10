#!/system/bin/sh

# 本脚本在内层 AirXPadFix/；外层（含入口脚本与 README）是它的父目录。
INSTALL_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1
OUTER_DIR=$(cd "$INSTALL_DIR/.." && pwd -P) || exit 1
RUNTIME_DIR=/dev/airxpadfix
STATE_DIR="$INSTALL_DIR/state"

if [ "$(id -u)" != "0" ]; then
    echo "airxpadfix: uninstaller must run as root" >&2
    exit 1
fi

# 防误删：内外两层目录名都必须是 AirXPadFix，否则拒绝执行。
if [ "$(basename "$INSTALL_DIR")" != "AirXPadFix" ] || \
   [ "$(basename "$OUTER_DIR")" != "AirXPadFix" ]; then
    echo "airxpadfix: refusing unexpected install layout ($OUTER_DIR)" >&2
    exit 1
fi

if ! sh "$INSTALL_DIR/stop.sh"; then
    echo "airxpadfix: uninstall aborted because default controller nodes were not restored" >&2
    exit 1
fi
if [ -f "$STATE_DIR/real-node.state" ] || [ -f "$STATE_DIR/virtual-node.state" ]; then
    echo "airxpadfix: uninstall aborted because recovery metadata remains" >&2
    exit 1
fi

# 外层目录一并删除：5 个入口脚本、README.md 与内层内容都在其中。
rm -rf "$OUTER_DIR"
rm -rf "$RUNTIME_DIR"
echo "airxpadfix: uninstalled; install folder and runtime copy were removed"

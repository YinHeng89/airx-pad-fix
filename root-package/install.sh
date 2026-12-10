#!/system/bin/sh

# 内容目录（内层 AirXPadFix/）由本脚本自身位置推导；整棵目录已在最终位置，
# 这里只做完整性校验与初始化，不再向固定绝对路径复制。
INSTALL_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1

if [ "$(id -u)" != "0" ]; then
    echo "airxpadfix: installer must run as root" >&2
    exit 1
fi

for FILE in bin/airxpadfixd config.conf recover.sh start.sh stop.sh status.sh uninstall.sh probe.sh; do
    if [ ! -f "$INSTALL_DIR/$FILE" ]; then
        echo "airxpadfix: package is missing $FILE" >&2
        exit 1
    fi
done

mkdir -p "$INSTALL_DIR/state" || exit 1

echo "airxpadfix: package verified in $INSTALL_DIR"
echo "Edit $INSTALL_DIR/config.conf, then tap AirXPadFix-start.sh in the parent folder."

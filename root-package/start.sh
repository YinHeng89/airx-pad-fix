#!/system/bin/sh

# 内容目录（内层 AirXPadFix/）由本脚本自身位置推导，整棵目录搬到哪都能用。
INSTALL_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1
# 运行时目录是固定的系统 tmpfs（/sdcard 通常 noexec），与安装位置无关。
RUNTIME_DIR=/dev/airxpadfix
RUNTIME_DAEMON="$RUNTIME_DIR/airxpadfixd"
PID_FILE="$INSTALL_DIR/state/airxpadfix.pid"
LOG_FILE="$INSTALL_DIR/state/airxpadfix.log"

if [ "$(id -u)" != "0" ]; then
    echo "airxpadfix: start must run as root" >&2
    exit 1
fi

mkdir -p "$INSTALL_DIR/state"

find_daemon_pid() {
    for EXE_LINK in /proc/[0-9]*/exe; do
        if [ "$(readlink "$EXE_LINK" 2>/dev/null)" = "$RUNTIME_DAEMON" ]; then
            FOUND_PID=${EXE_LINK#/proc/}
            echo "${FOUND_PID%%/*}"
            return 0
        fi
    done
    return 1
}

OLD_PID=$(find_daemon_pid)
if [ -n "$OLD_PID" ]; then
    echo "$OLD_PID" > "$PID_FILE"
    echo "airxpadfix: already running as pid $OLD_PID"
    exit 0
fi
if [ -f "$PID_FILE" ]; then
    rm -f "$PID_FILE"
fi

# Repair any node left hidden by an earlier crash before starting a new daemon.
if ! sh "$INSTALL_DIR/recover.sh"; then
    echo "airxpadfix: recovery failed; refusing to start" >&2
    exit 1
fi
rm -f "$INSTALL_DIR/state/mode"

# Shared storage is normally mounted noexec. Copy only the executable into /dev tmpfs; persistent
# configuration, logs, and recovery metadata remain beside this script in the install tree.
mkdir -p "$RUNTIME_DIR" || exit 1
cp -f "$INSTALL_DIR/bin/airxpadfixd" "$RUNTIME_DAEMON" || exit 1
chmod 0700 "$RUNTIME_DAEMON" || exit 1
# Toast helper dex must be readable by the shell uid (2000) that app_process runs as.
# postAsShell() clears supplementary groups, so uid 2000 loses sdcard_rw and cannot
# read a dex under /sdcard. Put it in /data/local/tmp (world-readable) instead; this
# is the path notify.cpp passes to app_process. Do NOT let a missing dex abort start.
if [ -f "$INSTALL_DIR/bin/toast.dex" ]; then
    cp -f "$INSTALL_DIR/bin/toast.dex" /data/local/tmp/toast.dex 2>/dev/null || \
        echo "airxpadfix: warn: could not stage toast.dex" >&2
    chmod 0644 /data/local/tmp/toast.dex 2>/dev/null || true
fi
if command -v chcon >/dev/null 2>&1; then
    chcon u:object_r:system_file:s0 "$RUNTIME_DIR" "$RUNTIME_DAEMON" 2>/dev/null || true
fi

# cd into the install dir so the daemon's relative config/state defaults resolve correctly.
cd "$INSTALL_DIR" || exit 1
if command -v nohup >/dev/null 2>&1; then
    nohup "$RUNTIME_DAEMON" --config config.conf \
        </dev/null >>"$LOG_FILE" 2>&1 &
else
    "$RUNTIME_DAEMON" --config config.conf \
        </dev/null >>"$LOG_FILE" 2>&1 &
fi
DAEMON_PID=$!
echo "$DAEMON_PID" > "$PID_FILE"
sleep 1

DAEMON_EXE=$(readlink "/proc/$DAEMON_PID/exe" 2>/dev/null)
if [ "$DAEMON_EXE" != "$RUNTIME_DAEMON" ]; then
    echo "airxpadfix: daemon did not start; inspect $LOG_FILE" >&2
    rm -f "$PID_FILE"
    sh "$INSTALL_DIR/recover.sh"
    rm -rf "$RUNTIME_DIR"
    exit 1
fi

echo "airxpadfix: started as pid $DAEMON_PID"

# 启动后把守护进程日志正文打到屏幕，方便在 root 执行器里直接看到运行状态，
# 而不只是上面那行结果。日志持续写入，这里只打印当前已产生的部分；
# 需要看最新完整内容随时点 status.sh。
if [ -f "$LOG_FILE" ]; then
    LOG_LINES=$(wc -l < "$LOG_FILE" 2>/dev/null | tr -d ' ')
    echo "--- log after start ($LOG_LINES lines, $LOG_FILE) ---"
    # Guard the root executor UI against a multi-thousand-line dump. The file
    # itself is never truncated; only the on-screen output is capped.
    if [ "${LOG_LINES:-0}" -gt 300 ]; then
        echo "... showing last 300 lines only; full log: $LOG_FILE"
        tail -n 300 "$LOG_FILE"
    else
        cat "$LOG_FILE"
    fi
fi

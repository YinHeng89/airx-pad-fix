#!/system/bin/sh

INSTALL_DIR=$(cd "$(dirname "$0")" && pwd -P) || exit 1
RUNTIME_DAEMON=/dev/airxpadfix/airxpadfixd
PID_FILE="$INSTALL_DIR/state/airxpadfix.pid"
LOG_FILE="$INSTALL_DIR/state/airxpadfix.log"
MODE_FILE="$INSTALL_DIR/state/mode"
SELECTED_MODE_FILE="$INSTALL_DIR/state/selected_mode"

DAEMON_PID=
for EXE_LINK in /proc/[0-9]*/exe; do
    if [ "$(readlink "$EXE_LINK" 2>/dev/null)" = "$RUNTIME_DAEMON" ]; then
        CANDIDATE=${EXE_LINK#/proc/}
        DAEMON_PID=${CANDIDATE%%/*}
        break
    fi
done
if [ -n "$DAEMON_PID" ]; then
    echo "airxpadfix: running (pid $DAEMON_PID)"
else
    echo "airxpadfix: not running"
fi
if [ -f "$MODE_FILE" ]; then
    echo "mode: $(cat "$MODE_FILE")"
fi
if [ -f "$SELECTED_MODE_FILE" ]; then
    echo "selected mode: $(cat "$SELECTED_MODE_FILE")"
fi

for STATE_FILE in "$INSTALL_DIR/state/real-node.state" "$INSTALL_DIR/state/virtual-node.state"; do
    if [ -f "$STATE_FILE" ]; then
        echo "hidden node: $(sed -n '1p' "$STATE_FILE")"
    fi
done

if [ -f "$LOG_FILE" ]; then
    LOG_LINES=$(wc -l < "$LOG_FILE" 2>/dev/null | tr -d ' ')
    echo "--- full log ($LOG_LINES lines, $LOG_FILE) ---"
    # Cap on-screen output so a long-lived log cannot flood the root executor
    # UI. The file itself is untouched; raise the cap or read it directly for
    # the complete history.
    if [ "${LOG_LINES:-0}" -gt 300 ]; then
        echo "... showing last 300 lines only; full log: $LOG_FILE"
        tail -n 300 "$LOG_FILE"
    else
        cat "$LOG_FILE"
    fi
fi

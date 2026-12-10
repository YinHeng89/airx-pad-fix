#!/bin/bash
# Mac 版构建脚本：等价于 build-root-package.ps1，用 Android NDK 交叉编译 airxpadfixd 并打成 root-package ZIP。
# 用法：./build-root-package-mac.sh [NDK根目录]
set -euo pipefail

PROJECT_ROOT="$(cd "$(dirname "$0")" && pwd)"
ABI="arm64-v8a"

# NDK 路径：优先命令行参数，其次环境变量，最后默认放到 workspace tools/ndk
NDK_ROOT="${1:-${ANDROID_NDK_HOME:-}}"
if [ -z "$NDK_ROOT" ]; then
    for CAND in \
        "$HOME/WorkBuddy/2026-12-07-10-39-02/tools/ndk/android-ndk-r27c" \
        "$PROJECT_ROOT/../android-ndk-r27c"; do
        [ -d "$CAND" ] && NDK_ROOT="$CAND" && break
    done
fi
[ -n "$NDK_ROOT" ] && [ -d "$NDK_ROOT" ] || { echo "找不到 Android NDK，请指定路径" >&2; exit 1; }

TOOLCHAIN="$NDK_ROOT/toolchains/llvm/prebuilt/darwin-x86_64/bin"
COMPILER="$TOOLCHAIN/aarch64-linux-android26-clang++"
STRIP="$TOOLCHAIN/llvm-strip"
[ -x "$COMPILER" ] || { echo "缺少编译器: $COMPILER" >&2; exit 1; }
[ -x "$STRIP" ] || { echo "缺少 strip: $STRIP" >&2; exit 1; }

echo "NDK: $NDK_ROOT"

BUILD_DIR="$PROJECT_ROOT/build/$ABI"
STAGE_PARENT="$PROJECT_ROOT/build/root-package-stage"
# 外层只放入口脚本 + README；内层放真正的内容（配置/脚本/bin/state）。
STAGE_OUTER="$STAGE_PARENT/AirXPadFix"
STAGE_DIR="$STAGE_OUTER/AirXPadFix"
OUTPUT_ZIP="$PROJECT_ROOT/build/AirXPadFix-root-$ABI.zip"
DAEMON="$BUILD_DIR/airxpadfixd"

mkdir -p "$BUILD_DIR"
echo "=== 编译 airxpadfixd (arm64-v8a, API 26) ==="
"$COMPILER" \
    -std=c++17 -O2 -DNDEBUG \
    -Wall -Wextra -Wpedantic -Werror \
    -ffunction-sections -fdata-sections \
    -static-libstdc++ -Wl,--gc-sections \
    "$PROJECT_ROOT/src/main.cpp" \
    "$PROJECT_ROOT/src/xbox_proxy.cpp" \
    "$PROJECT_ROOT/src/ds4_bridge.cpp" \
    "$PROJECT_ROOT/src/hotkey.cpp" \
    "$PROJECT_ROOT/src/notify.cpp" \
    -o "$DAEMON"

echo "=== strip ==="
"$STRIP" --strip-unneeded "$DAEMON"

echo "=== 校验产物 ==="
file "$DAEMON"

echo "=== 组装 stage（两层结构）==="
rm -rf "$STAGE_PARENT"
mkdir -p "$STAGE_DIR/bin"
# 内层：root-package 内容 + probe.sh + bin/airxpadfixd
cp -R "$PROJECT_ROOT"/root-package/. "$STAGE_DIR/"
cp "$PROJECT_ROOT/tools/probe.sh" "$STAGE_DIR/probe.sh"
cp "$DAEMON" "$STAGE_DIR/bin/airxpadfixd"
# state/ 是运行时目录，建空目录占位即可（脚本首次启动会 mkdir -p）
mkdir -p "$STAGE_DIR/state"
# 外层：5 个入口脚本 + README.md
cp "$PROJECT_ROOT"/launchers/*.sh "$STAGE_OUTER/"
cp "$PROJECT_ROOT/README.md" "$STAGE_OUTER/README.md"

# 确保脚本与二进制可执行（ZIP 保留Unix权限位）
chmod 0755 "$STAGE_DIR"/*.sh "$STAGE_DIR/bin/airxpadfixd" "$STAGE_OUTER"/*.sh

echo "=== 打 ZIP ==="
rm -f "$OUTPUT_ZIP"
(cd "$STAGE_PARENT" && zip -r -q "$OUTPUT_ZIP" AirXPadFix)

echo "=== 完成 ==="
echo "产物: $OUTPUT_ZIP"
ls -lh "$OUTPUT_ZIP"
echo "unzip -l 内容："
unzip -l "$OUTPUT_ZIP"
echo "解压后把外层 AirXPadFix/ 整个目录放进设备 /sdcard/Download/（入口脚本和 README 都在外层）"

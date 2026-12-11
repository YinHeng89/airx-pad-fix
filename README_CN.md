[English](README.md) | 简体中文

# AirXPadFix —— AIR X 手柄桥接修复工具

AirXPadFix 是一个运行在 Android 14 掌机 **MANGMI AIR X** 上的独立 root 守护进程。它解决固件里那个长期存在、但不产生输入的 `Xbox Wireless Controller` 虚拟设备导致的手柄顺序错乱问题，并可以把机身手柄呈现为三种形态：

- **虚拟 DualShock 4**（`ds4` 模式）——索尼官方 PS Remote Play 能识别；
- **标准 Xbox 360 手柄**（`xbox` 模式）——兼容 Chiaki、PSPlay 和大多数游戏；
- **原始硬件身份**（`classic` 模式）——只修正玩家顺序，不造虚拟手柄。

本分支新增的 `ds4` 模式，通过内核 UHID 接口把机身手柄桥接成 HID 层的真 DualShock 4，因此官方 Remote Play 无需蓝牙配对、也不用改 App 就能识别。完整背景、键位映射和排障见 [中文详细说明](root-package/README.md)。

它不是 Android App，也不是 Magisk 模块，不修改系统分区。持久化文件、配置、日志和恢复数据都在 `Download/AirXPadFix`，运行时只有一份临时可执行文件放在 `/dev`。

以下设备身份已在 AIR X 上实测确认：

- 机身手柄：`AIR X Controller`，USB ID `4001:0428`；
- 固件虚拟手柄：`Xbox Wireless Controller`，USB ID `2020:0112`；
- 生成的 Xbox 代理：`Xbox Wireless Controller`，USB ID `045e:028e`（与固件虚拟手柄同名，守护进程按 VID/PID `2020:0112` 区分固件节点）；
- 生成的 DS4：`Wireless Controller`，USB ID `054c:09cc`（和真 DS4 一样，还会生成 Touchpad 和 Motion Sensors 节点）；
- 生成的手柄都获得 Android `ControllerNumber: 1`，即第一个玩家位。

## 三种模式怎么选

在 `/sdcard/Download/AirXPadFix/AirXPadFix/config.conf` 里用 `mode` 键选择（大小写不敏感）。

### DualShock 4 桥接模式（`mode=ds4`，本分支默认）

```ini
mode=ds4
```

机身手柄唤醒时，守护进程会：

1. 打开并独占机身手柄的事件流；
2. 保存恢复元数据，从 Android 中移除原始 AIR X 和固件虚拟节点；
3. 用 UHID 创建一个 USB ID 为 `054c:09cc` 的 DualShock 4 设备，内核 `hid-sony` 驱动接管后生成真正的 `evdev` + `hidraw` 节点，名为 `Wireless Controller`；
4. 把面键、肩键、模拟扳机、十字键、摇杆、Start/Select 和 MODE 键（映射为 PS 键）翻译成 DS4 USB 输入报告（report id `0x01`），通过 `UHID_INPUT2` 上报；
5. 创建一个名为 `AIR X Extra Keys` 的非游戏手柄小设备，保留 AIR X 的返回键。

因为这是内核层的真 HID 设备而不是伪造的 evdev 节点，索尼官方 PS Remote Play（v9.5.0 实测）会把它识别为受支持的手柄，无需蓝牙配对、无需修改 App。

键位映射要点：

| AIR X 机身键 | DS4 对应 | 说明 |
| --- | --- | --- |
| A / B（BTN_SOUTH / BTN_EAST） | × / ○ | 未改动 |
| 上方键（BTN_WEST） | △ Triangle | 这台机器换过 Xbox 布局键帽，已对调，详见中文详解 |
| 左方键（BTN_NORTH） | □ Square | 同上 |
| L1 / R1 | L1 / R1 | 肩键 |
| ABS_BRAKE / ABS_GAS | L2 / R2 | 归一化到 0–255 |
| SELECT / START | Share / Options | |
| MODE | PS 键 | |
| 左右摇杆、十字键 | 原样映射 | |

`ds4` 模式需要内核开启 `CONFIG_UHID=y` 和 `CONFIG_HID_SONY=y`，并能访问 `/dev/uhid`。如果 UHID 设备创建失败，守护进程会恢复原始输入节点并进入 `stopped`，不会让手柄变得不可用。

### Xbox 360 代理模式（`mode=xbox`）

```ini
mode=xbox
```

用 uinput 创建一个 `Xbox Wireless Controller`（`045e:028e`），按 Linux Xbox 360 轴布局转发输入。

| AIR X 硬件 | Xbox 代理 | Android 结果 |
| --- | --- | --- |
| `ABS_X`, `ABS_Y` | `ABS_X`, `ABS_Y` | 左摇杆 X/Y |
| `ABS_Z`, `ABS_RZ` | `ABS_RX`, `ABS_RY` | 右摇杆 X/Y |
| `ABS_BRAKE` | `ABS_Z` | 左扳机 |
| `ABS_GAS` | `ABS_RZ` | 右扳机 |
| `ABS_HAT0X`, `ABS_HAT0Y` | 不变 | 十字键 |

官方 PS Remote Play **不认**这个身份，要用官方 App 请用 `ds4`。

### 手柄优先模式（`mode=classic`）

```ini
mode=classic
```

保留最初的修复逻辑，不改变硬件身份。手柄唤醒时隐藏固件虚拟手柄、轮换未改动的 `AIR X Controller` 节点，让 Android 把它排在第一个玩家位；手柄休眠时恢复固件虚拟手柄。

三种模式在机身手柄休眠时都会销毁生成的设备、恢复固件 `Xbox Wireless Controller` 为第一个手柄；唤醒后重建当前模式的设备。

## 配置

用 Android 文本编辑器或 ADB 编辑：

```text
/sdcard/Download/AirXPadFix/AirXPadFix/config.conf
```

打包的配置如下：

```ini
# 用于匹配两个固件设备名的大小写不敏感子串。
real_name=AIR X Controller
virtual_name=Xbox Wireless Controller
virtual_vendor=2020
virtual_product=0112

# 桥接模式（大小写不敏感）：xbox | ds4 | classic
#   xbox    - Xbox 360 uinput 代理；适合 Chiaki / PSPlay 和大多数游戏
#   ds4     - UHID 虚拟 DualShock 4；官方 PS Remote Play 认
#   classic - 只做原始节点轮换，不造虚拟手柄
mode=ds4

# 旧开关，仅在缺少 mode 这一行时兜底。保持 true 以向后兼容。
xbox_proxy=true
proxy_name=Xbox Wireless Controller
preserve_back_key=true

# classic 模式以及节点隐藏/恢复时使用。
cycle_real=true

settle_ms=250
poll_ms=500

# 手柄快捷键切换：true 开启；hotkey_hold_ms 为长按阈值（500–5000，500 为最低可用值）
# classic 无热键
hotkey_enabled=true
hotkey_hold_ms=500

# 每次切换同时弹常驻通知 + 界面吐司（约 3.5 秒）；false 关闭两者
notify_on_switch=true

# 建桥成功后这段时间内忽略物理输入丢失（隐藏节点/hid-sony 绑定会有瞬时 POLLHUP）；
# 0 关闭宽限
bridge_grace_ms=1500

state_dir=state
```

如果配置里没有 `mode`，守护进程回退到旧行为：`xbox_proxy=true` 选 `xbox`，否则选 `classic`。`mode` 值写错会告警并回落到 `xbox`。

### 手柄快捷键切换（无需重启）

按住 **SELECT（Share）+ 对应键 0.5 秒**（打包配置 `hotkey_hold_ms=500`，为最低可用值；可调 500–5000 ms）即可在两种模式间互换：`SELECT+A → xbox`、`SELECT+B → ds4`。只保留这两个组合；`classic` 需要改 `config.conf` 后重启。物理节点被独占/隐藏不影响识别，因为热键直接从守护进程已打开的事件流读取；切换会先恢复原始节点再重建目标设备，并写回 `config.conf` 的 `mode=` 与 `selected_mode`，三态一致。`status.sh` 会显示 `selected mode:`。

切换成功时会同时给出**两条提示**（`notify_on_switch=true` 默认开启）：一条常驻状态栏通知（"AirXPadFix · 模式已切换" + 目标模式说明，固定 tag 覆盖、不堆积），以及一条约 3.5 秒的**界面吐司**。吐司由一个轻量 dex（`ToastShow`，随包为 `bin/toast.dex`，`start.sh` 复制到 `/data/local/tmp/toast.dex`）通过 `app_process` 以 shell uid 弹出——原生 Android 14 上 `cmd notification post ... toast` 只是普通通知，不会真的浮出吐司。如果目标桥创建失败，会回退到**另一个桥接模式**（ds4 ↔ xbox）而不是 classic，保证热键始终可用、能再切回来。可用 `hotkey_enabled=false` 关闭热键，`hotkey_hold_ms` 调整长按阈值，`notify_on_switch=false` 关闭两条提示。

改完其他配置后，通过 AIR X 的 root 脚本入口运行顶层 `AirXPadFix-restart.sh`。只跑 `AirXPadFix-start.sh` 不够——守护进程已在运行时 start 是幂等的，不会重读配置。

守护进程运行期间不要改 `state_dir`，先 stop，避免恢复元数据留在错误位置。

## 构建

Windows：

- 安装 Android SDK Platform Tools（提供 `adb`）和 Android Studio SDK Manager 里并排安装的 Android NDK；
- PowerShell 脚本会自动选最新的 NDK，直接调用它的 ARM64 Clang 编译器。不需要 Gradle、Android SDK platform、CMake 或 Ninja。

```powershell
.\build-root-package.ps1
```

macOS / Linux：

- 安装 Android SDK Platform Tools 和 Android NDK，设置 `ANDROID_NDK_HOME`，或把 NDK 路径作为第一个参数传入。

```sh
./build-root-package-mac.sh [NDK_ROOT]
```

两者都产出：

```text
build/AirXPadFix-root-arm64-v8a.zip
```

## 安装到 Download

把 ZIP 直接解压到设备的标准 Download 目录，最终布局：

```text
/sdcard/Download/AirXPadFix/              <- 外层：入口脚本 + 说明
  start.sh / stop.sh / restart.sh         # 标准名入口（给 AIR X root 执行器用）
  status.sh / uninstall.sh                #   —— 执行器固定执行标准名 start.sh
  AirXPadFix-start.sh / -stop.sh / ...    # 带前缀入口（手动点选，等价）
  README.md
  AirXPadFix/                             <- 内层：真正的内容
    config.conf                           # 配置文件（mode 在这里改）
    bin/airxpadfixd                       # 守护进程二进制
    bin/toast.dex                         # 界面吐司辅助 dex（复制到 /data/local/tmp）
    start.sh / stop.sh / status.sh        # 内部脚本（英文名）
    recover.sh / install.sh / uninstall.sh / probe.sh
    state/                                # 运行时：pid、mode、节点快照、日志
```

外层有两套等价入口（**标准名** `start.sh` 等 + **带前缀** `AirXPadFix-start.sh` 等），都只是转调到内层同名脚本。**执行器的真实机制**：它把你选中的那一个脚本文件单独复制到 `/data/cache/` 根目录再执行（例如选中 `AirXPadFix-start.sh` → `sh /data/cache/AirXPadFix-start.sh`），脚本被摘出目录树后 `dirname "$0"` 变成 `/data/cache`，纯相对路径就找不到内层。所以每个外层入口先按自身位置找内层，找不到时回退到真实安装路径 `/sdcard/Download/AirXPadFix/AirXPadFix/`。**内层脚本本身全是相对路径**（`INSTALL_DIR=$(dirname "$0")`），config/state/bin 都相对目录树解析，整棵目录可随意搬移；绝对路径只出现在入口脚本给执行器场景用的最后兜底里。共享存储是 `noexec` 挂载，脚本必须通过 root 脚本入口运行，或显式传给 `sh`；Download 里的可执行位既不会保留也不需要。

在 AIR X 的 root 脚本入口里选 `start.sh`（标准名，执行器固定执行它）运行即可，功能等同于 `AirXPadFix-start.sh`。它内部会：

- 恢复之前崩溃遗留的被隐藏节点；
- 把 `airxpadfixd` 复制到可执行临时目录 `/dev/airxpadfix`；
- 把 `bin/toast.dex` 复制到全局可读的 `/data/local/tmp/toast.dex`（吐司需要）；
- 以 root 启动复制后的守护进程；
- 记录 PID，输出追加到持久化日志，并把完整日志打印到屏幕。

如果用的是已 root 的交互 shell，等价命令是：

```sh
sh /sdcard/Download/AirXPadFix/AirXPadFix/start.sh
```

内层目录的 `install.sh` 用来校验包完整性并建立 `state/` 目录。所有脚本都按自身位置定位，整棵目录可以随意搬移。

## 开机自启

`/dev` 下的运行时副本会被重启清掉，所以每次开机都要重新启动守护进程。在 AIR X 的 root 脚本/自启工具里配置运行顶层 `AirXPadFix-start.sh`。它可以重复调用：守护进程已在运行时只报已有 PID，不会启动第二个进程。

## 升级或改配置

用新包替换 Download 里的文件，然后以 root 运行 `AirXPadFix-restart.sh`。restart 会优雅停止、恢复原始节点、把新二进制复制到 `/dev`，并用当前 `config.conf` 启动。

如果整个替换 `AirXPadFix` 目录，记得保留自定义过的 `config.conf`，或在重启前重新应用设置。

## 查看状态和日志

通过 root 脚本入口运行 `AirXPadFix-status.sh`，它会报告 PID、当前模式、被隐藏节点和最近的日志。持久化文件：

```text
/sdcard/Download/AirXPadFix/AirXPadFix/state/airxpadfix.pid
/sdcard/Download/AirXPadFix/AirXPadFix/state/mode
/sdcard/Download/AirXPadFix/AirXPadFix/state/airxpadfix.log
```

可能的 mode 值：

- `ds4`：手柄唤醒，正通过虚拟 DualShock 4 桥接；
- `proxy`：手柄唤醒，正通过 Xbox 360 代理转发；
- `real`：手柄优先模式已激活物理 AIR X 手柄；
- `virtual`：手柄休眠，固件虚拟手柄生效；
- `stopped`：守护进程已恢复原始行为并退出。

`proxy` 和 `ds4` 模式下出现 `real-node.state` 和 `virtual-node.state` 是正常的，它们保存了重建被隐藏固件节点所需的元数据，不是错误。

## 停止并恢复原始行为

通过 root 脚本入口运行 `AirXPadFix-stop.sh`，或在 root shell 里：

```sh
sh /sdcard/Download/AirXPadFix/AirXPadFix/stop.sh
```

守护进程会销毁生成的设备、释放物理手柄、恢复原始节点后退出。如果优雅退出超过十秒，脚本会强制停止守护进程并用每次移除节点前写入的元数据运行 `recover.sh`。

任何模式下游戏表现异常，stop 都是立即可用的回滚手段。

## 干净卸载

先在 AIR X 自启工具里禁用 `AirXPadFix-start.sh` 的自动条目，然后以 root 运行 `AirXPadFix-uninstall.sh`。

卸载器会：

1. 停止守护进程；
2. 原始手柄节点无法安全恢复时拒绝继续；
3. 移除 `/dev/airxpadfix`；
4. 删除整个 `/sdcard/Download/AirXPadFix` 目录树（入口脚本、README 与内层内容）。

卸载成功后，手柄处理回到固件原始行为。

## 探测与故障排查

打包的名字已针对测试的 AIR X 固件校准过。如果其他固件版本名字不同，在手柄唤醒和休眠时各跑一次 `probe.sh`，然后把 `real_name` 和 `virtual_name` 改成唯一、大小写不敏感的子串。

从 ADB 抓取只读探测结果：

```sh
adb shell sh /sdcard/Download/AirXPadFix/AirXPadFix/probe.sh > probe-awake.txt
```

手柄休眠后再跑一次，保存为 `probe-asleep.txt`。需要额外权限时也可以用 AIR X 的 root 脚本入口跑探测；这台固件不向 ADB shell 提供常规的 `su` 命令。

按模式检查：

```sh
adb shell getevent -lp
adb shell dumpsys input
```

- `xbox` 模式：唤醒状态应列出 `Xbox Wireless Controller`，vendor `045e`、product `028e`、系统自带 `Vendor_045e_Product_028e.kl`、Android 手柄号 1。
- `ds4` 模式：应列出 `Wireless Controller`，vendor `054c`、product `09cc`，外加 Touchpad 和 Motion Sensors 节点；`getevent -il` 应看到 hidraw 设备。
- 两种模式下，原始 `AIR X Controller` 和固件 `Xbox Wireless Controller` 都不应同时出现在 `/dev/input` 下。

如果官方 Remote Play 在 `ds4` 模式下看不到手柄，先确认 `Wireless Controller` 节点存在（`dumpsys input | grep 054c`）。存在就说明桥接正常，问题在 App 侧；本方案已在 Remote Play v9.5.0 实测有效。

## 安全与限制

- 所有设备节点移除都限定在校验过的 `/dev/input/eventN` 路径，Linux input 主设备号必须是 13。
- 每次移除节点前都会写恢复元数据，崩溃后可被 `recover.sh` 独立消费。
- 守护进程关闭时会自动销毁生成的 `uinput` / UHID 设备；stop/恢复会把原始固件节点连同设备号、权限、属主和 SELinux 标签一起还原。
- 桥接只改变软件可见的身份和输入映射，不增加硬件本身没有的能力。`ds4` 模式的 rumble 通过内核 FF 直驱转发到 AIR X 机身震动器（`pwm-vibrator`），绕过 Android VibratorManager 以保留 DS4 原始强弱分级；但机身只有一个线性马达，无法还原 DualSense 那种左右声道触觉。详见 [震动问题根因研判与 FF 直驱方案](震动问题根因研判与FF直驱方案.md)。`xbox` 模式的震动由串流客户端直接打 Android 系统震动通道，不经本程序，保持原样。
- 不模拟触摸板和体感：AIR X 没有这些硬件，Remote Play 的基本操作也不依赖它们。
- 有些游戏会永久缓存断开的手柄，机身手柄休眠或唤醒后可能需要重启游戏。
- 方案依赖对物理事件节点、`/dev/uinput` 的 root 权限，以及（`ds4` 模式下）`/dev/uhid` 和支持 `CONFIG_UHID` / `CONFIG_HID_SONY` 的内核。固件或 SELinux 策略变动可能需要重新探测并调整。

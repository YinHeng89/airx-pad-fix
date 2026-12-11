# AirXPadFix —— AIR X 掌机手柄桥接工具

把 MANGMI AIR X 掌机的**机身手柄**变成索尼官方 Remote Play 能识别的**真 DualShock 4**，让你用手柄串流玩 PS5，而不用买额外手柄、也不用改官方 App。

> 当前包版本：2026-12-11 稳定性 + 真吐司 + DS4 震动内核 FF 直驱版（建桥宽限/退避、切换失败回退到另一桥接模式、三态写入统一、真吐司 + 常驻通知、完整日志打印；DS4 rumble 经内核 FF 直驱机身震动器并保留分级）· 二进制 MD5 `bae3ef50f6584853ced724a5a7dd2adb` · 默认 `mode=ds4` · `hotkey_hold_ms=500`

---

## 一、为什么会有这个东西

### 1. 起因：官方 Remote Play 认不了机身手柄

AIR X 是 Android 14 掌机，机身自带手柄（内核节点 `AIR X Controller`，VID/PID `4001:0428`）。你想用它串流 PS5，但装上索尼官方 **PS Remote Play**（v9.5.0）后发现：**App 根本不认这个手柄**。它只列 DualSense / DualShock 4，并要求去蓝牙设置里配对索尼手柄。

原来的 AirXPadFix 用 uinput 把机身键伪装成 **Xbox 360 手柄**（`045e:028e`）。这招对 Chiaki、PS Play、大部分游戏都好使，但**官方 Remote Play 不认 Xbox 手柄**——它只按自己的白名单识别索尼手柄。

### 2. 走过的弯路（为什么最终选了现在的方案）

| 尝试过的方案 | 结果 | 卡在哪 |
|---|---|---|
| 现有 Xbox 360 代理 | ❌ 官方 RP 不认 | 045e 不在官方白名单 |
| 改 VID/PID 伪装成 DualSense | ❌ 大概率失败 | 按键映射对不上 + 无 hidraw + 过不了蓝牙配对流程 |
| 反编译修改官方 App | ❌ 不划算 | 判定逻辑在 stripped native 库里，重签名会破坏登录校验，每次更新失效 |
| 骗过"手柄检测"让 App 放行 | ❌ 同上 | 要骗的那道墙正是最难改的 native 层 |
| **UHID 造真 DS4（本方案）** | ✅ 成功 | — |

关键差别在于：前面几种都是在**骗 Android 的输入层**（造一个假 evdev 节点），而这个方案是**骗到 HID 层**——用内核的 UHID 接口造一个真正的 HID 设备，让内核自带的 `hid-sony` 驱动接管。这样生成的是**真 evdev + hidraw 节点**，VID/PID 是 `054c:09cc`（DS4 v2），和插了一根真 DS4 手柄在系统里没有区别。

### 3. 这台设备恰好具备条件

实测设备的内核（5.15.148-android13）这几个开关都是打开的：

- `CONFIG_UHID=y` —— 能用 UHID 造虚拟 HID 设备
- `CONFIG_HID_SONY=y` —— 内核自带 DS4 驱动
- `CONFIG_HID_PLAYSTATION=y` —— 也有 DualSense 驱动
- `/dev/uhid` 存在，且 adb shell 已在 `uhid` 用户组 —— root 守护进程可直接打开

这几个条件同时满足，是这条路能走通的前提。

### 4. 实证过程（不是纸上推演）

1. **最小 PoC**：先写一个只造 DS4 空设备、不接按键的程序。第一次 probe 失败（`failed to claim input`），查内核源码定位到 hid-sony 强制读 feature report 0x02 校准数据，且只校验首字节 = 0x02。补上后立刻成功：`Wireless Controller` 节点 + hidraw1 生成，Android 认出 `vendor=0x054c product=0x09cc`。
2. **端到端验证**：在设备连上 PS5 + 网络（ZeroTier 组网）后启动 PoC，进入串流画面，向虚拟 DS4 注入摇杆和按键——**画面里的角色真的动了**。证明官方 Remote Play 的 native 层接受 USB 类型的虚拟 DS4，不需要蓝牙配对、不需要真手柄。
3. **集成成工具**：把 PoC 的逻辑并进 AirXPadFix，新增 `ds4` 模式，复用原有的节点隐藏/恢复和休眠唤醒机制。
4. **修复实测问题**：你反馈 X/Y 反、RT/LT 反、RT 数值错——查内核 DS4 报告布局逐一修复（详见第五节）。

---

## 二、三种模式怎么选

配置只有 `mode` 一个关键项，三种取值（大小写不敏感）：

| 模式 | 实现方式 | 官方 Remote Play | Chiaki / PSPlay | 典型用途 |
|---|---|---|---|---|
| `ds4` | UHID 虚拟 DualShock 4（`054c:09cc`） | ✅ **认** | ✅ 认 | 想用官方 App 串流 PS5 |
| `xbox` | uinput 虚拟 Xbox 360，名称 `Xbox Wireless Controller`（`045e:028e`） | ❌ 不认 | ✅ 认 | 用第三方串流 / 玩 Android 游戏 |
| `classic` | 原始节点轮换，不造虚拟手柄 | — | — | 只想用系统原生手柄 |

**当前包默认 `mode=ds4`。**

> 配置里保留了一个旧的 `xbox_proxy` 开关，只在**没有写 `mode` 这一行**时才用作兼容推断（`true`→xbox，`false`→classic）。写了 `mode` 就以 `mode` 为准。`mode` 值写错会告警并回落到 `xbox`。

---

## 三、快速上手

### 安装（首次）

把 ZIP 解压到设备的 `/sdcard/Download/`，得到外层 `/sdcard/Download/AirXPadFix/`（含标准名 + 带前缀两套入口脚本、README 与内层 `AirXPadFix/`）。整棵目录可任意搬移，脚本按自身位置定位。可选：以 root 执行内层校验脚本：

```sh
sh /sdcard/Download/AirXPadFix/AirXPadFix/install.sh
```

校验脚本会检查文件完整性并建立 `state/` 目录；ZIP 直接解压到位时无需运行。

### 启动（本次升级只需这一步）

设备上已经装过的话，直接换掉 `airxpadfixd` 二进制和 `config.conf`，然后：

```sh
sh /sdcard/Download/AirXPadFix/AirXPadFix/stop.sh        # 停掉旧进程（如果在跑）
grep '^mode' /sdcard/Download/AirXPadFix/AirXPadFix/config.conf    # 确认 mode=ds4
sh /sdcard/Download/AirXPadFix/AirXPadFix/start.sh       # 启动
sh /sdcard/Download/AirXPadFix/AirXPadFix/status.sh      # 查看状态
```

`status.sh` 显示 `mode: ds4` 即生效。此时系统会多出一个 `Wireless Controller`（`054c:09cc`）——主手柄 + Touchpad + Motion Sensors 三个节点，和真 DS4 一样。之后打开官方 Remote Play，连上 PS5 就能用机身键操作了。

### 切换模式（手柄快捷键，无需重启）

**按住 SELECT（Share）键 + 对应按键 0.5 秒**，松开即完成切换（打包配置 `hotkey_hold_ms=500`，为最低可用值，可调 500–5000 ms）：

| 组合（按住 0.5 秒） | 切到 |
|---|---|
| SELECT + A（下面键） | `xbox`，Chiaki / PSPlay / 大多数游戏 |
| SELECT + B（右面键） | `ds4`，官方 PS Remote Play |

只保留这两个组合，互相切换；`classic` 不设热键，需要改 `config.conf` 后重启。切换成功会同时给两条提示：一条常驻状态栏通知「AirXPadFix · 模式已切换」（固定 tag 覆盖、不堆积），以及一条约 3.5 秒的**界面吐司**。吐司由 `bin/toast.dex` 经 `app_process` 以 shell uid 调用 `Toast.makeText()` 弹出；`start.sh` 会把它复制到 `/data/local/tmp/toast.dex`（默认 0644）供读取。原生 Android 14 上 `cmd notification post ... toast` 只是普通通知、不会浮出吐司，所以两者都要发。不想显示就设 `notify_on_switch=false`。

原理：物理节点虽然被隐藏且被守护进程 `EVIOCGRAB` 独占，但热键正是**从守护进程已经拿到的那份输入事件流里识别**的，所以 xbox/ds4 模式下都能用。切换时守护进程会先给旧虚拟设备补发按键松开、销毁旧设备、恢复原始节点，再创建新模式的设备，不会产生两个手柄打架或按键卡住。切换结果通过同一处写入 `config.conf` 的 `mode=` 和 `state/selected_mode`，重启后保持；`status.sh` 的 `selected mode:` 也显示当前选择。日志里有 `Hotkey switching mode ...` 记录。若目标桥创建失败，会回退到另一个桥接模式（ds4 ↔ xbox）而不是 classic，避免失去热键后无法再切回来（classic 无热键）。

> 稳定性：建桥后有 1.5 秒宽限期（`bridge_grace_ms=1500`），期间的物理输入丢失（隐藏节点、`hid-sony` 绑定造成的瞬时 `POLLHUP`）只记 WARN 不拆桥；连续丢失会加退避，避免"隐藏 → 断流 → 停止 → 重建"的自伤循环。`start.sh` / `status.sh` / `stop.sh` 现在会把守护进程完整日志打到屏幕，不再只显示结果。

如果想临时关闭热键：`hotkey_enabled=false`，然后 `sh /sdcard/Download/AirXPadFix/AirXPadFix/restart.sh`。

手动切换仍然可用（例如热键期间手柄休眠）：

```sh
# 切到 Xbox 代理（给 Chiaki / PSPlay 用）
sed -i 's/^mode=.*/mode=xbox/' /sdcard/Download/AirXPadFix/AirXPadFix/config.conf
sh /sdcard/Download/AirXPadFix/AirXPadFix/stop.sh
sh /sdcard/Download/AirXPadFix/AirXPadFix/start.sh

# 切回 DS4
sed -i 's/^mode=.*/mode=ds4/' /sdcard/Download/AirXPadFix/AirXPadFix/config.conf
sh /sdcard/Download/AirXPadFix/AirXPadFix/stop.sh
sh /sdcard/Download/AirXPadFix/AirXPadFix/start.sh
```

### 卸载

```sh
sh /sdcard/Download/AirXPadFix/AirXPadFix/uninstall.sh
```

卸载会先停服务、恢复原始手柄节点，确认没有残留恢复元数据后才删除文件。如果节点恢复失败会**中止卸载**并报错，避免把手柄弄丢。

---

## 四、键位映射（ds4 模式）

| AIR X 机身键 | DS4 对应 | 说明 |
|---|---|---|
| A 键 (BTN_SOUTH) | × Cross | |
| B 键 (BTN_EAST) | ○ Circle | |
| **上方键**（Y 丝印，BTN_WEST） | △ Triangle | 已按这台机器对调，见下方说明 |
| **左方键**（X 丝印，BTN_NORTH） | □ Square | 同上 |
| L1 / R1 | L1 / R1 | 肩键 |
| LT / RT（模拟扳机） | L2 / R2 | 模拟量 0–255 |
| SELECT / START | Share / Options | |
| MODE | PS 键 | |
| 左/右摇杆、十字键 | 原样映射 | |
| 返回键 (KEY_BACK) | 独立 companion 设备 | 系统返回功能不受影响 |

> **为什么 X/Y 是对调的**：这台机器换过键帽，现在是 Xbox 布局（Y 在上、X 在左），但固件上报的仍是原布局的方位键码——`BTN_WEST` 实际到了上面的键、`BTN_NORTH` 到了左面的键。所以做了对调：**按上面的键出 △，按左面的键出 □**。A/B 键未反馈异常，保持原样。

---

## 五、目录结构与脚本说明

```
/sdcard/Download/AirXPadFix/              ← 外层：入口脚本 + 说明
├── start.sh                 # 执行器实际执行的标准名入口 → 内层 start.sh
├── stop.sh / restart.sh / status.sh / uninstall.sh   # 标准名入口（同上）
├── AirXPadFix-start.sh      # 带前缀别名 → start.sh
├── AirXPadFix-stop.sh       # → 内层 stop.sh
├── AirXPadFix-restart.sh    # 先 stop 再 start
├── AirXPadFix-status.sh     # → 内层 status.sh
├── AirXPadFix-uninstall.sh  # → 内层 uninstall.sh
├── README.md                # 详细说明（本文档）
└── AirXPadFix/                           ← 内层：真正的内容
    ├── config.conf          # 配置文件（mode 在这里改）
    ├── bin/
    │   ├── airxpadfixd      # 守护进程二进制（arm64）
    │   └── toast.dex        # 界面吐司辅助 dex（start.sh 复制到 /data/local/tmp）
    ├── start.sh             # 启动：先 recover 节点，再把二进制复制到 /dev tmpfs 运行
    ├── stop.sh              # 停止：优雅退出 + 恢复节点 + 清理运行时
    ├── status.sh            # 状态：进程 pid / mode / 被隐藏节点 / 最近日志
    ├── install.sh           # 包完整性校验 + 建 state 目录
    ├── uninstall.sh         # 卸载（带安全检查）
    ├── recover.sh           # 恢复被隐藏的输入节点（崩溃自愈）
    ├── probe.sh             # 探测输入设备名称/能力，用于校准 config
    └── state/               # 运行时状态：pid、mode、节点快照、日志
```

所有脚本都用自身所在目录定位（`dirname "$0"`），没有写死的安装路径——整棵 `AirXPadFix/` 目录搬到任何位置都能用。外层入口脚本只是转调到内层同名脚本。

**关于两套入口与执行器机制**：AIR X 的 root 脚本执行器是把**用户选中的那一个脚本文件**单独复制到 `/data/cache/` 根目录再执行（实测：选中 `AirXPadFix-start.sh` → `cmd=[sh /data/cache/AirXPadFix-start.sh]`），并非复制整个目录。脚本被摘出目录树后 `dirname "$0"` = `/data/cache`，纯相对路径无法定位内层。因此：① 外层同时提供标准名（`start.sh` 等）和带 `AirXPadFix-` 前缀两套入口，都转调到内层真正脚本；② 每个外层入口先按自身位置找内层，找不到就回退到真实安装路径 `/sdcard/Download/AirXPadFix/AirXPadFix/`；③ 内层脚本自身全用相对路径（`INSTALL_DIR=$(dirname "$0")`），config/state/bin 相对目录树解析，整棵目录可搬移。绝对路径仅存在于入口脚本的最后兜底，是执行器机制所必需。

**为什么二进制要复制到 `/dev/airxpadfix/` 运行**：`/sdcard` 通常是 `noexec` 挂载，不能直接执行。start.sh 把二进制复制到 `/dev` 的 tmpfs 再启动，配置和日志仍留在 Download 里，这样重启后能恢复。

**为什么吐司 dex 放到 `/data/local/tmp/`**：`postAsShell()` 在 fork 后会 `setgroups(0)` 清空补充组，uid 2000（shell）随即失去 `sdcard_rw`，读不到 `/sdcard` 下的文件；而 `/dev/airxpadfix` 是 0700 root 专属。因此 dex 由 root 在启动时复制到全局可读的 `/data/local/tmp/toast.dex`（0644），`app_process` 以 shell uid 从这里加载。dex 缺失不会中断启动，只会让界面吐司失效（常驻通知仍在）。

---

## 六、注意事项与已知边界

1. **需要 root**：所有脚本都要求 root（节点隐藏/恢复、打开 `/dev/uhid` 都需要）。通过设备的 root 脚本执行器运行。
2. **不要同时跑两个手柄伪装**：ds4 / xbox 模式都要独占物理手柄节点。本工具同一时间只运行一个守护进程，切换请用 `stop.sh` + `start.sh`，不要手动并行启动。
3. **触摸板 / 陀螺仪不提供**：AIR X 机身没有这些硬件，虚拟 DS4 也不模拟它们。Remote Play 的基本操作不依赖这些。
4. **手柄震动（DS4 已直驱，xbox 走系统）**：`ds4` 模式下 hid-sony 把游戏震动写成 `UHID_OUTPUT`/`UHID_SET_REPORT`，本程序截获后用内核 FF（`EVIOCSFF` + `EV_FF`）直驱机身 `pwm-vibrator`，绕过 Android VibratorManager、保留 DS4 原始强弱分级。机身只有一个线性马达，无法还原 DualSense 的左右声道触觉。日志中 `[rumble] ... rumble ON ... -> body FF` 即表示转发生效。`xbox` 模式不经本程序，震动由串流客户端直接打 Android 系统震动通道，保持原样。完整原理、被否方案与风险见仓库根目录 [震动问题根因研判与 FF 直驱方案](../震动问题根因研判与FF直驱方案.md)。
5. **官方 App 更新**：本方案基于 Remote Play v9.5.0 实证。索尼更新 App 后理论上可能改变手柄识别逻辑；如遇更新后失效，先确认系统里 `Wireless Controller` 节点还在（说明桥接本身正常），再判断是否 App 侧变化。
6. **休眠唤醒**：复用原 AirXPadFix 的 inotify 机制监听 `/dev/input`，节点变化时自动重新同步。若休眠唤醒后手柄没反应，先试 `restart.sh`。
7. **崩溃自愈**：start.sh 启动前会自动跑 `recover.sh`，把上次崩溃遗留的隐藏节点恢复。如果恢复失败会拒绝启动并报错，避免手柄不可用。
8. **卸载的安全检查**：如果有节点处于隐藏状态（恢复元数据还在），卸载会主动中止——这是保护机制，不是 bug。先 `stop.sh` 正常停止再卸载。

---

## 七、故障排查

| 现象 | 排查 |
|---|---|
| `status.sh` 显示 not running | 看 `state/airxpadfix.log` 末尾的错误；确认以 root 执行 |
| 显示 running 但游戏里按键没反应 | 确认 `mode: ds4`；确认 `dumpsys input \| grep 054c` 有 `Wireless Controller` |
| 官方 RP 里没有手柄 | 节点存在但 App 不认时，先确认 RP 版本；本方案经 v9.5.0 实测有效 |
| 休眠唤醒后手柄失效 | `sh AirXPadFix-restart.sh` |
| 手柄整体消失 / 系统认不到手柄 | `sh /sdcard/Download/AirXPadFix/AirXPadFix/recover.sh`，再 `restart.sh` |
| X/Y 或扳机方向不对 | 本版已修复并实测正常；如仍有偏差，说明具体哪个键出来什么，针对性调整映射表 |
| 想确认虚拟手柄真的在 | `dumpsys input \| grep -i vendor` 应见 `vendor=0x054c`；`getevent -il` 应见 `Wireless Controller` |

---

## 八、技术原理速览（给想深究的人）

```
AIR X 机身手柄 (4001:0428, evdev)
        │  EVIOCGRAB 独占 + EVIOCGABS 读量程
        ▼
按键/轴 → DS4 USB input report (id=0x01, 64 字节)
        │  UHID_INPUT2 上报
        ▼
内核 UHID → hid-sony 驱动接管 → 生成 evdev + hidraw
        │  系统识别为 Wireless Controller (054c:09cc)
        ▼
官方 Remote Play 通过标准 InputDevice API 读到 → 串流到 PS5
```

几个关键点：

- **校准报告 0x02**：hid-sony 在 probe 时强制读 DS4 的校准 feature report，唯一硬校验是首字节 = report number。PoC 阶段就是栽在这里，补上后立刻 probe 成功。
- **DS4 USB 报告布局**：byte1–4 左右摇杆、byte5 面键+十字键、byte6 肩键+扳机数字位、byte7 PS 键+帧计数器、byte8 L2 模拟、byte9 R2 模拟。本版扳机和帧计数器的修复就是按这个布局做的。
- **动态量程**：摇杆/扳机用量程归一化到 DS4 的 0–255，不写死数值，换设备也能用。
- **互斥**：ds4 模式会隐藏物理手柄原始节点和虚拟节点，避免系统看到两个手柄打架；停止时按快照恢复（含属主、权限、SELinux 标签）。

详细研发记录见归档盘 `06_工作日志/2026-12-10.md`。

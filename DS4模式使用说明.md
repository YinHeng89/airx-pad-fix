# AirXPadFix DS4 模式使用说明

## 这是什么

在原 AirXPadFix 里新增了 `ds4` 桥接模式：把 AIR X 机身手柄通过 UHID 伪装成**真 DualShock 4**（054c:09cc, USB 总线），内核 `hid-sony` 驱动接管，生成 evdev + hidraw 节点。**索尼官方 PS Remote Play 已实证可识别并用机身键操作 PS5**。

同一套代码/脚本，用 `config.conf` 的 `mode` 切换，不影响原有 Xbox 代理模式。

## 设备已就位

- 二进制：`build/arm64-v8a/airxpadfixd`（MD5 `bae3ef50f6584853ced724a5a7dd2adb`，**2026-12-11 稳定性 + 真吐司 + DS4 震动内核 FF 直驱版**：X/Y 对调、扳机字节、帧计数器 + SELECT+A/B 互换 xbox/ds4 + 建桥宽限/退避、切换失败回另一桥接模式、三态统一、真吐司 + 常驻通知；DS4 rumble 经内核 FF 直驱机身震动器并保留分级；两层目录/相对路径不变）
- 吐司 dex：`root-package/bin/toast.dex`（MD5 前缀 `be621863`，源码见 `tools/toast/ToastShow.java`）
- 配置：`root-package/config.conf`（默认 `mode=ds4`，`proxy_name=Xbox Wireless Controller`，`virtual_vendor/product`、`hotkey_enabled=true`、`hotkey_hold_ms=500`、`notify_on_switch=true`、`bridge_grace_ms=1500`）
- 脚本：`status.sh` 增加 `selected mode:` 显示并打印完整日志；`start.sh` 启动时复制 toast.dex 到 `/data/local/tmp` 并打印日志；`stop.sh` 退出前打印日志

## 启动步骤（你自己执行）

```sh
# 1. 先停掉当前旧版守护进程（如果还在跑 proxy 模式）
sh /sdcard/Download/AirXPadFix/AirXPadFix/stop.sh

# 2. 确认 config 是 ds4（已是默认）
grep '^mode' /sdcard/Download/AirXPadFix/AirXPadFix/config.conf    # 应显示 mode=ds4

# 3. 启动新守护进程
sh /sdcard/Download/AirXPadFix/AirXPadFix/start.sh

# 4. 查看状态，确认 mode 显示 ds4
sh /sdcard/Download/AirXPadFix/AirXPadFix/status.sh
```

`status.sh` 里 `mode: ds4` 表示桥接已生效。此时系统里应出现 `Wireless Controller`（vendor 054c product 09cc）节点。

## 手柄快捷键切换模式（本次新增）

按住 **SELECT（Share）+ 对应键 0.5 秒**（打包配置 `hotkey_hold_ms=500`，最低可用值；可调 500–5000 ms），松开即切换，不需要 root 脚本入口、不需要重启：

| 组合 | 目标模式 | 用途 |
|---|---|---|
| SELECT + A | `xbox` | Chiaki / PSPlay / 普通游戏 |
| SELECT + B | `ds4` | 官方 PS Remote Play |

只保留 A/B 两个组合互相切换；`classic` 没有热键，需要改配置 + 重启。切换结果会写回 `config.conf` 的 `mode=` 与 `state/selected_mode`，保持三态一致。若目标桥创建失败，自动回退到另一个桥接模式（ds4 ↔ xbox），不回退到 classic，保证热键始终可用。

切换成功后会同时出现两条提示：一条常驻状态栏通知「AirXPadFix · 模式已切换」（固定 tag 覆盖、不堆积），一条约 3.5 秒的**界面吐司**，都注明切入的模式。吐司由 `bin/toast.dex` 经 `app_process` 以 shell uid 调 `Toast.makeText()` 弹出（`cmd notification post ... toast` 在原生 Android 14 上只是普通通知，不会真浮出）；`start.sh` 会把 dex 复制到 `/data/local/tmp/toast.dex`。可用 `notify_on_switch=false` 同时关闭两者。

验证：`status.sh` 里 `selected mode:` 与日志 `Hotkey switching mode ...`；`config.conf` 的 `mode=` 也会同步写回，重启后保持。

物理节点虽然在 ds4/xbox 模式下被隐藏且独占，但热键是从守护进程自身持有的输入事件流读取的，因此不受影响。切换时会先对旧设备补发按键抬起，销毁旧设备、恢复原始节点，再创建新设备；不会两个手柄同时出现，也不会按键卡住。

如不需要：`hotkey_enabled=false` + `restart.sh`；阈值用 `hotkey_hold_ms`（500–5000）调整。

## 手动切回 Xbox 代理模式

手柄休眠等场景下热键不可用，仍可编辑配置 + 重启：

```sh
sed -i 's/^mode=.*/mode=xbox/' /sdcard/Download/AirXPadFix/AirXPadFix/config.conf
sh /sdcard/Download/AirXPadFix/AirXPadFix/stop.sh
sh /sdcard/Download/AirXPadFix/AirXPadFix/start.sh
```

## 键位映射（ds4 模式）

| AIR X 物理键 | DS4 按键 |
|---|---|
| A (BTN_SOUTH) | Cross (×) |
| B (BTN_EAST) | Circle (○) |
| 上方面键 (BTN_WEST) | Triangle (△) |
| 左方面键 (BTN_NORTH) | Square (□) |
| L1/R1 | 同位肩键 |
| LT (ABS_BRAKE) / RT (ABS_GAS) | L2 (byte8) / R2 (byte9) |

> **X/Y 对调说明**：这台设备换过键帽为 Xbox 布局（Y 上、X 左），但固件上报的仍是原布局方位键码——`BTN_WEST` 到了上面的键、`BTN_NORTH` 到了左面的键。故 DS4 面键位做了对调：按上方 (Y 丝印) 出 △，按左方 (X 丝印) 出 □。
| SELECT / START | Share / Options |
| MODE | PS 键 |
| 左/右摇杆、十字键 | 原样映射 |
| 返回键 (KEY_BACK) | 独立 companion 设备保留，系统返回不受影响 |

## 技术要点

- 摇杆用 `EVIOCGABS` 读取物理量程动态归一化到 DS4 的 0–255，中位 128。
- `UHID_GET_REPORT` 校准报告 0x02 首字节回填 report number（hid-sony 的唯一硬校验）。
- UHID 与物理手柄 fd 同在一条 poll 循环，校准应答和按键上报不丢事件。
- `UHID_OUTPUT`（震动）和 `UHID_SET_REPORT` 两个入口都接了 rumble 转发：解析 DS4 report 的马达字节（实测 `data[4]/data[5]`），用内核 FF（`EVIOCSFF` + `EV_FF` play）直驱机身 `pwm-vibrator`，绕过 Android VibratorManager 以保留原始分级。节点按 sysfs name 查找、不硬编码 event 号；幅度变化才重传 effect，归零立即停止；日志带毫秒时间戳。
- 休眠唤醒复用原 AirXPadFix 的 inotify 节点恢复机制。

## 已知边界

- 触摸板、陀螺仪等 DS4 专属能力本版不提供（AIR X 机身也没有），Remote Play 基本操作不依赖。
- 机身只有一个线性马达，FF 直驱能保留 DS4 的强弱分级，但做不出 DualSense 那种左右声道触觉；换 DS4/DualSense 协议也解决不了。
- `xbox` 模式的震动由串流客户端直接打 Android 系统震动通道，不经本程序，保持原样。
- 震动方案的完整根因分析、被否方案与残留风险见仓库根目录 [震动问题根因研判与 FF 直驱方案](震动问题根因研判与FF直驱方案.md)。

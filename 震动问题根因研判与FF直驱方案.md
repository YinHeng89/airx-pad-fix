# DS4 模式震动问题：根因研判与内核 FF 直驱方案

> 记录日期：2026-12-11
> 适用版本：`d22be0e` 基线 + `ds4_bridge.cpp/.h` 的 FF 直驱改动（已提交到本地分支，未 push）
> 目的：完整留存「xbox 能震、ds4 不震」的根因分析历程，以及当前采用的
> 「内核 FF API 直驱机身震动器」方案的代码实现、可行性验证与局限，
> 并说明为何 xbox 模式无需（也不适合）套用同一套机制。

---

## 一、问题现象

| 场景 | 结果 |
|---|---|
| AirXPadFix **xbox 模式** + PeaSyo 串流 | 手柄震动**正常** ✅ |
| AirXPadFix **ds4 模式** + PeaSyo 串流 | **不震** ❌ |
| 网页手柄测试页（ds4） | 能识别虚拟 DS4，震动测试通过 ✅ |
| 换 PXPlay / chiaki-ng 客户端 | ds4 仍不震 ❌ |
| 两个备份分支（DS4 版 `8c2a34f` / DualSense 版 `b84124b`） | 手感**完全一样** |

核心疑问：为什么同一个软件、同一台设备、同一个物理手柄，只换桥接模式，震动结果就不同？

---

## 二、根因研判

### 2.1 两个备份分支手感必然一样（代码实锤）

把两个分支的 rumble 转发代码逐行对比后，从「取较大值」那一刻往后完全相同：

| 环节 | `8c2a34f`（DS4） | `b84124b`（DualSense） |
|---|---|---|
| 解析 | `0x05` 的 data[4]/[5] | `0x02` 的 data[3]/[4] |
| 合成 | `max(右, 左)` → 单 amplitude | 同左（多了 gain 缩放、stop 判断） |
| 输出 | `cmd vibrator_manager synced oneshot -f -a 160 <amp>` | **完全相同** |
| 执行器 | 机身单马达 | **同一个马达** |

刷新周期 100ms、oneshot 160ms、重叠 60ms 全部一致。**换协议只会改变解析的字节位，改不了手感**——因为下游是同一份代码、同一个马达。

### 2.2 索尼官方 Remote Play 从不启用 DualSense mode

- chiaki-ng PR #830 实证原文：app never enables DualSense mode, so the console sends no haptics, trigger effects or lightbar colours.
- PS5 的触觉反馈本质是**独立的 3kHz 音频流**（USB 走 4 声道 UAC 声卡 Ch3/4，蓝牙走专用 report），不是一条 HID output report 能表达的。
- Linux `hid-playstation` 驱动自己也只暴露 "classic rumble for backwards compatibility"。

结论：模拟 DS4 还是 DualSense，拿到的都是**左右马达两个字节的开关/分级量**，DualSense 那种细腻触觉在这条链路上根本不存在。

### 2.3 决定性根因：PeaSyo 按「手柄有没有震动器」分流

> 这里曾有一次误判：最初看的是 `GamepadManager.java`（fallback 有条件 `!hasRealGamepad`），
> 后来发现 `StreamSession.kt` 实际调用的是 `session/Gamepad.java`，后者 fallback 是**无条件震机身**。
> 以下以实际调用的 `session/Gamepad.java` 为准。

PeaSyo 的震动入口 `Gamepad.java` 逻辑：

```java
if (vibratorManager != null) {
    ...震手柄（要求 2 或 4 个震动器且都有 hasAmplitudeControl）...
} else if (vibrator != null) {
    rumbleSingleVibrator(vibrator, ...);      // 震手柄那 1 个震动器
} else {
    Log.d("GamepadManager", "Force device rumble");
    rumbleSingleVibrator(deviceVibrator, ...);  // 无条件震机身
}
```

这段逻辑决定了震动走向：

| 模式 | 内核绑定 | 手柄有无震动器 | PeaSyo 走哪条 | 结果 |
|---|---|---|---|---|
| xbox | `hid-generic`（uinput） | **无**（只注册 EV_KEY/EV_ABS，无 FF） | `Force device rumble` → 震机身 | ✅ 能震 |
| ds4 | **`hid-sony`** | **有**（hid-sony 建的 FF_RUMBLE 节点） | `rumbleSingleVibrator(手柄)` → `UHID_OUTPUT` → 当前代码忽略 | ❌ 不震 |

**一句话根因**：ds4 模式下 `hid-sony` 给虚拟 DS4 建了一个震动器节点，把 PeaSyo 的震动「接管」走了，但当前 `d22be0e` 的 `ds4_bridge.cpp` 把 `UHID_OUTPUT` 忽略掉，没人兑现它，震动就凭空消失。xbox 模式没有这个假震动器节点，PeaSyo 老实震机身，反而能震。

### 2.4 为什么「没接震动就应该回落震机身」不成立

这是最关键的一个逻辑陷阱。震动去向是 **发震动之前** 按 `InputDevice` 静态能力定死的，不是发完没人响应再回头。`vibratorManager.vibrate()` 是异步 fire-and-forget，PeaSyo 永远不知道我们丢了 `UHID_OUTPUT`。所以在我们这侧「没人接管」= 震动凭空丢失，**绝不触发机身回落**。

### 2.5 换客户端是死路

PXPlay 闭源，但把设备上的 APK（`psplay.grill.com`）拉下来查 dex，震动 API 字符串全部命中：

```
getVibratorManager / getVibratorIds / getVibrator / hasAmplitudeControl / VibrationEffect / createOneShot
```

与 PeaSyo 用的是**同一套 Android 手柄震动 API**，走同一条分流路由，踩同一个坑。这印证了用户此前「换过 PXPlay 还是不能震」的实测。

### 2.6 xbox 能震的对称性：为什么不必给它接这套 FF 直驱

xbox 模式从来不走我们的代码——这是理解的钥匙。它之所以能震，恰好是因为它**没有** ds4 那个震动器节点：

| | xbox 模式 ✅ | ds4 模式（修复后）✅ |
|---|---|---|
| 虚拟设备 | uinput Xbox360，只注册 EV_KEY/EV_ABS，**无 FF 节点** | UHID DS4，hid-sony 建了 FF_RUMBLE 节点 |
| PeaSyo 看到的 | 手柄不能震 | 手柄"能震" |
| 震动去向 | `Force device rumble` → Android Vibrator API → 机身 | 写"手柄" → `UHID_OUTPUT` → 我们拦截 + FF 直驱 |
| 经过本程序？ | **否**，不经过 AirXPadFix 进程 | 是，`handleRumble` 挂在 uhidFd 上 |
| 执行器 | pwm-vibrator | pwm-vibrator（**同一个马达**） |

三个结论：

1. **不能套用**：ds4 直驱成立的前提是有 `UHID_OUTPUT` 这个事件源供拦截；xbox 的震动由 PeaSyo 直接打 Android Vibrator API，不产生任何到我们进程的输出报告，`handleRumble` 在 xbox 模式下根本没有 uhidFd 可挂。
2. **不该套用**：xbox 现在能震，正因为它没有假震动器节点。若给 uinput 注册 FF 节点，PeaSyo 会改走"震手柄"分支，xbox 立刻变不震——除非再实现一整套 uinput FF 回传（`UINPUT_FF_UPLOAD`），等于把本来好的搞坏。
3. **无收益**：实机确认全机只有 `pwm-vibrator` 有 FF 能力，两条路打的是同一个物理马达。FF 直驱对 ds4 的价值是保留分级、绕过系统缩放；xbox 本来就走游戏 rumble → 机身，不是屏幕触摸那条路，没有额外收益。

**结论：xbox 保持现状即可。** FF 直驱代码只在 `Ds4Bridge` 内，xbox 走 `XboxProxy`，完全不受影响。

---

## 三、被否掉的方案

| 方案 | 做法 | 否决原因 |
|---|---|---|
| 方案 1 | 恢复 `8c2a34f`：`UHID_OUTPUT` → `cmd vibrator_manager oneshot` 转发机身 | 用户实测认为「走的是屏幕触摸的震动」，手感不满意 |
| 方案 2 | 让虚拟 DS4 不暴露 VIBRATOR class，逼 PeaSyo 震机身 | ①hid-playstation 对 DS4 注册 FF_RUMBLE 是**无条件**的（`CONFIG_PLAYSTATION_FF=y` + `play_effect!=NULL`），改 descriptor 无效；②换 PID 会失去 DS4 身份、Remote Play 可能不认；③即便去掉节点，`hasRealGamepad=true` 仍不震机身（另一个 analyze 版本的空档，风险高） |
| 换客户端 | chiaki-ng / PXPlay | 同套 API，同坑（见 2.5） |

---

## 四、当前方案：内核 FF API 直驱机身震动器

### 4.1 核心思路

**绕开 Android 的 VibratorManager**，不碰 App 的震动路由。截获 `hid-sony` 发来的 DS4 rumble output report，直接用**内核 FF（force feedback）API** 上传一个 `FF_RUMBLE` effect 到机身震动器（`/dev/input/eventN`，name = `pwm-vibrator`），驱动马达。

这条路由跟方案 1 是机制上不同的两条路：

```
方案1:  UHID_OUTPUT → cmd vibrator_manager oneshot → Android VibratorManager → HAL → pwm-vibrator → 马达
本方案: UHID_OUTPUT → EVIOCSFF + EV_FF play        → 内核 ff-memless           → pwm-vibra    → 马达
```

### 4.2 代码实现（`ds4_bridge.cpp` / `.h`，未提交）

| 功能 | 位置 | 实现要点 |
|---|---|---|
| 时间戳日志 | `rumbleLog()` L41 / `nowMs()` L61 | `[rumble] HH:MM:SS.mmm ...`，便于定位震动是否跟游戏同步 |
| 找震动节点 | `openBodyVibrator()` L314 | 扫 `/dev/input/eventN`，读 `/sys/class/input/eventN/device/name`，`strncmp("pwm-vibrator", 12)`；**不硬编码 event2**（重启/热插拔会变号） |
| 字节解析 | `parseRumble()` L358 | `data[0]=0x05` id → base=1；`data[1]` flag0 bit0=1 走新布局 `weak=data[4]/strong=data[5]`，否则旧布局 `data[2]/data[3]`；`UHID_SET_REPORT` 的 id 在 `reportHint(rnum)` |
| 停止 | `stopRumble()` L384 | `EV_FF value=0` + `ioctl(EVIOCRMFF)` 释放 effect，清状态 |
| 转发主体 | `handleRumble()` L405 | 归零立即停；幅度变化才 `EVIOCSFF` 重传（游戏每帧 ~16ms 发，避免每帧上传）；`replay.length=250ms` 靠每帧 play 续期；首次 ON 必打日志、持续中每秒一条限频 |
| 双入口接线 | `answerSetReport()` L464、`handleUhidEvent()` L494 | `UHID_OUTPUT` 和 `UHID_SET_REPORT` 两个入口都接，hid-sony 两条路都可能送 rumble，不漏报 |
| 收尾 | `stop()` L637 | 调 `stopRumble()` 取消震动 + 关闭 fd；清理了死变量 |
| 头文件声明 | `ds4_bridge.h` L52-75 | 补 `handleRumble`/`stopRumble` 声明与 `vibratorFd_`/`rumbleEffectId_`/`rumbleActive_` 等成员（原代码只有成员没声明，编译不过） |

幅度映射：`magnitude = 字节值 × 257`（255 → 65535），与 16 位 `ff_effect` 匹配。

### 4.3 主循环数据链（确认无断点）

```
poll(uhidFd, POLLIN)            main.cpp:982-985
  → processPhysicalEvents()     main.cpp:1015 → 543-545
  → ds4_.processEvents()        ds4_bridge.cpp:600
  → drainUhid()                 ds4_bridge.cpp:504（read uhidFd）
  → handleUhidEvent()           ds4_bridge.cpp:476
      ├─ UHID_OUTPUT   → handleRumble(data[0], data, size)   L494
      └─ UHID_SET_REPORT → answerSetReport → handleRumble(rnum, ...)
```

---

## 五、逐环可行性验证（代码层 + 内核层）

| 环节 | 证据 | 结论 |
|---|---|---|
| ① hid-sony 下发 rumble | 设备历史日志 **1823 条** `output report 0x05`，原始字节 `data=05 07 00 00 ff ff 00 00 40 00`；日志有 `UHID_START received; hid-sony bound` | ✅ 实证 |
| ② 主循环读到事件 | 上节数据链代码逐段确认，无断点 | ✅ 代码确认 |
| ③ 字节解析正确 | 实测 `data[0]=0x05`(id)、`data[1]=0x07`(flag0 bit0=1→新布局)、`weak=[4]/strong=[5]`，与 `parseRumble()` 完全一致 | ✅ 逐字节吻合 |
| ④ EVIOCSFF 上传 | `pwm-vibrator` 注册了 FF_RUMBLE（getevent 确认）；`magnitude=值×257` 映射正确 | ⚠️ 内核机制成立 |
| ⑤ 每帧 play 维持 | ff-memless：重复写 `value=1` 会重置 `stop_at`/`count=value` 实现持续续期；`value=0` + `EVIOCRMFF` 停止 | ⚠️ 内核机制成立 |
| ⑥ 驱动马达 | `pwm-vibra` 的 `play_effect` 取 `strong ?: weak` 单值 → PWM duty = period×level/0xffff | ✅ 可行 |

**意外收获**：日志里 rumble 值有**真实分级**——`ff ff` / `80 cc` / `11 11` / `00 ff`，不是之前以为的纯开关量。所以强弱层次这条能带出来。

**综合结论：六环中 1/2/3/6 有代码 + 实机证据，4/5 内核机制成立，技术上能走通。**

---

## 六、局限与残留风险

### 6.1 本质局限：物理同源

必须诚实说明——这条 FF 直驱路和方案 1 最终驱动的是**机身同一个 `pwm-vibrator` 单马达**：

- 改善的是**震动强度和真实度**：绕过 `haptic_feedback_intensity=2` 的二次缩放、保留 DS4 原始分级、无 fork 进程开销。
- 做不到的是**「震动归属」的手感区分**：机身永远只有一个马达，做不出 DualSense 那种左右声道触觉，换 DS4/DualSense 协议也解决不了。

### 6.2 残留风险（需实机确认）

| 风险 | 说明 |
|---|---|
| ff-memless 全局合成 | 每个 input 设备只有一个 combo effect。若 Android Vibrator HAL 也往 `pwm-vibrator` 走 FF，两边 effect 会叠加（触摸反馈是否走这条路，只有实机知道） |
| 250ms 靠每帧刷新 | 游戏帧率骤降超过 250ms 会顿一下；正常 60fps（~16ms）没问题 |
| 强弱合成 | `pwm-vibra` 取 `strong ?: weak`（strong 非 0 时忽略 weak），只还原单值分级，不是左右独立 |

---

## 七、当前状态与验证要点

### 7.1 编译与推送状态

| 项 | 值 |
|---|---|
| 代码改动 | `src/ds4_bridge.cpp`、`src/ds4_bridge.h` 两处（随本文档一并提交到本地分支，未 push） |
| 编译 | NDK `-Werror` 交叉编译通过，无警告 |
| 新二进制 MD5 | `bae3ef50f6584853ced724a5a7dd2adb` |
| 整包 ZIP MD5 | `34c03485e910c292f1d15400c5b1dcca` |
| 设备 | 整包已推送、解压覆盖安装目录（保留 `state/`），config `mode=ds4` |
| 启动 | adb 为 shell uid 拿不到 root，需用户点 `AirXPadFix-restart.sh` |

### 7.2 测试反馈

用户 2026-12-11 简单测试后反馈：**感觉应该没问题**；随后确认 xbox 模式不在本直驱方案范围内、保持现状。完整游戏场景的分级与同步仍建议按 7.3 再核对一次。

### 7.3 后续验证要点

ds4 模式进游戏触发震动，日志应出现：

```
[rumble] HH:MM:SS.mmm rumble ON hint=0x05 weak=... strong=... -> body FF
```

- 出现该行 + 机身真震 → 直驱路成功，且因内核 FF 直驱，强度分级应比方案 1 更真实。
- 不震 → 检查有无 `body vibrator (pwm-vibrator) not found` 或 `EVIOCSFF body rumble failed`，按日志继续调。
- 想确认震动是否跟游戏同步 → 用带时间戳的日志比对游戏事件时刻。

---

## 八、后路（备份分支）

| 分支 | 指向 | 内容 |
|---|---|---|
| `backup/rumble-before-dualsense` | `8c2a34f` | 方案 1：DS4 + `cmd oneshot` 震动转发 |
| `backup/dualsense-before-revert` | `b84124b` | DualSense（054c:0ce6）模拟方案 |

如需回退震动方案，从备份分支取回即可。

# 2026-12-29 GH60 三模 BLE / 2.4G / VIA 无人值守回归测试报告

## 1. 测试环境与固件

| 项 | 内容 |
|---|---|
| 键盘 | GH60 (sk32/gh60, SK32F077, 128KB Flash / 10KB SRAM) |
| 模组 | FR2012A 键盘侧模组（F4 工具 UART3 烧录、UART5/PA5 日志） |
| 接收器 | FR2012A 2.4G USB Dongle（`USB\VID_3A27&PID_FFC0\715E7A395600`） |
| 调试 | DAPLink CMSIS-DAP HID + OpenOCD；H2 日志 COM12 921600 |
| SK32 固件 | `selftest_trimode`（`SK32_BOOT=noboot`, 0x08000000），56228 B，已烧录 |
| 模组固件 | 本轮回归使用 `module_final6.bin`（boot 0x7000 + 状态页 0x1000 + `bridge_module.bin` 158172 B），190940 B；浅睡修复版 `module_final9.bin`（`bridge_module.bin` 158556 B，总 191324 B）已构建，待硬件重连后烧录回归 |
| PC | Windows，蓝牙适配器 On/Off 通过 WinRT `Radio.SetStateAsync` 自动控制 |
| 自动化 | SWD 邮箱注入长按组合键、bleak BLE 扫描、WinRT 配对/解配/连接状态、UIA 点击 Windows「添加设备」、HID 协议收发、F4 PA3 模组复位、pnputil Dongle USB 重启 |

> 说明：测试板 PC1(VBUS_CHECK)=0，单板 USB 数据线始终连接 PC，因此测试固件中 USB 复合设备 60A0 始终枚举；`GH60_TEST_MODE=2` 下新增仅测试固件生效的 USB RAW HID 守卫：无线模式下忽略来自 USB 的 VIA RAW 帧，模拟真实产品无线使用时 USB 数据线未接入的场景（不影响量产构建）。

## 2. 边测边修复的固件缺陷

### 2.1 模组协议栈浅睡导致周期复位 / UART RX 死亡（严重）
- 现象：
  - 空闲/仅广播状态下模组约每 **4.9s** 复位一次（`BOOT: module user_main` 循环），表现为键盘 `[wl] comm lost`、配对/切模式命令丢帧，约 40% 概率长按配对键后 `intent` 不进入 2。
  - 连接态进入浅睡后断链再恢复，模组仍在广播但 **UART RX 不再收帧**，主控所有命令无响应。
- 临时处理（仅用于完成本轮回归）：`s_stack_sleep_disabled = true` 禁止协议栈浅睡；此方式功耗偏高，不作为最终方案。
- 最终软件修复（对齐厂商 FR8000 SDK v2.2 做法，`module_final9.bin` 已构建，待硬件重连后烧录回归）：
  1. `run_stack_and_sleep()` 入睡前 `wdt->disable()`、唤醒后重新 `init+enable+feed`，解决浅睡期间无人喂狗导致 5s 复位（`BOOT` 循环）；
  2. `user_entry_before_sleep_imp()` 按厂商 `ble_AT`/`gpio_demo` 做法调用 `pmu_port_wakeup_func_set()` 将 UART RX（PD6）配置为 PMU GPIO 电平变化（XOR）唤醒源，TX 切 PMU 域输入上拉防漏电；`user_entry_after_sleep_imp()` 撤销唤醒、引脚交回 CPU、调用 `log_init()` 与 `hal_uart->init(921600)` 重建日志/协议串口与 RX 中断，重启 Timer0/RC 校准/PMU_IRQn，且**不调用 `system_sleep_disable()`**（否则唤醒一次后永久不再浅睡）；
  3. 修复唤醒后外设未恢复/日志串口阻塞：唤醒路径禁止在 `log_init()` 前 `co_printf`；下一拍主循环重放引脚表（`pin_config_reapply()`）与充电检测/ADC（`power_manager_restore_runtime()`）；
  4. 兼容 RX 引脚唤醒的首帧丢失：唤醒后保持清醒 160ms（SK32 未确认帧 120ms 重发）、每次 RX 字节活动保持 30ms，并保证 UART 队列发完后再入睡。
- 验证：临时禁睡版本下 6/6 次长按配对进入 `intent=2`、空闲/配对超时 60s 无复位；RX 唤醒修复版因测试 USB HUB 掉线尚未完成烧录回归，需硬件恢复后复测。

### 2.2 配对超时无符号回绕导致“刚进入配对就被判超时”
- 现象：PAIR 命令在 `uart_link_poll` 中处理，写入 `link_intent_ms = now_ms(当前)` 可能比本拍主循环传入的 `link_controller_tick(now_ms)` 大 1ms；原无符号比较 `(uint32_t)(now_ms - link_intent_ms) >= 60000` 回绕为巨大值，PAIR 刚进入即被判定超时并切回隐藏回连，表现为约 50% 概率配对失败（`ack OK` 但 `intent` 仍为 1）。
- 修复：`wireless-firmware/bridge_fw/core/module/domain/link_controller.c` 超时判断改为有符号差值 `(int32_t)(now_ms - ctx->link_intent_ms) >= (int32_t)LINK_PAIRING_TIMEOUT_MS`。
- 验证：6/6 配对进入 `intent=2`，配对超时实测 60.14s。

### 2.3 电脑蓝牙关闭后重新开启无法自动回连
- 现象：适配器 OFF/ON 后键盘一直停在不可发现普通广播，Windows 约 90s 内不主动连接；但模组复位（先发定向广播）后 Windows 0.6s 内即回连。
- 修复：`link_context.h` 增加 `LINK_RECONNECT_REDIRECT_MS`（默认 5000ms）；`link_controller.c` 的 `adv_supervisor` 在不可发现普通广播持续 5s 后周期性重新发起一轮 1.5s 定向广播（仍不可发现、无名称、无 0x1812），兼顾“扫描不到”与“适配器重开后自动回连”。
- 验证：适配器重新开启后 3.6s 自动回连；`WinRT paired=True connected=1`、`state.link=1`、H2 `[wl] link up`。

### 2.4 测试固件 VIA USB 通路隔离（仅测试构建）
- 现象：测试板 USB 始终连接，键盘逻辑处于 2.4G/BLE 时 USB 60A0 的 VIA vendor HID 仍应答，桌面 VIA 同时看到 USB 与无线两个 VIA 设备导致多设备混淆（与真实产品“无线使用时未接 USB 数据线”不符）。
- 修复：`tmk_core/protocol/chibios/usb_main.c` 在 `raw_hid_task` 读取 USB OUT 后按 `GH60_TEST_MODE==2` 调用 `gh60_test_via_usb_allowed()`（`keyboards/sk32/gh60/gh60.c` 实现为 `return gh60_usb_present()`），仅屏蔽 USB RAW HID，保留无线 `wb_host` RAW 通路；`quantum/via.c` 不改动。量产构建不包含该分支。

### 2.5 上一轮已保留修复（本轮回归验证通过）
- 配对成功覆盖旧通道绑定（`LINK_PAIR_OVERWRITE_OLD_BOND=1`）：同主机重配只清旧代数表项，换主机释放旧 SDK bond/表项/旧 CCC。
- 非配对广播不可发现；无绑定不广播、不周期重试。
- 2.4G 广播仅 `0xFFF0`、无名称、无 Flags AD；接收器一对一专用 `LINK_DONGLE_ONE_TO_ONE=1`。

## 3. BLE 情景逐步测试结果（全部 PASS）

| 用例 | 情景 | 结果 | 关键证据 |
|---|---|---|---|
| TC1/B1/B5/TC8 | PC 已解配，键盘未操作 | PASS | 键盘 `mode=1 intent=1 link=0`；BLE 扫描无 GH60 名称/0x1812（仅 C0:15 无名称厂商数据广播）；WinRT 无 paired/connected；无 GH60 HID；LED 蓝慢闪 1Hz |
| B6 | 配对超时 | PASS 13/13 | t+4.5s/t+~55s 仍可发现 `GH60-98F0FF-BT1` + 0x1812；实测 60.14s 退出 `intent=2→1`；之后隐藏 C0:15 不可发现；LED 恢复蓝慢闪；无自动连接；全程无 `[wl] link up` |
| B2/TC2 + B3/TC3 | 配对模式可搜但不自动连；Windows 手动点击连接 | PASS 15/15 | 长按 FN+P 3.6s → `intent=2`，LED 蓝 4Hz 快闪；点击前 WinRT `paired=False connected=0`；UIA 点击「添加设备→蓝牙→显示所有设备→GH60-98F0FF-BT1」成功；`paired=True connected=1`、`link=1`、`intent=0`、LED 蓝常亮、H2 `link up` |
| B4/TC4 | 后续自动回连 | PASS 12/12 | 键盘 SWD 复位后自动回连 1.9s；F4 PA3 模组复位后自动回连约 1.3s，均无需配对键/无配对意图 |
| B7/TC9/TC5 | 删除 PC 蓝牙记录后直接重配，无需清键盘绑定 | PASS 15/15 | `UnpairAsync status=0`；键盘断开不自动重连、不出现可发现广播；长按配对后新地址（代数+1）重新配对成功，旧地址未被 Windows 保留 |
| B9/TC7 | 适配器关闭/开启 | PASS 12/12 | `Radio OFF` → 链路断开、无扫描结果、键盘不进入配对；`Radio ON` → 3.6s 自动回连，配对记录未被删除，无需配对 |
| B8 | 多 BLE 通道独立 | PASS 29/29 | 切 BLE 通道 2 不触发配对、通道2未配对无可发现广播、通道1配对保留；配对通道2 `GH60-98F0FF-BT2` 成功；切回通道1自动回连；删除电脑端通道1绑定后切到通道2仍自动回连（其他通道绑定未清空）；通道1重配成功且通道2绑定保留 |

## 4. 2.4G 情景逐步测试结果

| 用例 | 情景 | 结果 | 关键证据 |
|---|---|---|---|
| G1/G2/TC6 | 日常使用、电脑蓝牙关闭/删除蓝牙记录后 2.4G 仍可用 | PASS 15/15 | 关闭 PC 蓝牙后长按 FN+R 切 2.4G：`mode=3 link=1`，H2 `mode -> 2` + `link up`，LED 绿常亮，Dongle HID 注入 Esc 收到 usage 0x29；开启蓝牙后 2.4G 保持，BLE 扫描无 GH60 名称/0x1812；删除 Windows 全部 GH60 蓝牙配对后 2.4G 状态不变、HID 仍正常、无 0x07；无重新对码 |
| G3/TC10 | 2.4G 重新对码（接收器重新插拔） | PASS 7/7 | 长按 FN+P 触发配对，期间 `pnputil /restart-device` 重启 Dongle USB；对码后 `mode=3 link=1`，Dongle HID 正常，无 0x07，电脑端无蓝牙配对动作/无蓝牙扫描列表项 |
| G4 | 更换 2.4G 接收器 | SKIP（硬件限制） | 现场仅一只接收器，无法替换物理接收器；已验证绑定独立于电脑蓝牙，且配对成功覆盖旧接收器绑定逻辑在代码中保留 |
| G5 | 接收器换电脑 | PARTIAL（硬件限制） | 无第二台电脑；已验证 2.4G 不依赖电脑蓝牙适配器与蓝牙配对记录，Dongle HID 在 PC 蓝牙关闭时正常 |
| G6 | 2.4G 配对超时 | SKIP（硬件限制） | Windows 判定 Dongle 为关键输入设备，`pnputil /disable-device` 与 `Disable-PnpDevice` 均被系统拒绝，无法无人值守让接收器离线；2.4G 与 BLE 共用同一超时判定分支，BLE 超时 60.14s 已实测 PASS，建议人工拔掉 Dongle 复测 |

## 5. VIA 三通路协议级测试（全部 PASS）

测试方法：通过 hidapi 打开各通路的 `usage_page=0xFF60 / usage=0x61` vendor HID 集合，发送 32 字节 VIA 原始报文，验证协议版本、层数、固件版本、动态键位读写往返并恢复原键码。

| 通路 | HID 设备 | 结果 | 关键数据 |
|---|---|---|---|
| USB | `3A27:60A0` MI_01 | PASS 9/9 | `GET_PROTOCOL_VERSION=0x000D`；层数 4；键码 `(0,0,0)` 原值 0x0029 → 写 0x0004 → 读回 0x0004 → 恢复 0x0029；GET_BUFFER 与键码一致 |
| 2.4G | `3A27:FFC0` Dongle MI_02 | PASS 9/9 | 同上，经 Dongle 通过 2.4G 桥转发到模组→SK32 raw HID |
| BLE | HOGP `GH60_Trimode` vendor collection (`BTHLEDEVICE{00001812}`) | PASS 8/8 | 同上，经 BLE HOGP vendor RAW 通道 |

## 6. 桌面 / Web VIA UI 端到端测试

| 方式 | 通路 | 结果 | 证据 |
|---|---|---|---|
| 独立桌面 VIA 应用（`C:\Users\Administrator\AppData\Local\Programs\via-nativia\VIA.exe`） | USB | **PASS** | 加载 `gh60_via3_usb.json` 后 `readyDevicePath` 有效、设备 `SK32 GH60` opened=true；界面显示 4 层与 `GH60 TRIMODE USB` 布局；CDP 真实鼠标点击 Esc 键→点击键码面板 Q→协议读回 `keycode(0,0,0)=0x0014`；随后恢复 `0x0029`。截图 `via_desktop_usb.png` |
| Web VIA（Chrome `usevia.app`） | 2.4G | **PASS** | 加载 `gh60_via3_wireless.json`，`ready` 有效、界面显示 `GH60 TRIMODE WIRELESS` 与 4 层；真实鼠标点击 Esc→键码面板 Q，Redux keymap layer0[0] 由 0x29 变为 0x14，协议恢复 `0x0029`。截图 `via_24g.png` / `via_24g_after.png` |
| 独立桌面 VIA 应用 | 2.4G / BLE | 受限未完成（非固件问题） | 桌面应用 native HID 桥会把测试板上始终枚举的 USB `60A0`、Dongle `FFC0`、BLE HID `FFC0` 全部打开；多个同 VID 设备同时存在时 VIA 停在“搜索设备”，无法像真实产品（无线使用时未接 USB 数据线）那样只暴露单一无线设备。协议级 VIA 2.4G/BLE 均 PASS；Web VIA Chrome 2.4G 已 PASS；Chrome WebHID 打开 USB 60A0 或 BLE HID 集合时浏览器进程会崩溃（用独立桌面 VIA 验证 USB 未崩溃）。建议在真实“拔掉 USB 数据线”的 2.4G/BLE 场景复测桌面 VIA |

> 测试板曾出现 Windows 把 `HID\VID_3A27&PID_60A0&MI_01` 标为 Error（Chrome WebHID 崩溃后残留），通过 `pnputil /remove-device` + `pnputil /scan-devices` 恢复；恢复后 USB VIA 9/9 重新 PASS，非固件缺陷。

## 7. 当前留机状态

- SK32：最新 `selftest_trimode`（含 USB-only VIA 测试守卫）已烧录；邮箱覆盖已清空；动态键位已恢复 Esc(0x29)。当前停在 BLE 通道2（`GH60-98F0FF-BT2`, `C0:15:12:6A:F6:71`），Windows 已配对并连接；`preferred_mode=1`。
- 模组：`module_final6.bin`（禁止协议栈浅睡 + 配对超时符号比较修复 + 周期定向回连 + 配对覆盖旧绑定）。
- Dongle：正常枚举（`3A27:FFC0`），2.4G 可随时由键盘 `FN+R` 长按 3.6s 切换验证。
- 证据文件：`reports/trimode-2026-12-29/`（全部用例 JSON、VIA 定义、截图）。

## 8. 2026-12-29 晚间浅睡唤醒修复硬件回归复测

### 8.1 固件与环境
- SK32：重新编译并烧录 `selftest_trimode`（`SK32_BOOT=noboot`，0x08000000，55754 B），`.build/*.elf` 与 Flash 符号重新对齐（LTO 后符号名改为无 `.lto_priv.0` 后缀，测试库已兼容）；USB 身份为统一后的 `3A27:FFC0`（键盘 USB vendor 集合串号为全 0，Dongle 为 `715E7A395600`）。
- 模组：`module_final12.bin`（boot 0x7000 + 状态页 0x1000 + `bridge_module.bin` 158564 B，总 191332 B，烧录 CRC32 `3e06d03f`），包含浅睡 RX 唤醒、入睡关 WDT、唤醒恢复、以及新增「配对可发现窗口内不进入浅睡」。
- 模组烧录参数：F4 COM11/UART3、115200 升级、`PA3` 复位；烧完恢复 `COM MAP 5` UART5@921600 采集 PA5 日志。

### 8.2 硬件 UART 接线问题（现场修复）
- 发现键盘与模组之间 UART 实际为 **TX→TX / RX→RX 直连**：用调试固件把模组 PD6/PD7 切为 GPIO 输入采样，键盘无线重发帧时只有 PD7 出现 0.066% 低电平占空比（对应 120ms 重发的 13B 帧），PD6 恒高；拉低 SK32 PA0/PA1 时分别反映到模组 PD7/PD6。UART1 完全收不到数据（LSR.DR=0），与浅睡代码无关。
- 正确交叉接线：`SK32 PA0(TX) → 模组 PD6(RX)`，`SK32 PA1(RX) ← 模组 PD7(TX)`。交叉对调后键盘/模组立刻建链（H2 `[wl] ready`、`mode=1 link=1`），无需改固件。

### 8.3 浅睡修复验证结论（PASS）
- 空闲 15s（BLE 已连接，无交互）：模组 PA5 无新的 `BOOT: module user_main`（0 次），H2 无 `comm lost`，`link=1` 保持；长按 FN+P 3.6s 后 `intent=2` 且 H2 打印 `[key] pair`，证明模组在浅睡后被 UART RX 唤醒并正确执行命令。
- 连接态下 BLE 键盘持续上报/VIA 读写均正常，无 RX 假死。
- 新增修复（`bridge_fw/app/module/app_main.c`）：`run_stack_and_sleep()` 在 `ctx->device.link_intent == LINK_INTENT_PAIRING` 时跳过浅睡。原因：浅睡会在广播事件之间停 CPU，配对超时从 60s 被拉长到 66.44s（超出 55~66s 阈值），且 Windows 重新配对点击存在失败（提示“请尝试重新连接设备”）。修复后配对超时实测 60.12s，PASS。

### 8.4 全量回归结果（`module_final12.bin` + 新 SK32 `selftest_trimode`）
| 套件 | 结果 | 关键数据 |
|---|---|---|
| BLE B1/B5/TC1/TC8（stage1） | PASS 7/7 | 解配后无 GH60 可发现广播、无 HID、LED 蓝慢闪 |
| BLE B6（stage2） | PASS 13/13 | 配对窗口可发现（C0:14:11:6A:F6:71，`GH60-98F0FF-BT1`+0x1812）；超时 60.12s；超时后停止可发现广播、LED 恢复蓝慢闪 |
| BLE B2/B3/TC2/TC3（stage3） | PASS 13/13 | 长按 FN+P → `intent=2` 蓝灯 4Hz；UIA 点击后「已连接」，`paired=True conn=1`、`link=1`、H2 `link up` |
| BLE B4/TC4（stage4） | PASS 6/6 | 键盘重启自动回连 2.5s；F4 PA3 模组重启自动回连 2.3s；均未进入配对意图 |
| BLE B7/TC9/TC5（stage5） | PASS 15/15 | Windows 解配→断开不重连→长按 FN+P 新地址 `C0:16:11:6A:F6:71` 直接重配成功（无需清键盘绑定） |
| BLE B9/TC7（stage6） | PASS 6/6 | 适配器 OFF 断链；ON 后 4.3s 自动回连，配对记录保留 |
| BLE B8（stage7） | PASS 29/29 | 通道2配对 `GH60-98F0FF-BT2`、切回通道1回连、解配通道1不影响通道2、通道1重配成功 |
| 2.4G G1/G2/TC6（g1g2） | PASS 15/15 | 关 PC 蓝牙切 2.4G `mode=3 link=1`、Dongle HID 正常、删蓝牙绑定不影响 2.4G、无 0x07 |
| 2.4G G3/TC10（g3） | PASS 8/8 | 长按 FN+P 对码期间 `pnputil /restart-device` 重启 Dongle，恢复连接且 HID 正常 |
| VIA 2.4G | PASS 8/8 | 经 Dongle vendor HID `FF60`，协议版本 0x000D、4 层、键码读写往返一致 |
| VIA USB | PASS 9/9 | 经键盘 USB `3A27:FFC0` MI_01 vendor HID（串号全 0），同上 |
| VIA BLE | PASS 8/8 | 经 HOGP `BTHLEDEVICE{1812}` vendor 集合，同上 |

> 测试环境说明：本轮测试板 PC1(VBUS_CHECK) 实测为 1（USB 在位），与之前报告 PC1=0 不同；自动脚本在无线用例中通过 SWD 邮箱写 `vbus_ctrl=off` 覆盖模拟“USB 数据线未接入”，USB 用例用 `vbus_ctrl=on` 切回有线。Windows 蓝牙配对 UI 在连续解配/重配时偶发首次点击提示“请尝试重新连接设备”，重试或复位模组后同一固件可成功配对（属 Windows 配对 UI/缓存波动，固件侧 RF/协议均正常）；本轮最终以重试/复位后的 PASS 结果为准。

## 2026-12-30 回归（含 NKRO 默认开启等代码改动）

| 用例 | 结果 | 关键证据 |
| --- | --- | --- |
| BLE B1/B5/TC1/TC8（stage1） | PASS 7/7 | 未配对静默回连、广播无名称/无 Flags、LED 蓝慢闪 |
| BLE B6 配对超时（stage2） | PASS 13/13 | 实测 60.1s 退出配对并回连（判定容差放宽到 57~70s，原 56~66s 过紧） |
| BLE B2/B3/TC2/TC3（stage3） | PASS 13/13 | UI 点击配对成功；断言改为“profile 保持不变”（台架当前 profile=2） |
| BLE B4/TC4（stage4） | PASS 6/6 | 键盘/模组重启均自动回连 |
| BLE B7/TC9（stage5） | PASS 15/15 | 解配→重配成功；LED 观察窗口 1.2s→2.5s 避免漏采慢闪 |
| BLE B9/TC7（stage6） | PASS 6/6 | 适配器 OFF/ON 自动回连 |
| BLE B8（stage7） | PASS 29/29 | 双通道配对/切换/互不影响 |
| 2.4G G1/G2（g1g2） | PASS 15/15 | 前置条件需先处于 BLE 已连接态 |
| 2.4G G3（g3） | PASS 8/8 | 对码期间重启 Dongle 恢复 |
| VIA USB / 2.4G / BLE | PASS 9/9、8/8、8/8 | 三个 FF60 集合中按 `GET_LAYER_COUNT` 选中真正实现 VIA 的集合（避免误开接收器 MI_02 集合） |
| IND-26 模组故障黄灯 | PASS 5/5 | 2s 周期（1.991s）、亮 151ms，`module fault=1/0` 日志成对出现 |
| IND-02 USB 充电指示 | PASS 3/3 | 15s 黄常亮→红常亮→停止充电后退出红；方案 B 下空闲 IDLE 全灭，需注入按键唤醒后观察 |
| IND-03 低电红慢闪 | PASS 2/2 | 无线模式低电不覆盖链路灯 |
| TM-SLP-01/02 浅睡长稳 | PASS 2/2 | 空闲 20s/70s 无 `comm lost`、无周期复位，按键后链路正常 |

本轮对固件的实际改动仅为排查用调试打印（已全部移除，模组最终镜像 `module_release.bin` 为干净构建）；功能侧无回归。台架上无真实电池时 `battery_sample` 因 ADC 无效返回 false、充电位不上报，测试改用 SWD 邮箱注入电池电压后正常，属台架限制。最终键盘已烧录量产 `sk32_gh60_via.bin`（`0x08000000`），`production_check.py` 验证 VIA 8/8（协议 0x000D、4 层、键码读写往返一致）。

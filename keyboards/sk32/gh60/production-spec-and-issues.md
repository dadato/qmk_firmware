# SK32 GH60 三模键盘 — 量产规格 & 全代码核查问题清单

> **2026-12-28 修复状态**：除 P0-3（2.4G 桥配对/加密）与 P0-4（BOOT/OTA 重构）按需求保留外，
> 本文其余问题已修复并随三仓库提交。主要行为变更：芯片确认为 128KB Flash/10KB SRAM；
> 默认 `SK32_BOOT=iap`（11KB Boot @0x08002C00/115KB），同时支持 `dfu16` 与 `noboot`；
> STANDBY 不再断链（仅灭灯），30min 才深睡；USB 在位屏蔽包括配对在内的全部无线键；
> 三路统一身份 3A27:FFC0（USB/BLE/2.4G）；FN+N 仅清当前槽/Dongle，长按清全部；RGB 布局收敛 61 灯；
> 日志默认关闭（`GH60_LOG_ENABLE=yes` 开启）。最新规格以 `readme.md` 与代码为准。
>
> 核查日期：2026-12-27
> 核查范围：`keyboards/sk32/gh60/` + QMK 平台 glue + `lib/qmk_wireless/bridge_fw_client/` + `wireless-firmware/bridge_fw/`（模组 APP、接收器 APP、BOOT 接口）
> 核查方式：静态全代码审阅（未上电、未烧录）。文中「规格」以**当前代码实际行为**为准；与文档冲突之处在问题清单中单列。
>
> 代码基线（均存在未提交改动，见 P0-8）：
> - `qmk_firmware`：分支 `feat/sk32-wireless`，HEAD `ea1cd96fc6`（工作区有 M/?? 改动）
> - `lib/qmk_wireless`：HEAD `c031213`（6 个文件未提交）
> - `wireless-firmware`：分支 `V2`，HEAD `fb80e29`（4 个文件未提交 + 4 个未跟踪文件）

---

# 第一部分：完整规格

## 1. 系统组成

| 角色 | 芯片 | 代码位置 | 说明 |
|---|---|---|---|
| 主控/键盘 | SK32F077（Cortex-M0，实测/文档对容量描述不一致） | `keyboards/sk32/gh60/` | 61 键 60% ANSI、KBCU 硬件扫描 + RGB、USB HID、电量采样、状态灯、与模组 UART 通讯 |
| 无线模组 | FR2012A | `wireless-firmware/bridge_fw`（APP，module 角色） | BLE HOGP 三通道 + 2.4G 私有 GATT 桥 0xFFF0，受 SK32 通过 UART 控制 |
| 2.4G 接收器 | FR2012A | 同上（dongle 角色） | USB 复合 HID 设备 + 2.4G 中心端，默认 VID/PID `0x3A27:0xFFC0` |
| 无线客户端库 | 纯 C | `lib/qmk_wireless/bridge_fw_client/` | 主控侧 UART V2（线上 version 0x03）客户端；分层：proto/transport/core/module/app |

## 2. 硬件规格与引脚

### 2.1 按键与灯矩阵
- QMK 逻辑矩阵 5 行 × 15 列（61 个有效键位）；KBCU 物理扫描 17 列，其中 COL6/COL8（PA13/PA14）为 SWD 占用、不接矩阵与灯珠。
- 矩阵列：KBCU COL0..5、COL7、COL9..16 → QMK 列 0..14（`kbcu_matrix.c:38-40`）。
- 键行：KEY0..KEY4 = PD3 / PB8 / PB9 / PD4 / PF1（AF9/AF9/AF9/AF9/AF8）。
- 灯行阳极 ROW0..4 的 R/G/B = PA4/PA5/PA6、PA7/PC4/PC5、PB0/PB1/PB2、PB10/PB11/PB12、PB13/PB14/PB15（AF7）。
- KBCU 时序：17 列、CCR=0x04、ARR=0xFF、PSC=9（约 35µs/列，帧约 0.6ms）、死区 0、无消隐；KEY 行内部上拉，KBCU 启动后强制写一次 PUPDR。
- 驱动能力（GPIOx_DCR）：所有 COL 与 LED 行非 R 线 = 7，ROWn_R = 0。
- RGB 帧：DMA1 CH4 循环写入 `KBCU->DMAR`，85 个 32 位字，`index = col*5 + row`，字格式 `R | G<<8 | B<<16 | mask<<24`；实测 DMA 超前一个 burst，写入下标 `((COL+16)%17)*5+row`；全 0 = 熄灭。
- 实际灯珠 61 颗；`keyboard.json` 声明 75 个逻辑灯位（5×15，含 14 个空位），flags 全为 4。

### 2.2 其它引脚

| 功能 | 引脚 | 方向/说明 |
|---|---|---|
| USB D+/D- | PA12 / PA11 | USB Full-Speed，VID/PID `0x3A27:0xFFC0`（与 BLE/2.4G 统一），bcdDevice 0.0.1 |
| 模组 UART | PA0=TX / PA1=RX（USART1 AF10，921600 8N1） | 接模组 PD6=RX / PD7=TX（经 1kΩ 串联） |
| 日志 UART | PD5（USART2_TX AF11，921600 8N1，仅 TX，H2 测试点） | 常驻开启，`[ms] ...` 文本 |
| 模组供电使能 RF_EN | PC2 | 高 = 给模组供电（经 Q3/Q2/U3 得 +3.3V）；低 = 硬断电 |
| 5V 升压使能 DC_EN | PF0 | 高 = MT3608 输出 +5V；**+5V 同时供 SK32 VDD/VDDA，运行/STOP 期间不可拉低** |
| 充电检测 CHRG | PB6 | 上拉输入；低 = 充电中 |
| 电池 ADC | PC0 | 12bit ADC，R25=1MΩ / R27=510kΩ（1510/510），VREFINT 校准 `0x1FFFF7BA`（VDDA=5V 基准） |
| VBUS 检测 USB_CHECK | PC1 | 高 = VBUS 在位；仅浮空输入，禁止输出；外部分压自带下拉 |
| 状态灯 LED1 | PC13=R / PC14=G / PC15=B | 共阴，高电平点亮 |
| Caps 灯 LED2 | PB5 | 低电平点亮，开漏释放 |
| 调试口 | PA13/PA14 SWD，H1 含 NRST | SWD 直接调试/烧录 |
| 模组调试/下载 | H3/H7/H9/H10 等 | 模组 RSTN 与 SK32 NRST 不共网；SK32 未连模组 RSTN |

### 2.3 电源
- Type-C → TP30E11S3L → VBUS；TP4056 单节锂电充电（CHRG 送 PB6）；USB/电池经 Q1/D3 切到 V_POWER；MT3608 升压为 +5V；ME6206 得 +3.3V 供模组和 SK32 VDDIO。
- 注意：`+3.3V` 同时供给 SK32 VDDIO；拉低 RF_EN 会断掉 SK32 的 IO 电源域（见 P1-22）。

## 3. 固件镜像、启动与 EEPROM

- `BOOTLOADER = sk32duino`；`bootloader_jump()` 向 `0x200001F0` 写魔数 `0x4B32D7A1` 后 `NVIC_SystemReset()`。Cortex-M0 无 VTOR，bootloader 需把 App 向量表拷到 SRAM `0x20000000..0x200001FF` 并重映射；App RAM 从 `0x20000200` 起（10KB SRAM，应用可用 9728B）。
- 仓库内实际存在的布局：
  - `platforms/chibios/boards/common/ld/SK32F077x8.ld`：64KB 器件，11KB IAP bootloader（0x08000000..0x08002BFF，含 0x08002A00 状态页），App 起始 `0x08002C00`、51KB，尾部 2KB `0x0800F800..0x0800FFFF` 给 vendor EEPROM。
  - `platforms/chibios/boards/common/ld/SK32F077xB.ld`：128KB 器件，16KB sk32duino bootloader，App 起始 `0x08004000`、110KB。
  - `keyboards/sk32/gh60/ld/SK32F077xB_noboot.ld`：无 bootloader 调试直烧，App 起始 `0x08000000`、126KB，尾部 2KB `0x0801F800..0x0801FFFF` 给 EEPROM。
  - **当前 `rules.mk:10` 固定选择 `SK32F077xB_noboot`**（见 P0-1）。
- `EEPROM_DRIVER = vendor`（内部 Flash 模拟，末 2KB 页，按芯片 `F_SIZE` 定位）；`eeconfig_update_kb()` 存键盘偏好（magic `0x4760` + mode + profile），user EEPROM 存 Mac 模式开关（magic `0x474D0000` + bit0）。
- 首次上电/恢复出厂默认：`mode=BLE(1), profile=1, mac=0`。
- 默认键位 Esc = BOOTMAGIC_LITE（0,0），上电按住进 bootloader；`FN+Backspace` 的 `QK_BOOT` 组合已取消。
- Bootmagic/QK_BOOT/DFU 必须与 bootloader 实际布局匹配；IAP USB 标识文档写 `2E3C:AF01`，历史 sk32duino DFU 为 `1EAF:0003`。

## 4. 工作模式与优先级

- 逻辑模式：`USB`（0）、`BLE`（1）、`2.4G`（2）；BLE 槽位 1..3（对应模块 channel 0..2）。
- **USB 优先**：`USBD1.state == USB_ACTIVE` 或 `USB_SUSPENDED` 且判定有主机时，视为 USB 在位；模组被硬断电（`module_power(false)`），主机驱动切回有线 USB；USB 在位期间键盘层屏蔽 `WB_KC_BLE..WB_PROFILE_3` 全部无线键码以及 `GH60_FACTORY_RESET`。
- USB 判定细节（`gh60.c:122-155`）：
  - ACTIVE 时若 PC1(VBUS) 丢失 ≥50ms → `s_usb_host_lost=true`，视为无主机；
  - 只有在 `USB_DEVICE_STATE_CONFIGURED` 重新枚举完成后才清除 host_lost；
  - `USB_SUSPENDED` 且未 host_lost 时仍算 USB 在位（主机睡眠）；
  - 挂起循环中用 `suspend_exit_condition()`（`gh60.c:251-273`）连续 3 轮（约 50ms）读 PC1 低，判定拔线，退出挂起并回落无线。
- 上电/唤醒后无线模式取 EEPROM 偏好（默认 BLE 槽 1）；`wb_kbd_restore()` 设置 `last_wireless_mode` 与 `saved_profile`。
- 模式切换键（无线模式且 USB 不在位时可用；键码集合已精简为 6 个 `WB_*`，其余实现随未使用键码一并删除）：
  - `WB_KC_BLE / WB_KC_2G4`：直接切换（USB 在无线模式下选择会把主机驱动切到有线，需再切回；键位需长按 3s 触发）；
  - `WB_PROFILE_1..3`：选 BLE 槽并自动切 BLE（存在 P0-2 缺陷；键位需长按 3s 触发）；
  - `WB_PAIR`：按当前/最近无线模式发起配对（需长按 3s 触发，USB 在位被屏蔽，见 P1-1）；重新配对直接覆盖旧绑定；
  - `GH60_FACTORY_RESET`（`QK_KB_7`，键盘侧）：长按 3s 先逐槽下发 `CLEAR_BONDING(arg=0/1/2)` 清 BLE 三槽，**不动 Dongle 绑定**，再清主控 EEPROM（`eeconfig_init()` + `dynamic_keymap_reset()`）；每步间隔 300ms 并等模组就绪，整体 8s 超时后退化为只清 EEPROM；
  - `GH60_MAC_TOGGLE`（`QK_KB_6`，键盘侧，原 `QK_USER_0`）：无线模式切换 Mac/Win 键位，单击生效。
- 转换顺序（模组端）：`SET_MODE` 导致模组保存配置并**异步复位**（模式变化时）；`SET_CHANNEL` 切换 BLE 槽并重启广播/重连环；`CLEAR_BONDING` 清全部绑定并复位。

## 5. 键位规格（VIA 键位表，默认键位表差异见问题清单）

- 4 层：`_BASE`(0)、`_FN`(1)、`_VIA2`(2)、`_VIA3`(3，2/3 层全 `_______` 占位)。FN = 底行 `MO(_FN)`，位于右 Ctrl 左侧。
- FN 层功能表（以 `keymaps/via/keymap.c` 为准）：

| 按键 | 功能 | 按键 | 功能 |
|---|---|---|---|
| FN+Z / X / C 长按 3s | BLE 槽 1 / 2 / 3（应自动切 BLE） | FN+P 长按 3s | 配对 `WB_PAIR` |
| FN+R 长按 3s | 切 2.4G | FN+' 长按 3s | `WB_KC_BLE`（最近槽） |
| FN+W / A / S / D | 上 / 左 / 下 / 右（对齐 `gh60/revc`） | FN+Esc 长按 3s | 恢复出厂设置（清 BLE 三槽绑定 + 清 EEPROM，保留 2.4G） |
| FN+N | Mac/Win 布局开关（写 user EEPROM） | FN+Y/U/I/O | 上一曲 / 播放暂停 / 下一曲 / 静音 |
| FN+V / B | Ins / Del | FN+F / G | PgUp / PgDn |
| FN+J | PrintScreen | FN+K / ; | Home / End |
| FN+M / , | 上一 / 下一灯效 | FN+1..0/-/= | F1..F12 |
| FN+[ / ] | RGB 亮度减 / 加 | FN+\ | RGB 开关 |

- 默认键位与 via 键位的 FN 层一致；NKRO 常开（无 `NK_TOGG`）；`FN+Backspace` 的 `QK_BOOT` 组合已删除，进 Bootloader 只能按住 Esc 上电（Bootmagic）。

## 6. 状态指示规格

- LED1（共阴 RGB）由 `status_led_update()` 每轮 housekeeping 刷新；按优先级取唯一状态：

| 优先级 | 条件 | 显示 |
|---|---|---|
| 1 | `sleeping` 或 USB suspend 或 电源状态 != ACTIVE（IDLE/STANDBY/SLEEP） | 全灭 |
| 2 | 无线模式下模组通讯故障（`wb_comm_lost`） | 黄（红+绿）2s 周期闪一次，亮 150ms |
| 3 | BLE 配对中（`wl==BLE_PAIRING` 或 mode BLE 且 STATUS intent==2） | 蓝快闪 4Hz |
| 4 | BLE 已连接 | 蓝常亮 15s 后灭 |
| 5 | BLE 未连接 | 蓝慢闪 1Hz |
| 6 | 2.4G 配对中 | 绿快闪 4Hz |
| 7 | 2.4G 已连接 | 绿常亮 15s 后灭 |
| 8 | 2.4G 未连接 | 绿慢闪 1Hz |
| 9 | USB 模式 | 黄（红+绿）常亮 15s 后灭 |
| 10 | `batt_low` 或 `batt_crit`（USB 黄灯窗口结束后） | 红慢闪 1Hz |
| 11 | 充电中（USB 黄灯窗口结束后且无低电） | 红常亮，持续 |

- 闪烁持续到状态改变；「常亮 15s 后灭」按状态进入时刻计时；充电中红灯常亮持续。
- 低电与充电都排在链路/模式之后：USB 模式先显示黄灯 15s（按进入 USB 模式时刻计时），
  窗口结束后按「低电 > 充电」显示；无线模式（含仅充电不枚举）下链路/配对灯优先，
  低电与充电均不覆盖链路显示。
- 模组故障提示（优先级 2）按「方案 B」实现：不改变低功耗策略，IDLE/STANDBY/深睡仍全灭，
  故障只在 ACTIVE 期间可见；恢复后立即清除，30s 自动断电重启模组的既有恢复逻辑保持不变。
- Caps 灯 LED2：PB5 低亮，由 `led_update_kb` 依据 `host_keyboard_led_state().caps_lock` 控制；睡眠/USB suspend 时强制熄灭。
- LVGL/OLED：无（GH60 无屏幕）。

## 7. 电量管理与低电保护

- 采样：每 1000ms 一次（由无线库 `wb_task()` 驱动，USB 模式模组断电时也会采样）；`battery_sample()`：
  - 充电判定 `*charging = !PB6`；`charging || VBUS` 清除锁定与计数；
  - PC0 原始值 + VREFINT 参考值（通道 17），用 `0x1FFFF7BA` 出厂校准换算 VDDA，再按 1510/510 求电池 mV；
  - 合法性：VDDA 2.0–5.5V、电池 2.5–4.5V，异常返回失败保持旧值；
  - EMA 滤波 `filtered = (3*old + new)/4`；
  - 百分比分段线性曲线（3300..4200mV，每 50–100mV 一档，≥4200=100%，≤3300=0%）。
- 低电判定（客户端）：`batt_low = pct <= 20 && !crit`，`batt_crit = pct <= 5`。
- 严重低电锁定（主控侧）：
  - 无充电且 VBUS 不在位时，滤波电压连续 3 次采样 `< 3350mV` → `battery_locked=true`；
  - 锁定后 `process_record_kb()` 丢弃所有按键，housekeeping 调 `wb_kbd_sleep_now()` 立即深睡（模组断电 + SK32 STOP）；
  - 充电或 VBUS 在位立即解锁；锁定状态下滤波电压连续 3 次 `>= 3550mV` 也解锁并唤醒。
  - （实际实现存在采样频率/去抖缺陷，见 P1-5。）
- 电量上报：
  - 主控每 1s 通过 `SET_BATTERY_STATUS(0x3A)` 发 `[percent, charging]`；
  - 模组 BLE 模式按 `SET_BLE_BATTERY_REPORT`（默认开）发 BAS 通知；Dongle 模式走 STATUS/无线；
  - 模组默认电池源为**外部输入**（不启用模组 ADC 自采样）。

## 8. 功耗状态机与休眠唤醒

应用层（`wb_kbd.c`）四态 + 主控 STOP：

| 状态 | 进入条件（默认配置） | 动作 |
|---|---|---|
| ACTIVE | 复位/有输入/USB/唤醒 | 正常收发 |
| IDLE | 无输入 ≥ 60s | 仅状态灯全灭（`status_led_update` 判 power != ACTIVE）；不断链 |
| STANDBY | 无输入 ≥ 300s | 发 `SET_OFFLINE(1)`：模块释放按键、断 BLE/2.4G 链路、停广播，保持模组供电与 UART；状态灯灭 |
| SLEEP | 无输入 ≥ 1800s 或 `wb_kbd_sleep_now()` | `module_power(false)` 断模组电 + `wb_uart_stop()`（PA0/PA1 置模拟高阻）+ `mcu_sleep()` → `kbcu_suspend_enter()` + 主控 STOP 循环 |

- 唤醒防抖 `wake_guard_ms = 2000ms`。
- 空闲计时：若矩阵任一行非 0（按住键）返回 0；否则 QMK `last_input_activity_elapsed()`。
- STANDBY→ACTIVE：任何按键经 `wb_kbd_process_record()` → `note_activity()` → 重新 `SET_OFFLINE(0)`（模块重新广播/回连）；状态灯恢复。
- SLEEP 唤醒（`gh60.c:644-668` 与 `wb_kbd_wake()`）：
  - 唤醒源：KEY 行 EXTI 边沿/电平（KB 引脚：EXTI line 1/3/4/8/9，EMR+IMR 事件唤醒）、TIM6 每 10ms 的 STOP 自恢复 tick（LSI 40kHz，PSC=9/ARR=39）、USB 控制器 EXTI18（resume）。
  - 主控侧：`sleep_leave()` → `kbcu_suspend_leave()` 重建 KBCU/DMA → `module_start()` 上电冷启动（100ms 等待）→ `SET_MODE/SET_CHANNEL/GET_STATUS` 重新同步 → 有效后进入 ACTIVE。
  - 深睡中 `wb_kbd_task()` 不调用 `wb_task()`，只做 `sleep_poll()`（USB/充电唤醒检查）；充电检测周期受 SysTick 在 STOP 中停走影响（见 P1-4）。
- 电池锁定：即强制 SLEEP，且按键被屏蔽，仅充电/VBUS 或电压恢复解锁。
- USB suspend（主机睡眠，VBUS 在位）：
  - QMK `protocol_pre_task()` 进入挂起循环；每轮 `suspend_power_down_kb()` 首次进入时 `gh60_usb_suspend(true)` + `kbcu_suspend_enter()`，之后每轮读键/进 STOP；有键则 `usb_lld_wakeup_host()`（每次按下只上报一次，保持 40 轮清醒等待主机应答）；
  - VBUS 连续 3 轮丢失 → 退出挂起循环，回落无线；USB 重新枚举后恢复 USB 优先；
  - 挂起期间模组处于断电状态（USB 模式）。
- 帧/报告在切换时的释放：`wb_session_power_off()` 与 `release_wireless_host()` 会尽力发送各类 HID 零报告。

## 9. 主控 ↔ 模组 UART 协议（实际使用集）

- 物理层：USART1，PA0/PA1 AF10，921600 8N1，无流控；对端模组 PD6/PD7；字节间隔 >20ms 复位 RX 解码。
- 帧格式：`D3 91 | VER(03) | TYPE | SEQ | LEN(0..64) | PAYLOAD | CRC32 LE`（CRC 覆盖 VER..PAYLOAD，反射多项式 `0xEDB88320`，初值/末异或 `0xFFFFFFFF`）。最大 74 字节。
- 类型：`0x20 STATUS`、`0x21 HID_INPUT`、`0x22 COMMAND`、`0x23 ACK`、`0x24 EVENT`、`0x25 HID_OUTPUT(LED)`、`0x26 GPIO_STATE`、`0x27 RAW`、`0x28/29/2A/2B/2C` 等。
- 权限/校验：`COMMAND` 载荷 = `[cmd, param_len, params...]`，`payload_len = 2 + param_len`；HID_INPUT 载荷 = `[report_id, flags=0, len, data[len]]`，长度必须精确匹配 `8/31/4/2/1`；RAW 固定 32B 无前缀。
- 主控发送的命令（`wb_kbd.c` / `wb_session.c` 实际会产生）：
  - `SET_MODE 0x31`（线上 mode：0=BLE，1=2.4G，2=USB）
  - `SET_CHANNEL 0x32`（param = 槽号-1，0..2）
  - `CLEAR_BONDING 0x35`、`RESET 0x37`、`GET_STATUS 0x38`
  - `OFFLINE 0x39`（1=离线，0=恢复）、`BATTERY 0x3A`（percent, charging）
  - `SET_BLE_NAME 0x3B`、`SET_BLE_BATTERY_REPORT 0x4B`
  - `SET_BLE_MANUFACTURER 0x4D`、`SET_BLE_PRODUCT_NAME 0x4E`
  - `SET_USB_NAME 0x44`、`SET_USB_IDS 0x45`、`SET_USB_MANUFACTURER 0x4F`（**客户端当前未下发**，见 P0-6）
  - `PAIR 0x34`；`DEEP_SLEEP 0x51` 仅无 `module_power` 钩子路径才会用（GH60 配置了硬件电源钩子，不走该命令）。
  - 未使用：`RECONNECT 0x33`、`GET_BATTERY_VOLTAGE 0x43`、`GET_BUILD_TIME 0x4A`、`SET_BLE_IDS 0x49`、`FACTORY_RESET 0x4C`、`GET_VERSION 0x52`、RF/GPIO/PIN 配置类。
- 主控发送的 HID 报告（`wb_host.c` → `wb_session.c`）：
  - 逻辑 ID/RID：1 键盘 8B（mods, reserved, 6 keys）、2 NKRO 31B（mods + 30B 位图，bit n=usage n）、3 鼠标 4B（buttons, X, Y, wheel）、4 Consumer 2B（usage LE）、5 System 1B、6 RAW 32B。
- 入站处理：
  - `STATUS 0x20` 固定 8B：`mode, channel, link_state(3=connected), led_mask, battery_percent, battery_state, link_intent, profile_tag`；
  - `ACK 0x23` 3B：`ack_type, ack_seq, status`（0=OK、4=UNKNOWN_TYPE、5=TIMEOUT、6=BUSY、7=LINK_UNAVAILABLE 等）；
  - `HID_OUTPUT 0x25` 1B → `led_mask`；`RAW 0x27` 32B → `raw_hid_receive()`；
  - `EVENT 0x24` / `GPIO_STATE 0x26` 被客户端忽略；`STATUS` 周期约 200ms（`protocol.md`）。
- 传输可靠性（客户端实现）：
  - 发送队列深度 8（其中最多 2 个长帧占尾部槽），队首停等 ACK；ACK 超时 120ms 重发同 seq；BUSY/TIMEOUT 继续重试；永久拒绝保留队首并置 `wb_tx_error`/`wb_tx_blocked`，直到收到 STATUS 或 2s 探测 GET_STATUS 解除；
  - UART 失联判定：1s 无任何合法帧（仅 `s_wireless_path && !s_offline`）→ `wb_comm_lost`，队列空时重启本地串口；3s 时若配置 nreset_line 则硬复位（GH60 未接，禁用）；
  - 本地串口恢复：TX 活跃超过 1s 调 `wb_uart_restart()`；取消发送后 25ms 静默保护窗；
  - 身份同步：收到首次 STATUS 后按 `4B → 45 → 44 → 4F → 4D → 4E → 3B` 顺序逐条发送（50ms 级间隔由 ACK 驱动），5s 超时；GH60 配置中 USB 三项为空、BLE 三项为 `SK32 / GH60 Trimode / GH60-<UID后6位>`。
  - 上电/冷启动：`wb_kbd_task()` 首次调用才 `wb_init()`；`module_start` 上电、100ms 后 `wb_session_power_on()` 发 `SET_MODE + SET_CHANNEL + GET_STATUS`；ACK/STATUS 后才 `mode_commit()` 切换主机驱动并结束 startup。

## 10. 模组端行为规格（FR2012A module APP）

- BLE：
  - 广播：默认 20ms（32×0.625ms）可连接无定向广播；有绑定时先发低占空比定向广播，设计上 1.5s 后回落无定向（实际存在回退计时被重置的缺陷 P1-12）。
  - 名称：`ble_name 基串 + "-BT<1..3>"`，默认基串 `KB-G9750`，广播数据和 GATT Device Name 同源；GATT 广播数据含完整本地名、HID UUID、厂商数据。
  - 身份：GATT DIS PnP 默认 `3A27/FFC0`，默认厂商 `SK32`、型号 `GH60 Trimode`；可被主控 `4D/4E/3B/49` 覆盖并持久化（0x7A000/0x7B000）。
  - 配对：Legacy Just Works（`ble_secure_conn=false`、`mitm=false`、NoInputNoOutput、Wait-for-Request），应用层对 `BOND_START`/`MASTER_AUTH_REQ` 无条件接受（`platform_gap.c:210-225`），`KDIST_NONE`（不分发 IRK/CSRK）；绑定 4+3 槽位管理 + 自维护 3 条 peer 记录；`CONNECTED` 即保存 peer（早于加密）。
  - 连接参数：连接后 3s 请求 7.5ms 间隔 / latency 0 / 3s 超时；MTU 请求 247；不请求 2M PHY；参数被拒（PARAM_REJECTED）无处理。
  - HID：1 个标准 HOGP 服务（RID1 键盘 8B、RID2 鼠标 4B、RID3 Consumer 2B、RID4 System 1B、RID6 NKRO 31B？实际映射见 `link_controller.c:1561-1572`）+ 第二个 0x1812 vendor RAW 服务（32B）；Report Map 约 199 字节；支持 Protocol Mode 特征但写 0（Boot）被忽略，不产生 Boot 报告；HID Control Point 忽略；LED 由 Output Report RID1 或 Boot Keyboard OUT 1 字节更新 `g_sys.led_status`，经 `0x25 HID_OUTPUT` 上报主控（`legacy_compat.c`）。
  - 电量：BAS 服务；`4B` 开关（默认开）；电量来自主控 `3A`（外部源）或自采样（默认不启用）。
- 2.4G（Dongle 模式）：
  - 模块角色 peripheral：广播带 16-bit Service UUID `0xFFF0` 的无定向广播（20ms），接收器 central 扫描并连接；连接后通过私有 GATT 服务 `0xFFF0/FFF1/FFF2` 双向传输 V2 帧（同 0x27/0x21/0x22/0x23/0x25 帧格式，32B/帧切分/RAW 队列）。
  - **当前实现没有配对/加密**（见 P0-3）：接收器连接任意携带 0xFFF0 的广播者；模块侧 `bridge_rf24pair.c` 旧配对算法未启用（仅 init）。
  - 每个连接事件重写 4KB Dongle 绑定扇区（磨损/阻塞，P1-21）。
- 模式与离线：
  - `SET_MODE`：mode 变化时释放报告、清空 RAW、保存配置并**软复位**；同模式无待复位时直接返回 OK。
  - `SET_CHANNEL`：释放报告、断链、切换 channel、不回连直接重启广播（不再复位）。
  - `SET_OFFLINE(1)`：释放报告（若此时 CONNECTED 才断链）、停广播、`is_offline=true`、`link_state=OFFLINE`、`is_link_encrypted=false`；`0`：清离线、intent=RECONNECT、重启广播。
  - `SET_OFFLINE(1)` 与 `SLEEP(0x36)` 均不会真正进入 MCU 低功耗；只有 `DEEP_SLEEP(0x51)` 会：关 WDT、开 PMU UART RX 唤醒、最多等 1s 协议栈允许后进入深睡；被 UART 字节提前唤醒或超时则 `deep_sleep_restore_runtime()` 返回。
  - 深睡被唤醒后（确实进入过深睡）会发 `EVENT_WAKEUP` + STATUS，然后**整机软复位**（因 SDK flash 通道失效），由主控重同步。
- 模组 Flash/NV 布局（关键）：`0x5D000` GPIO 表、`0x5F000` 电池配置、`0x7000` 启动资格页（`0x10007000`，ENTER_BOOT 会擦）、`0x77000` 本地绑定信息、`0x78000` HID CCC 缓存、`0x79000` BLE peer 表、`0x7A000` BLE VID/PID、`0x7B000` BLE DIS 身份、`0x7C000` 缓存 USB 身份（默认 `3A27/FFC0`、`SK32`、`GH60 Trimode`，auto_sync=1）、`0x7D000` SDK bond、`0x7E000` 远端服务缓存、接收器：`0x7000` boot 资格页、4KB NV 扇区。
- RF 测试：`46/47/48` 独占射频（仅 BLE 频点 CW，mode=1），退出后软复位。
- GPIO 表：`3C/3D/3E/40`，默认无额外 GPIO，禁止占用 PC6/PC7(SWD)、UART RX/TX、PC2/PD5 充电采样、自采样开启时禁止 PD0（实际 ADC 用 PD1，见 P1-20）。
- 版本/编译时间：`4A` → `2A` 8B；`52` → `2C` 可变版本串 + rev。
- Bootloader 进入（模组）：命令 `08 ENTER_BOOT` 或 UART 探测帧 `5A A7`；确认 ACK 发完（最长兜底 200ms）后擦 `0x10007000` 资格页并复位进 BOOT。

## 11. 接收器端规格（FR2012A dongle APP）

- USB 复合设备（默认 VID/PID `0x3A27:0xFFC0`，产品名 `GH60 Trimode`，厂商 `SK32`，序列号为芯片 UID 生成的 12 位十六进制，bcdDevice 与 `BRIDGE_FW_VERSION_BCD` 同源）：
  - EP1 IN：鼠标 4B 无 RID，boot 协议 3B；
  - EP2 IN（RID 复用）：RID8=17B 键盘 NKRO 位图（usage 4..123）、RID1=2B System、RID2=3B Consumer；EP2 OUT 1B LED；
  - EP3 IN/OUT：VIA RAW HID（usage 0xFF60/0xFF61，32B 无 RID）；
  - EP4 IN/OUT：厂商配置通道（usage page 0xFF01 / usage 1，64B），承载 UART V2 帧（`52 GET_VERSION`、`44/45/4F` 写 USB 身份并触发重枚举）；
  - `SET_PROTOCOL(Boot)` 时 EP2 发无 RID 8B 6KRO；`SET_IDLE` 未实现（STALL），`GET_REPORT` 无响应，`SET_REPORT` 不校验接口/wValue（P1-18）。
- 无线桥：作为 central 持续扫描 0xFFF0，匹配后连接（MTU/连接参数 7.5ms/latency 0/4s/2M PHY），注册 service、订阅 CCC 后 ready；上行业务帧通知、下行写请求 8 槽队列；断链后重新扫描（存在 ready 失败永久卡死 P1-16、写错误阻塞 P1-17）。
- USB 配置转发：无线模块把 `44/45/4F` 转发到接收器，结果通过 `EVENT(05) USB_CONFIG_RESULT` 回主控；接收器落盘并重枚举；默认模块缓存 `FFC1` 与接收器默认 `FFC0` 冲突（P0-6）。
- 电源/挂起：支持 USB suspend 检测与远程唤醒（但状态初始值与门控有缺陷 P1-18）；断链时把按键释放报告排队，挂起时发送会唤醒主机（需修）。
- BOOT：EP4 OUT 收到 `5A A0` 或边界字节 `0xA0` → 回 `5A A0 FF 00` → 擦 `0x10007000` 资格页 → 复位进外部 BOOT；APP 侧无 OTA 状态机调用（`usb_hid_ota.c` 未被调用）且 `port_fw_*` 返回 UNSUPPORTED。
- 无 A/B 分区、无回滚；中断升级将停留在 BOOT，需要 `sk_-boot_-tool` 专有上位机恢复。

## 12. VIA / RAW HID 规格

- `keymaps/via`：`VIA_ENABLE=yes` → `DYNAMIC_KEYMAP_ENABLE`、`RAW_ENABLE`、`BOOTMAGIC`；4 层；定义文件为键盘目录下的 `via.json`（不随 QMK 上游分发，需外部分发），包含 61 键 KLE 布局、Lighting 菜单（`All Off` + 50 个 RGB Matrix 灯效，索引与 `config.h` 的启用顺序一致）与 8 项 `customKeycodes`：`QK_KB_0..5` = `BLE`/`2.4G`/`Pair`/`BT1..3`（`WB_KC_BLE`/`WB_KC_2G4`/`WB_PAIR`/`WB_PROFILE_1..3`），`QK_KB_6` = `MacWin`（`GH60_MAC_TOGGLE`），`QK_KB_7` = `Factory`（`GH60_FACTORY_RESET`）；未使用的模式循环/切 USB/解绑当前槽/复位模组/主机槽切换键码已从固件删除。有线 USB、BLE 模块 DIS 与 2.4G 接收器三路统一为 `0x3A27:0xFFC0`，共用同一份 VIA 键盘定义。灯效增删会改变 EEPROM 中已保存的 Effect 编号，需在 VIA 中重新选择。
- RAW 通路：
  - 有线：QMK 标准 `raw_hid_receive()`（USB RAW HID）。
  - 无线：客户端 `wb_host_raw_receive()` 临时切换 host 驱动后调 `raw_hid_receive()`；模块用 `0x27 RAW`(32B) ↔ Dongle EP3 ↔ PC。
  - BLE：模块提供第二个 HID 服务（32B report），受 HID CCC 订阅与 MTU ≥35 约束。

## 13. 调试与日志

- H2（PD5）921600 8N1 输出：`[ms] ...`，包含上电横幅、无线功能键、mode/profile/link/battery/充电/模组失联与重启/休眠唤醒/USB 插拔挂起恢复等关键节点；普通字符键不记录。
- `gh60_log.c` 使用自写精简 `printf`，非阻塞分块写（16B/2ms 超时），队列满丢弃；`gh60_log_flush()` 最长 4ms 用于进 STOP/挂起前。
- SWD：PA13/PA14；STOP 期间写 `DBGMCU->CR |= DBG_STOP` 保持调试时钟，但 STOP 内 PLL 停，调试器可能需按键/重插唤醒。

## 14. 产线烧录与量产验证门禁（必须实机完成）

- 镜像与身份：统一 bootloader 类型/起始地址/大小（先解决 P0-1）；SK32 App、FR2012A module APP、dongle APP 三套固件版本配套；三模身份（USB/BLE/Dongle）与 VIA 定义一致。
- 必测项（当前文档已列，代码核查后建议补充）：
  1. 三种模式与三 BLE 槽切换/配对/重配/清绑定/长按清全部/断电重启恢复。
  2. USB 插拔、主机 S3 睡眠/唤醒、仅充电线、USB 未枚举、VBUS 抖动、USB 模式下按配对键。
  3. 无线 5min/30min 空闲→STANDBY/SLEEP、首键唤醒与首键上报、充电/插 USB 唤醒、低电锁定与恢复。
  4. 电量采样精度/温度/充电曲线/临界阈值与锁定。
  5. 2.4G 同频干扰、多键盘同场配对、不同接收器交叉、BLE 多主机切换稳定性。
  6. BLE BIOS/UEFI（Boot Protocol）、macOS/iOS 兼容性、Windows 多通道绑定、Android。
  7. USB suspend/STOP 电流、无线 ACTIVE/IDLE/STANDBY/SLEEP 电流、电池续航。
  8. 升级：QK_BOOT/DFU/IAP、模组 ENTER_BOOT、接收器 BOOT 触发、断电中途恢复。
  9. VIA 有线/2.4G/BLE 三通路读写与动态键位保存。
  10. 按键、RGB、Caps/状态灯优先级、10 万次宏按键/长稳测试、IO 反灌（RF_EN 断电）。

---

# 第二部分：问题清单

> 级别定义：**P0** = 量产前必须解决（功能不可用/安全/变砖/不可复现）；**P1** = 高严重度（明显影响体验/可靠性/功耗/兼容性，量产前需修复或有明确规避）；**P2** = 中；**P3** = 低/清理项。
> 路径约定：未注明仓库的 `.c/.h` 均为 `keyboards/sk32/gh60/`；`lib/` 指 `lib/qmk_wireless/bridge_fw_client/`；`wf/` 指 `wireless-firmware/bridge_fw/`。

## P0（阻塞量产）

| # | 位置 | 问题与影响 |
|---|---|---|
| P0-1 | `rules.mk:7-14`、`readme.md:336-360`、`platforms/chibios/bootloaders/sk32duino.c:20-23`、`platforms/chibios/boards/common/ld/SK32F077xB.ld:1-25`、`ld/SK32F077xB_noboot.ld` | **固件布局自相矛盾，默认产物不支持 bootloader 升级**。`rules.mk` 固定 `MCU_LDSCRIPT = SK32F077xB_noboot`（0x08000000，126KB），而 readme 称量产 `make sk32/gh60:default` 应链接 0x08002C00/51KB；`sk32duino.c` 也按 11KB bootloader→0x08002C00；可用的 0x08002C00 脚本是 `SK32F077x8.ld`（64KB 器件），`SK32F077xB.ld` 却是 16KB/0x08004000。后果：默认镜像烧到 0x08000000 会覆盖 bootloader；按 readme 通过 IAP 写 0x08002C00 则因镜像按 0x08000000 链接无法启动；`QK_BOOT/Bootmagic` 在没有 bootloader 的板子上静默重启回 App。另外器件容量文档在 64KB(x8)/128KB(xB)/RxQ6 之间不一致，EEPROM 尾页地址会随 F_SIZE 改变（0x0800F800 vs 0x0801F800），noboot 链接上限可能越过 64KB 器件的 EEPROM 页。 |
| P0-2 | `gh60.c:632-634`、`lib/src/app/wb_kbd.c:981-996`、`lib/src/core/wb_session.c:389-403`、`:797-818`、`:232-267`、`:371-373`、`:498-502`、`:741` | **2.4G 模式下按 `FN+Z/X/C` 会让会话永久卡死**：`process_record_kb` 先 `wb_kbd_mode_set(BLE)`（入队 SET_MODE、置 `s_mode_pending=true`），紧接着 `wb_kbd_profile_set()` → `wb_profile_request()` → `tx_clear_old_path()` 把队列里的 SET_MODE 按 `WB_TX_DROP` 丢掉，但不清 `s_mode_pending`。当前模式为 2.4G 时，周期 STATUS 的 mode 永远不等于 `s_pending_mode(BLE)`，于是 `wb_tx_idle()/wb_kbd_ready()` 永久为 false，`wb_mode_request(BLE)` 被早退挡住（`FN+'` 也失效），`dispatch_events` 停跑、偏好不落盘。只能按 `FN+R`（再发一次 2.4G）、插拔 USB 或断电恢复。BLE 模式下表面能因 STATUS 同模式兜底恢复，但仍会无谓释放按键/清空待发报告。 |
| P0-3 | `wf/port/fr2012a/bridge_ble_fr2012a.c:441-455`、`:293-318`、`wf/port/fr2012a/platform/module/platform_dongle.c:84-102`、`:113-166`、`wf/port/fr2012a/platform/module/simple_gatt_service.c`、全仓库搜索无 `gap_security_req/gap_security_pairing_req` | **2.4G 桥链路无配对、无加密、无对端校验**：Dongle 扫描到任意带 `0xFFF0` 的广播就停止扫描并连接；模块侧同样是明文 GATT 特征，保存的 `peer_addr` 从未用于过滤；旧 `bridge_rf24pair.c` 认证算法未接入且本身设计弱（密钥由公开量异或得出）。后果：同场两台键盘/接收器会串连，任意 BLE 设备可伪装 0xFFF0 向接收器注入 HID/RAW，键盘输入可被被动嗅探。对量产键盘是安全与串台阻塞项。 |
| P0-4 | `wf/port/fr2012a/bridge_usb_fr2012a.c:1198-1210`、`:1226-1241`、`:1358-1373`；`wf/port/fr2012a/bridge_fr2012a_sdk.c:594-612`；`wf/app/module/app_main.c`（`5A A7`/ENTER_BOOT 路径）；`wf/port/fr2012a/bridge_port_fr2012a.c:536-577` | **升级/BOOT 流程脆弱且有变砖风险**：Dongle EP4 OUT 的单个边界字节 `0xA0`（或 `5A A0`）即触发擦除资格页+复位进 BOOT，无鉴权/无前置握手，误发或恶意 HID 写就可能把用户踢进 BOOT；ACK 尚未入队也照常 50ms 后复位；APP 侧无 OTA 状态机（`usb_hid_ota.c` 只 include 未调用，`bridge_ota.c` 未用），单区无 A/B 无回滚；中断升级会停留在 BOOT，需专用工具（且其默认身份与自定义 VID/PID 存在冲突风险）。模组侧 `ENTER_BOOT` 同样擦 `0x10007000` 后复位。 |
| P0-5 | `wf/app/module/app_main.c:55`、`:866-879`、`wf/port/fr2012a/platform/module/proj_main.c:309-352`；`lib/src/app/wb_kbd.c:581-589`、`:668-706`；`wf/core/module/domain/link_controller.c:544-558`、`:1230-1245`、`:1660-1668` | **功耗策略与「首键可用性」双缺陷**：(a) 模组 `s_stack_sleep_disabled = true` 且从未清 false，BLE 协议栈/CPU 正常运行时不进入低功耗，只有 `DEEP_SLEEP` 命令路径才尝试睡；GH60 配置了硬件断电钩子，只在第 30 分钟才断电，5–30 分钟 STANDBY 期间模组保持供电且全速空转，续航大幅缩短。(b) 应用层 5 分钟 STANDBY 会 `SET_OFFLINE(1)`，模块主动断开 BLE/2.4G 并停广播**保持 25 分钟**；首键唤醒只会 `SET_OFFLINE(0)` 重启广播并把 HID 报告挂在模块待发队列，主机（尤其 Windows BLE）不一定立刻回连，表现为「离开 5 分钟后首键不响应/延迟数秒」。 |
| P0-6 | `gh60.c:477-496`、`:524-544`；`lib/src/app/wb_kbd.c:455-515`；`wf/core/module/include/bond_store.h:75-78`、`:72-78`；`wf/core/module/domain/link_controller.c:1777-1792`、`:2106-2125`；`wf/port/fr2012a/board/dongle/bridge_board.h:80-81`；`wf/port/fr2012a/bridge_usb_fr2012a.c:757-765`、`:781-792` | **三模 USB 身份未对齐且会触发接收器重枚举**：GH60 的 `wireless_config.identity` 只填 BLE 字段，`usb_vid/usb_pid/usb_manufacturer/usb_product` 全为 0 → 客户端永远不会发 `SET_USB_IDS/NAME/MANUFACTURER`。模组缓存默认却是 `3A27/FFC1`、`SK32 Wireless`、`3Thihk` 且 `usb_auto_sync=true`，首次 2.4G 连接后会自动把 `FFC1` 同步给接收器；接收器默认/回退身份是 `FFC0`，于是首次连接会写 NV 并重枚举（USB 断开约 200ms，VIA 定义按 FFC0 会瞬时不匹配），随后每次开机 RAM 又回落到 FFC0 但 NV 存 FFC1，形成长期不一致。 |
| P0-7 | `lib/src/app/wb_kbd.c:807-818`、`:838-840`、`:1405-1441`；`lib/src/core/wb_session.c:344-355`、`:424-451`、`:550-576`；`lib/src/core/wb_host.c:119-166`、`:264-276`；`gh60.c:695-707` | **模组无响应/永久拒绝时键盘进入无恢复死状态**：(a) 冷启动若模组不 ACK/不回 STATUS（固件缺失、波特率错、未烧录），`s_wireless_path` 始终 false，`link_check()` 在 `:551` 直接清 `wb_comm_lost` 返回，`gh60.c` 的 30s 重启逻辑永远不触发；`wb_host` 处于 startup 永久吞报告；`FN+/` 命令排在未 ACK 队首后无法生效。只能靠插 USB 或断电。(b) 任一帧被永久拒绝（例如某类 HID report ID 不被固件实现）时，队首被保留、`wb_tx_error` 阻塞 `tx_flush`，周期 STATUS 只会反复解除错误再重试同一帧，后续所有按键/控制帧全部堵死，无丢帧前进/超时重试上限。 |
| P0-8 | 仓库状态 | **产线构建不可复现**：`qmk_firmware` 工作区有 13 个 M/?? 改动（含 `gh60.c`、`rules.mk`、平台 suspend 改动、新文件 `gh60_log.c/h`）；`lib/qmk_wireless` 有 6 个未提交文件；`wireless-firmware` 有 4 个未提交文件、4 个未跟踪文件；`lib/chibios` 状态异常。readme 自己也写明「必须连同主仓库一起保存」。量产前必须提交并打 tag、清理构建输入。 |

## P1（高严重度）

| # | 位置 | 问题与影响 |
|---|---|---|
| P1-1 | `gh60.c:619-625`；`lib/src/app/wb_kbd.c:1035-1063`；`lib/src/core/wb_session.c:649-663`、`:344-355`；`lib/src/app/wb_kbd.c:1405-1414` | `WB_PAIR` 被包含在 USB 在位屏蔽范围内，与 README「USB 在位时配对仍可用」直接冲突；而且一旦放开，`wb_kbd_pair()` 会 `module_start()`→`wb_host_begin_startup()` 把 host 驱动切到无线，`wb_session_power_on` 记录 `s_hw_last=USB` 后 `mode_commit` 仍置 `s_wireless_path=true`，导致 USB 仍枚举却从无线出字，违背 USB 优先。需要先明确 USB 在位配对的语义（推荐只配对不切主机驱动，或明确禁用并改文档）。 |
| P1-2 | `lib/src/app/wb_kbd.c:1071-1085`；`lib/src/core/wb_session.h:76`；`wf/core/module/domain/link_controller.c:1194-1214`；`readme.md:303-304,329` | `WB_UNPAIR` 与 `WB_UNPAIR_ALL` 完全等价，都是 `CLEAR_BONDING`，模块清全部 BLE 绑定 + Dongle 绑定并复位。**已规避**：这两个键码连同模式循环/切 USB/复位模组/主机槽切换一并从 `wb_keycodes.h` 删除；恢复出厂（`GH60_FACTORY_RESET`）改为逐槽下发 `CLEAR_BONDING(arg=0/1/2)` 只清 BLE 三槽，Dongle 绑定保留。模块侧仍没有“一次只清 BLE”的参数，逐槽方案（3 次请求相隔 300ms）需实机验证模块在单槽清除后是否仍响应。 |
| P1-3 | `lib/src/app/wb_kbd.c:1405-1414`、`:668-706`；`gh60.c:644-711` | **USB 拔出时未刷新活动时间**：若插着 USB 放置超过 5/30 分钟再拔线，边沿处理启动模组后，同一次 `power_task()` 立刻按旧 idle 判定进入 STANDBY（发 OFFLINE 且因启动中队列拒绝而丢失）甚至直接 `enter_sleep()` 断电进入 SLEEP。表现为拔线后不能立刻用无线，超过 30 分钟时直接休眠。 |
| P1-4 | `gh60.c:644-668`；`lib/chibios-contrib/os/hal/ports/SK32/SK32F0xx/hal_low_power_lld.c:36-53,102-108,170-225`；`lib/src/app/wb_kbd.c:716-734` | **深睡唤醒与保持路径不足**：(a) 主控 STOP 实际是「每轮 STOP 被 TIM6 10ms 唤醒→重建 PLL/时钟→跑完整 QMK 主循环→再 STOP」，活跃占空比高，且 SysTick 在 STOP 中停走，`sleep_poll` 的 1s 充电采样在 STOP 循环里会被拉长到数十秒，充电唤醒/指示延迟；未配置 PC1 VBUS 边沿唤醒，深睡中插 USB/充电是否可靠唤醒需实测。(b) `sk32_lowpower_stop_restore()` 每次重建时钟但不补偿 ChibiOS 时间，深睡期间时间冻结，会放大所有基于 `timer_read32` 的超时偏差。(c) 无「唤醒后首键延迟/重连」优化，见 P0-5。 |
| P1-5 | `gh60.c:275-326`、`:328-394`、`:604-607`、`:648-668`；`lib/src/core/wb_session.c:772-779` | **低电锁定实现缺陷**：(a) `sleeping && battery_locked` 分支在每次 housekeeping 都调用 `battery_sample()`，而 STOP tick 约 10ms，导致 ADC/VREF 每 10ms 开关一次，功耗不降；`recovery_samples>=3` 在约 30–50ms 就满足解锁，短暂电压尖峰即可解除保护。(b) 正常采样 1s 一次时 3 次去抖需 3s，与睡眠态行为不一致。(c) `status_led_update` 只用 `state->batt_low`（`wb_batt_low()` 排除了 crit），电量 ≤5% 进入 crit 后红灯慢闪反而消失，改为显示模式灯。(d) 锁定时直接 `module_off()+STOP`，未做主机侧按键释放，且锁定前若按住键有卡键风险。 |
| P1-6 | `lib/src/core/wb_session.c:697-703`、`:344-355`；`lib/src/app/wb_kbd.c:1405-1414` | **每次模式切换都重复发一次 SET_MODE**：`mode_commit()` 不更新 `s_hw_last`，下一个 `wb_task()` 看到 `hw != s_hw_last` 再次调用 `wb_mode_request()`，再做一遍 `tx_clear_old_path()` + 5 个零 HID 释放 + 第二次 SET_MODE，清空待发 HID/RAW 并短暂把 `s_link` 置 0。与 P0-2 叠加会放大状态机问题。 |
| P1-7 | `lib/src/app/wb_kbd.c:581-589`、`:1394-1441`；`lib/src/core/wb_session.c:292-302`、`:782-789` | STANDBY 的 `enter_standby()` 只在 IDLE→STANDBY 那一拍尝试一次，队列满/模块启动窗口拒绝后不会重试；同时应用层直接调 `wb_request(OFFLINE)`，从不更新会话层 `s_offline`，导致 `wb_wl()`（应显示 SLEEP 状态）与 RAW 接收门控等不同步，`wb_host_awake()`/`wb_sleep_countdown()` 语义失真。 |
| P1-8 | `lib/src/app/wb_kbd.c:525-570`、`:797-818`、`:1428-1441`；`gh60.c:411-437` | 身份同步遇到一次 `wb_tx_error/wb_tx_blocked` 就置 `sync_done=true` 永久放弃，直到模组断电重启，期间 BLE 名称/DIS 保持模组默认（`KB-G9750`/`NUTWANG`/`LD7_OLED`）；`READY` 事件与 `ready_emitted` 在 `module_off/start` 后不复位，重启/拔插 USB 后偏好同步与 2s EEPROM 保存计时不会刷新。 |
| P1-9 | `wf/port/fr2012a/platform/module/hid_service.c:116-120`、`:199-217`、`:311-312`、`:816-838`；`wf/core/module/domain/link_controller.c:1439-1451`、`:1652-1682`、`:1677-1679`；`wf/port/fr2012a/platform/module/batt_service.c:149-152,172-185` | **BLE HID 订阅与队列阻塞**：(a) `hid_ccc_cache` 是全局一份，不按主机区分；切换 3 个 BLE 通道时后连接主机的 CCC 掩码会覆盖缓存，恢复连接时可能把 A 主机的订阅状态写成 B 的。(b) `pending_flush` 只重试队首：若某类报告当前 CCC 未订阅/MTU 不足（NKRO 需 MTU≥34，RAW 需≥35），`send_report_now()` 一直失败，后续键盘/鼠标报告全部队头阻塞，而主控已收到「已受理」ACK。(c) `release_all_reports()` 在 `pending_count>0` 时不发释放，拥塞时无法保证不卡键。(d) 电池 CCC 断链后清零且不恢复，`ble_notify_battery()` 仍返回成功，电量更新可能被静默丢弃。 |
| P1-10 | `wf/port/fr2012a/platform/module/hid_service.c:744-788`、`:54-59`、`:154-175`；`wf/port/fr2012a/platform/module/platform_ble.c:231-307`、`:586-591`；`wf/core/module/domain/link_controller.c:734-771`、`:816-819` | **BLE 主机兼容性**：(a) Protocol Mode 写 0（Boot Protocol）被忽略且从不发 Boot 报告，但 Boot Keyboard/Mouse 特征仍暴露，BIOS/UEFI 选择 Boot 模式将无键盘输入；(b) 加密后 3s 请求 7.5ms/0 延迟，违反 Apple 15ms 下限且 `PARAM_REJECTED` 直接忽略不重试，macOS 可能长期停留高延迟；(c) 模块请求 MTU 247 但若主机协商 <200，199B Report Map 读取需 Read Blob（注释自认失败风险）；两个 0x1812 HID 服务且无 Service Changed，Apple 只读第一个 HID 可能导致 VIA vendor 集合不可见；(d) 无 2M PHY 请求；(e) 以上 mac 实机未验证（README 已承认）。 |
| P1-11 | `wf/port/fr2012a/platform/module/platform_gap.c:210-225`；`wf/port/fr2012a/platform/module/platform_ble.c:364-367`、`:380-447`；`wf/core/module/domain/link_controller.c:686-706`、`:748-757` | **BLE 配对策略风险**：Just Works 自动接受任意配对请求；广播始终可连接、无配对窗口/超时，`is_pairing` 被忽略；`CONNECTED` 即保存 peer（加密前），邻近主机/攻击者可抢先连接并覆盖 peer 表；重配对推进地址代数但旧地址绑定不回收，多次重配可能占满本地/SDK 绑定槽导致后续加密失败。 |
| P1-12 | `wf/core/module/domain/link_controller.c:468-486`、`:668-684`、`:2184-2201`；`wf/port/fr2012a/platform/module/platform_ble.c:404-421` | 定向广播回退逻辑被 `ADV_END` 破坏：`start_advertising()` 每次定向启动都把 `adv_undirect_at_ms` 设为 now+1500ms；低占空比定向广播 1.28s 结束触发 `ADV_END` → 重启定向并刷新计时 → supervisor 永远到不了 1.5s 回退。绑定主机地址变化或不在扫描时，键盘会无限定向广播而不可发现，需手动 PAIR/RECONNECT。 |
| P1-13 | `wf/core/module/infra/uart_link.c:169-176`、`:274-277`、`:337-340` | UART 去重只记录最后一条被接受的帧，且任何 HID/RAW 帧都会覆盖该记录。命令 ACK 丢失后若夹入 HID 报告，主控重发的同 seq 命令会再次执行（PAIR/CLEAR_BONDING/ENTER_BOOT/USB 配置/RF 测试等非幂等）；反之完全相同的合法新帧可能被误判为重复只回 ACK 不执行。 |
| P1-14 | `wf/port/fr2012a/platform/module/proj_main.c:287-297`、`:309-352`；`wf/app/module/app_main.c:952-1003` | 模组 `DEEP_SLEEP` 被提前 UART 字节打断或 1s 超时返回时，`deep_sleep_restore_runtime()` 不会重新初始化/使能 WDT（`platform_deep_sleep_enter` 开头才关狗），之后运行在无看门狗状态；真正入睡后唤醒强制整机复位且 BLE 重连，存在 1–2s 输入空窗。 |
| P1-15 | `wf/app/module/app_main.c:922`、`:947`、`:962-1003`；`wf/core/module/domain/link_controller.c:2225-2313` | 复位/工厂复位/RF 测试退出/深睡等路径要求 `!uart_link_is_busy()` 且无超时，异常 TX 或主机持续刷帧时可能长期不执行；模组也没有 UART 主机静默超时，SK32 死机/断线后模组会永久保持当前模式/链路与全速运行，电池耗尽。 |
| P1-16 | `wf/port/fr2012a/bridge_ble_fr2012a.c:907-921`、`:126-129`、`:386-389`、`:521-526` | 接收器连接后置步骤（CCC 订阅、service 注册、MTU ≥47）任一步失败都不会超时重试或断开重扫，`s_conidx` 保持已连接但 `fr_ready()` 永远 false，接收器「连上但无输入」，只能 USB 重新枚举/断电恢复。 |
| P1-17 | `wf/port/fr2012a/bridge_ble_fr2012a.c:390-399`；`wf/port/fr2012a/platform/module/simple_gatt_service.c:133-146` | 接收器 GATT 写请求失败（如模块 RAW 队列满返回 `ATT_ERR_INSUFF_RESOURCE`）时只清 `s_write_busy`，不推进队首也不计重试上限，下一次 poll 永久重发同一帧，8 槽写队列被堵死，后续 LED/RAW/隧道帧全部阻塞直到断链。 |
| P1-18 | `wf/port/fr2012a/bridge_usb_fr2012a.c:142-158`、`:678-696`、`:395-413`、`:1464-1472`；`wf/port/fr2012a/usb/usb_hid_user.c:522-540`、`:890-937`、`:860-880`、`:1021-1030`；`wf/port/fr2012a/bridge_port_fr2012a.c:109-135` | **接收器 USB 规范/鲁棒性问题**：(a) `USB_Device_Status` 复位后仍带 `D1_REMOTE_WAKEUP`，`usb_reset_handler` 不清除，GET_STATUS 报告错误且可能在本机未使能远程唤醒时发 resume；(b) SUSPEND 后不降低无线活动（dongle 编译掉 deep sleep，`system_sleep_disable()`），挂起功耗可能超标；挂起时断链排队释放报告会反过来唤醒主机；(c) `SET_IDLE/GET_IDLE` 对 Boot 键盘 STALL，`GET_REPORT` 不响应，`SET_REPORT` 不校验接口/长度并安装全局 EP0 handler，可能吞掉后续 SETUP；(d) 所有接收器共用固定序列号 `"2022-1230-B135"`；(e) NV 每次整扇区擦写非原子，写中掉电丢配置；(f) `usb_reset_handler` 不清 response/tunnel/VIA/cmd解析等软件队列；(g) `usb_queue_push` 无 64B 长度上限（当前调用 ≤18B，潜在越界）。 |
| P1-19 | `wf/port/fr2012a/usb/usb_hid_user.c:143-158`；`wf/port/fr2012a/bridge_usb_fr2012a.c:857-892` | 接收器 USB NKRO 位图只暴露 usage 4..123（15B/120 位），而 QMK NKRO 报告和 BLE HID 均覆盖到 0xEF；6KRO→NKRO 转换同样过滤到 0x7B。`KC_COPY/PASTE/FIND/CUT/LOCKING_*` 等 usage ≥0x7C 经 2.4G 接收器时被静默丢弃。 |
| P1-20 | `wf/app/module/app_main.c:342-349`；`wf/core/module/domain/power_manager.c:162-186`、`:223-241`、`:327-351`；`wf/port/fr2012a/platform/module/hal_context.c:331-356`；`wf/app/module/app_main.c:596-599` | 模组电池自采样：文档与保护逻辑按 PD0，但 ADC 实际初始化 PD1/AF8/CH7，导致自采样读数错误或 PD0 保护失效；从持久化 `source=1` 回落到 RAM 外部源时不回写 Flash，`SET_BATTERY_SOURCE(0)` 又因同值早退无法纠正，重启后行为跳变；自采样每 200ms 触发 `BATTERY_UPDATED` → BLE 可能 5Hz 通知或持续占无线信用。GH60 默认外部源，影响限自定义/网页工具启用自采样或未来默认值变更。 |
| P1-21 | `wf/port/fr2012a/platform/module/platform_dongle.c:280-286`；`wf/core/module/domain/link_controller.c:723-726`；`wf/core/module/infra/bond_store.c:250-277` | 模块每次与 Dongle `CONNECTED` 都无条件擦写 4KB 绑定扇区（无同值跳过），量产高频连接带来 Flash 磨损，并在链路活跃时产生阻塞擦写。 |
| P1-22 | `keyboards/sk32/gh60/hardware.md:30-32,171-176`；`gh60.c:199-206`、`:503-504` | **硬件/软件交互需实测或改板**：`module_power(false)` 拉低 RF_EN 会同时切断 `+3.3V`，而 `+3.3V` 包含 SK32 的 VDDIO；此时 SK32 由 +5V 供电仍在运行（USB 模式/深睡循环），USB D+/D-、VBUS 检测、SWD、GPIO 等 VDDIO 域引脚可能通过 ESD 二极管向断电域反灌或处于不确定电平。文档已承认未实测；量产前必须验证或改为只断模组电源（隔离 VDDIO）。同时 `DC_EN` 的 +5V 给 MCU VDD，STOP 中不关闭。 |
| P1-23 | `lib/src/core/wb_host.c:34-38`、`:84-139`、`:154-166`；`lib/src/app/wb_kbd.c:1415-1421`；`lib/src/core/wb_session.c:649-663` | 唤醒/启动窗口按键可靠性：`module_start` 有 100ms 上电等待 + SET_MODE/SET_PROFILE/GET_STATUS 握手，期间 `s_startup=true` 所有报告只进 4 项 FIFO + 状态合并 fallback；快速连击的按下/抬起会被覆盖成最终态，可能丢键（无丢键计数）。 |
| P1-24 | `keymaps/via/keymap.c:53-57`；`keymaps/default/keymap.c:40-46`；`readme.md:294-333`；`keymaps/via/rules.mk`；`keyboard.json` | VIA 键位表与默认键位、README 三者不一致：`WB_KC_BLE` 在默认键位 FN+T、via 键位 FN+'、README 同时写「FN+T=BLE」「FN+T 已置空」「FN+'=BLE」；默认键位 FN+' 是 `'` 而不是 BLE。仓库内无 `via.json`/keyboard definition，VIA 构建无法自包含交付。**（键位部分已修复：`FN+T` 删除、default/via/README 统一为 `FN+'` = `WB_KC_BLE`；`via.json` 已补齐：61 键 KLE 布局 + 50 灯效 Lighting 菜单 + 8 项 customKeycodes）** |
| P1-25 | `tmk_core/protocol/chibios/chibios.c:22-24,186-190`；`rules.mk`；`gh60.c:122-155` | `WB_WIRELESS_ENABLE` 在平台 `chibios.c` 中有三处条件编译（无线模式跳过 USB 挂起循环、枚举等待有限重试），但 GH60 的 `rules.mk` 从未定义该宏，相关保护全部是死代码。当前路径下 `gh60_usb_present()` 在 `USB_SUSPENDED` 返回 true 使键盘优先进入 USB，暂不直接触发挂死，但平台与板级假设脱节，一旦改动 USB/无线优先级容易踩坑。 |

## P2 / P3（中低优先级与清理项）

| # | 位置 | 问题 |
|---|---|---|
| P2-1 | `keyboard.json:11-90`；`kbcu_rgb.c:38-73` | **已修复**：`keyboard.json` 的 `rgb_matrix.layout` 已收敛为 61 个真实装配灯位（与 61 键一一对应），不再包含 14 个空占位灯位，驱动按 17 列 × 5 行帧布局写入，未装配通道不再参与计算。遗留：61 个灯位的 `flags` 仍全为 4（KEYLIGHT），若要用 `Alphas Mods` 等按修饰键着色的灯效，需要给 Shift/Ctrl/Alt/GUI 灯位改为 1（MODIFIER）。 |
| P2-2 | `gh60_log.c`、`mcuconf.h:26-27`、`gh60.c:525` | 调试日志在所有构建中常开（PD5 921600，开机横幅/事件日志），缺少 release 开关；量产不影响功能但增加功耗/EMI 与测试点暴露，建议用宏隔离或静默。 |
| P2-3 | `gh60.c:604-618`、`:77-91`；`keymaps/*/keymap.c:56-63` | `QK_USER_0`（Mac 布局）在 USB 模式也切换并写 user EEPROM，但立即被 `OS_DETECTION` 分支覆盖，用户看到无效果；`process_detected_host_os_user` 与 `gh60_apply_host_os_layout` 两处重复维护同一逻辑。 |
| P2-4 | `lib/src/core/wb_session.c:371-373` | `wb_mode_request()` 在 `s_mode_pending && s_pending_mode==target` 时直接返回，早于 `s_pending_pair` 设置；在模式切换在途时按 `WB_PAIR` 会丢掉配对意图且无事件提示。 |
| P2-5 | `lib/src/app/wb_kbd.c:1071-1099`；`gh60.c:1134-1152` | 深睡中被无线键唤醒时，唤醒流程尚处于 100ms 模组上电窗口（`s_power_off=true`），紧跟的 `wb_request(CLEAR_BOND)` 会被静默丢弃。恢复出厂（`GH60_FACTORY_RESET`）改为在 housekeeping 里串行下发，每步都先判 `wb_kbd_ready()`，因此会自动等到模组就绪；同时有 8s 超时兜底，超时后仍会清主控 EEPROM。 |
| P2-6 | `lib/src/app/wb_kbd.c:906-940`、`:959-972` | 无线且未插线时允许通过 `WB_MODE_NEXT`/`WB_KC_USB` 切到 USB 模式导致“死机”观感。**已消除**：这两个键码已从固件删除，无线模式无法再主动切 USB。 |
| P2-7 | `gh60.c:49-66,536` | BLE 名称取 `0x1FFFF7AC` 低 3 字节，文档/该地址与 STM32F0 UID 基址一致，但未在 SK32 数据手册核对且字节序未说明；不同批次 UID 低位碰撞/可预测性需确认（名称仅用于区分设备，风险低）。 |
| P2-8 | `wf/core/module/domain/link_controller.c:2225-2247`；`wf/core/module/domain/pin_config.c:371-383` | 工厂复位与引脚默认恢复非原子：首个扇区失败即中止但调用方照常复位，可能半擦除；引脚默认先改运行态再写 Flash，写失败不回滚。 |
| P2-9 | `wf/port/fr2012a/bridge_gatt_fr2012a.c:118` | 写 CCC 时未校验 `msg_len==2`，主机写 1 字节会越界读 2 字节（Boot 也注册了该 server 而 dongle 仅做 central）。 |
| P2-10 | `wf/port/fr2012a/bridge_ota.c:57-64` | legacy OTA 的 `off + dlen <= s_written` 为 uint32 运算，超大 `off` 回绕可把非法帧误当重复帧 ACK；当前 FR2012A APP 未启用 legacy OTA，属清理项。 |
| P2-11 | `wf/port/fr2012a/platform/module/platform_dongle.c:152`；`wf/app/module/app_main.c:828-832` | 2.4G 广播名常量不一致（`FR_DONGLE__MOS` vs 扫描响应 `BLE HID MOUSE`）；Dongle 广播重试定时器从未 start（仅靠 ADV_END/轮询兜底）。 |
| P2-12 | `wf/core/module/domain/power_manager.c:327-351`；`wf/app/module/app_main.c:596-599`；`wf/port/fr2012a/platform/module/platform_ble.c:629-636`；`wf/port/fr2012a/platform/module/batt_service.c:149-152` | 电量自采样每周期都发 `BATTERY_UPDATED` 并写 STATUS/通知，违背「只发一次」的设计注释；BLE 电量通知硬编码 conidx 0 且未校验 CCC，返回成功但实际未发。 |
| P2-13 | `gh60.c:328-394`、`:396-403` | `idle_elapsed()` 每轮遍历矩阵行判断按键，防睡眠逻辑简单可用；但 `last_input_activity_elapsed()` 在 USB 模式下不刷新与无线共用（P1-3 根因）。 |
| P2-14 | `keyboards/sk32/gh60/hardware.md:111-112`；`kbcu_matrix.c` | 原理图 KEY0 同时连 PD0/PD3，固件只用 PD3；若实装走 PD0 需改引脚/确认（硬件核对项）。 |
| P2-15 | `lib/src/app/wb_keycodes.c`（整个文件）；`lib/wb.mk:18` | 旧版 `wb_process_record()` 仍编译但 GH60 走 `wb_kbd_process_record()`，代码路径重复。**已对齐**：两份实现都只保留 6 个 `WB_*`（`WB_KC_BLE`/`WB_KC_2G4`/`WB_PAIR`/`WB_PROFILE_1..3`），取值范围与语义一致，剩余差异仅在于 `wb_process_record` 直接走会话层；仍建议合并或删除其一。 |
| P2-16 | `wf/core/module/domain/link_controller.c:2284`、`:816-819` | 连接参数更新只在加密后 3s 触发一次，`PARAM_UPDATED/REJECTED` 均无重试/降级策略，部分主机可能长期保持默认 30–50ms 间隔（触摸延迟/功耗都受影响）。 |
| P2-17 | `wf/port/fr2012a/platform/module/platform_ble.c:283-305`、`dev_info_service.h:64-66` | BLE PnP 默认值与产品名仍是 `LD7_OLED`/`NUTWANG`/`KB-G9750`，依赖主控身份同步覆盖；同步失败或模块单独出货时会暴露旧产品身份（见 P1-8）。 |
| P3-1 | 全仓库日志/注释 | 多处「LD7/KB17/旧 16KB/旧协议/CH582」历史注释与当前 GH60/FR2012A 事实不符，容易误导维护与产线。 |
| P3-2 | `keyboards/sk32/gh60/dev-notes.md`、`readme.md` | 本机编译环境路径（`D:\GitHub\My\...`、`C:\Users\Z00398`）为旧机器，文档需更新后再交付工厂/团队。 |
| P3-3 | `gh60.c:519-522`、`gh60.c:1007-1038` | `eeconfig_init_kb()` 只写 kb/magic，未清模块绑定/模组 NV。**已提供一键入口**：`GH60_FACTORY_RESET`（FN+Esc 长按 3s）先逐槽清 BLE 绑定（保留 Dongle），再 `eeconfig_init()` + `dynamic_keymap_reset()`；Dongle 侧绑定记录按需求保留，未提供清除入口。 |

## 文档 / 规格一致性汇总

| 文档说法 | 代码实际 |
|---|---|
| `make sk32/gh60:default` 是 0x08002C00/51KB 量产镜像；`SK32F077xB_noboot` 仅调试用 | `rules.mk:10` 默认就是 `SK32F077xB_noboot`；`SK32F077xB.ld` 是 0x08004000/16KB boot；`SK32F077x8.ld` 才是 0x08002C00/11KB boot/51KB |
| 主控 SK32F077RxQ6 / hardware.md 写 SK32F077x8 / 注释写 128KB | 三处容量/型号描述不一致，需确认实装 |
| FN+T = `WB_KC_BLE`；「原 FN+T 已置空」；FN+' 进最近 BLE 槽 | 现状（已统一）：`FN+T` 已删除（T 位透明），default 与 via 均为 `FN+'` = `WB_KC_BLE`，README 与本表一致 |
| USB 在位时屏蔽模式切换键，但 `WB_PAIR` 仍可用 | `gh60.c:619` 把 `WB_PAIR` 一并屏蔽，且底层在 USB 在位执行配对会切走主机驱动 |
| FN+N 清除「当前绑定」 | `FN+N` 现为 `GH60_MAC_TOGGLE`（只切 Mac/Win 键位，不清绑定）；清除绑定统一走 `FN+Esc` 长按 = 恢复出厂：逐槽 `CLEAR_BONDING(arg=0/1/2)` 清 BLE 三槽 + 清主控 EEPROM，保留 Dongle 绑定 |
| USB 在位枚举即有线模式；拔线自动回落最近无线模式 | 拔线前 idle ≥5min 会直接进 STANDBY/OFFLINE；≥30min 直接 SLEEP，不会建立无线连接 |
| 低电（未充电）红灯慢闪，优先级列表含低电 | `batt_crit` 后 `batt_low=false`，临界低电无红灯慢闪，显示模式灯 |
| 模组默认 USB PID `0xFFC1`（protocol.md/README）；接收器 `0xFFC0`（board 头文件/初始化回退） | 两边默认不一致且模块 auto_sync 会推送 FFC1，导致重枚举与 NV 差异 |
| 2.4G 配对协议 `PAIR_REQ/PAIR_RESP`（旧文档/`bridge_rf24pair.c`） | FR2012A 上未启用；实际是 FFF0 明文 GATT 直连，无配对无加密 |
| README 声称「模组与接收器仍须烧录匹配的协议固件，通过验证门禁」 | 仓库内无配套 image、无版号绑定、无校验，且三仓库均未提交冻结 |

## 建议修复顺序（先降风险，再补体验）

1. **先冻结工程**：提交三仓库未提交改动、打 tag；确认 SK32 芯片实际容量与产线 bootloader 方案，统一 `rules.mk`/ld/readme/烧录脚本（P0-1、P0-8）。
2. **修 P0-2/P0-7/P1-6**（模式切换/队首阻塞/重复 SET_MODE/启动无恢复）：客户端状态机加超时与丢弃策略，`FN+Z/X/C` 改为只切槽不重复请求模式，恢复路径置可测试用例。
3. **重做 2.4G 配对与链路安全（P0-3）**：至少用 BLE 加密 link + 绑定白名单；否则量产前明确禁用 2.4G 或限定场景。
4. **修功耗与休眠（P0-5/P1-3/P1-4/P1-5）**：模块允许协议栈睡眠；重新定义 STANDBY 策略（不要 5min 就断链或做快速回连重放）；修低电采样/解锁与 STOP 唤醒源/时基。
5. **统一身份与升级链路（P0-6/P0-4/P0-7）**：GH60 下发 USB/BLE 统一身份，模块默认与接收器对齐；BOOT 触发加确认/超时/恢复，评估 A/B 或强制进入 BOOT 保护。
6. **补齐蓝牙兼容性与接收器 USB 合规（P1-9~P1-19）**：CCC 按主机隔离与失败降级、方向广播回退、Boot Protocol/Apple 参数、USB SET_IDLE/GET_REPORT/remote wakeup/serial、NKRO 上限、队列错误恢复。
7. **其余 P1/P2 按表逐项清理**，并同步更新 readme/hardware/dev-notes 与键位表。

---

## 附：本次核查中确认「按设计正常」但容易被误判的点

- SK32 EXTI 处理函数与 NVIC 使能由 `PAL_USE_WAIT || PAL_USE_CALLBACKS` 门控；GH60 两者均 FALSE，因此 `kbcu_suspend_enter()` 设置 `EXTI->IMR/EMR` 不会触发 `_unhandled_exception`（旧 LD7 的砖机根因已在该平台层修复）。
- 模组 `SET_MODE` 目标等于当前模式时直接返回 OK，不重启链路（前提是没有待保存复位）。
- 模组 `SET_CHANNEL` 只切地址/通道并重启广播，不再整机复位；`CLEAR_BONDING` 仍会安排保存并复位。
- 模组 ADC 换算公式 `raw*1200*divider_ratio/10240` 在 divider 为 ×10 编码时正确（默认外部源下不参与 GH60 电量）。
- `wb_session` 的 CRC32 帧编解码、字节级重同步与 20ms 帧间隔超时实现与 `protocol.md` 一致。
- `wb_kbd_wake()` 在硬件断电模式下不会发送 `DEEP_SLEEP` 或 `OFFLINE` 唤醒脉冲，而是重新上电并走 100ms 冷启动 + 全量状态同步（与硬件文档的电源边界一致）。

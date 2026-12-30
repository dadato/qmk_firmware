# SK32 GH60 硬件连接说明

本文记录 SK32F077 GH60 的实际硬件连接：按键矩阵、RGB 灯矩阵、引脚复用、
KBCU 数据帧格式，以及在真机上实测出的几个硬件特性。固件里的映射表都以此为
依据，改硬件或改映射时请同步更新。

主控：SK32F077xB（Cortex-M0，128 KB Flash / 10 KB SRAM），按键扫描与 RGB 驱动全部由内置 **KBCU**
（Keyboard Control Unit）外设完成，无外部 LED 驱动芯片。

## 1. 总体拓扑

```
        COL0..COL16（15 条有效，扫描输出，同时是灯珠阴极）
            │
   ┌────────┴────────┐
   │                 │
 开关矩阵          RGB 灯矩阵
   │                 │
 KEY0..KEY4      ROW0..ROW4 的 R/G/B（KBCU LED PWM 输出，灯珠阳极）
```

一次列扫描同时完成「该列按键采样」和「该列灯珠点亮」，CPU 只读写寄存器。

| 方向 | 网络 | 数量 | 用途 |
| ---- | ---- | ---- | ---- |
| 列 | `COL0..COL16` | 17（有效 15） | KBCU 列扫描输出，兼灯珠**阴极** |
| 行 | `KEY0..KEY4` | 5 | KBCU 行输入，接开关另一端 |
| 行 | `ROW0_R/G/B .. ROW4_R/G/B` | 15 | KBCU LED PWM 输出，接灯珠**阳极** |

灯珠阳极按行并联（同一行所有灯珠的 R 接 `ROWx_R`、G 接 `ROWx_G`、B 接
`ROWx_B`），阴极按列分时拉低，因此每颗灯的颜色由「该列 × 该行」的
32 位字独立决定，不是每行一色。

## 2. 按键矩阵

5 行 × 15 列，共 61 个格位（QMK `matrix_size` = 5 × 15）。

```
row0: Esc  1  2  3  4  5  6  7  8  9  0  -  =   Bspc
row1: Tab  Q  W  E  R  T  Y  U  I  O  P  [  ]   \
row2: Caps A  S  D  F  G  H  J  K  L  ;  '   Enter
row3: Shift Z  X  C  V  B  N  M  ,  .  /      Shift
row4: Ctrl GUI Alt   Space        Alt GUI FN  Ctrl
```

按键状态从 `KSR0..KSR5` 读出，每个寄存器装 4 列 × 8 行，取位方式：

```c
pressed = (KSR[col / 4] >> (((col % 4) * 8) + row)) & 1;
```

KBCU 列号（0..16）与 QMK 矩阵列号（0..14）的对应关系在
[kbcu_matrix.c](kbcu_matrix.c) 的 `kbcu_col_to_matrix[]` 中，`COL6`/`COL8`
为占位（无按键、无灯珠），填 `0xFF`：

| KBCU 列 | COL0 | COL1 | COL2 | COL3 | COL4 | COL5 | COL6 | COL7 | COL8 | COL9 | COL10 | COL11 | COL12 | COL13 | COL14 | COL15 | COL16 |
| ------- | ---- | ---- | ---- | ---- | ---- | ---- | ---- | ---- | ---- | ---- | ----- | ----- | ----- | ----- | ----- | ----- | ----- |
| 矩阵列 | 0 | 1 | 2 | 3 | 4 | 5 | — | 6 | — | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 |

## 3. 引脚分配

KBCU 引脚全部工作在复用功能（AF）模式，AF 号取自数据手册的复用功能表。
SK32 的 `PAL_MODE_ALTERNATE(af)` 可与 `PAL_SK32_OSPEED_*`、
`PAL_SK32_PUPDR_PULLUP` 组合使用。

### 3.1 列（扫描输出 / 灯珠阴极）

| 功能 | 引脚 | AF |
| ---- | ---- | -- |
| COL0 / COL1 / COL2 | PC7 / PC8 / PC9 | 7 |
| COL3 / COL4 / COL5 | PA8 / PA9 / PA10 | 7 |
| COL7 | PD7 | 7 |
| COL9 | PA15 | 7 |
| COL10 / COL11 / COL12 | PC10 / PC11 / PC12 | 7 |
| COL13 | PD2 | 7 |
| COL14 / COL15 | PB3 / PB4 | 7 |
| COL16 | PB7 | 8 |
| COL6 / COL8 | 未引出（PA13/SWDIO、PA14/SWCLK 被调试口占用） | — |

### 3.2 行输入（按键）

| 功能 | 引脚 | AF |
| ---- | ---- | -- |
| KEY0 | PD3 | 9 |
| KEY1 / KEY2 | PB8 / PB9 | 9 |
| KEY3 | PD4 | 9 |
| KEY4 | PF1 | 8 |

`PD3` 复位后是 BOOT0 引脚，需要把选项字节的 `USER bit7 (BOOT_SEL)` 清 0
才能当普通 GPIO 用（量产板的 `FLASH_OBR.BOOT_SEL` 已为 0，无需再改）。

`KEYn` 必须开内部上拉，否则行线浮空会让一个按键读出整排字符。注意 KBCU
使能时会重写引脚配置，所以固件在 `kbcu_lld_start()` 之后又直接写了一次
`PUPDR`（见 `force_pullup()`）。

### 3.3 行输出（灯珠阳极 / LED PWM）

| 行 | R | G | B |
| -- | - | - | - |
| ROW0 | PA4 | PA5 | PA6 |
| ROW1 | PA7 | PC4 | PC5 |
| ROW2 | PB0 | PB1 | PB2 |
| ROW3 | PB10 | PB11 | PB12 |
| ROW4 | PB13 | PB14 | PB15 |

全部 AF7。

## 4. RGB 灯的驱动方式

- 阳极（`ROWx_R/G/B`）由 KBCU 的 LED PWM 输出驱动，占空比来自
  `LEDR0..LEDR4`（一行一个寄存器）。
- 阴极（`COLn`）由列扫描分时拉低，一帧扫完 17 列。
- 每个列周期内，硬件通过 DMA 把「该列的 5 个灯位字」一次性写入
  `LEDR0..LEDR4`，所以同一时刻 5 行可以有 5 种不同颜色。

### 4.1 帧缓冲格式

`kbcu_led_frame[17 * 5]`，按 `buf[列][行]` 排列，共 85 个 32 位字，
每个字对应一颗灯（`列 * 5 + 行`）：

| 位域 | 含义 |
| ---- | ---- |
| bit 7..0 | R 占空比 |
| bit 15..8 | G 占空比 |
| bit 23..16 | B 占空比 |
| bit 30..24 | MASK（亮度屏蔽周期数，`0` 表示不屏蔽 = 最亮） |

### 4.2 DMA 与「超前一个 burst」

DMA 循环模式，事务大小 = 85 字，每个列周期硬件取走一个 burst（5 字，
`DCR.DBL = 行数 - 1`，`DCR.DBA = 0x0B`（LEDR0））。

实测该死区：**DMA 取数比列扫描超前一个 burst**，即 `COLn` 显示的是
`buf[n-1]`，而 `buf[16]` 回绕给 `COL0`。已用四种颜色验证：

| 写入 | 实际点亮 |
| ---- | -------- |
| `buf[6]` | 第 7 列（COL7） |
| `buf[8]` | 第 8 列（COL9） |
| `buf[15]` | 第 15 列（COL16） |
| `buf[16]` | 第 1 列（COL0） |

因此 [kbcu_rgb.c](kbcu_rgb.c) 里写帧时把索引前移一组
`(COL + 17 - 1) % 17`。

### 4.3 全 0 灯位字即熄灭

灯位字 `0x00000000` 表示 R/G/B 占空比全为 0，灯完全熄灭。帧缓冲初始化、
以及 QMK 把某颗灯设为黑色时都直接写全 0。

此前曾把全 0 字误判为“让整列常亮”，实际是 DMA 预取偏移和 COL6/COL8 占位
映射错误导致第 7、8 列取到了错误/未初始化的数据；修好写帧下标后全 0 可正常
全灭。不要再用 `0x00000001`（1/255 红）当熄灭值，否则 RGB 关闭或超时熄灭后
所有灯位都会微亮红灯。

## 5. 驱动能力与上拉

SK32 的 `OSPEEDR` 只决定边沿速度，真正决定灌/拉电流的是 `GPIOx_DCR`
（`DCR[0]` 管 pin0..7，`DCR[1]` 管 pin8..15，每引脚 4 位，取值 0..7）。

本键盘把**所有 COL 引脚**和 **LED 行输出中除 `ROWn_R` 以外的引脚**都设为
最高等级 7，`ROWn_R` 保持默认等级 0。这是为均衡 RGB 色温而有意设置的驱动
分配（红灯正向压降低、所需电流小，绿/蓝需要更强驱动），不是遗漏。设置必须
在 `kbcu_lld_start()` 之后进行，否则会被外设初始化覆盖；挂起期间也不改动
DCR，唤醒后由 `kbcu_drive_config()` 写回同一组等级。

## 6. KBCU 时序参数

| 参数 | 宏 | 取值 |
| ---- | -- | ---- |
| 列数 | `KBCU_COLUMNS_NUM` | 17（含 2 条空列） |
| 列有效窗口（CCR） | `KBCU_COLUMNS_CYCLE_VALUE` | 0x04 |
| 周期（ARR） | `KBCU_COLUMNS_CYCLE_COUNT` | 0xFF |
| 分频（PSC） | `KBCU_CLOCK_DIVISION` | 9（72MHz / 10 = 7.2MHz） |
| 死区 | `KBCU_DEAD_TIME` | 0 |
| 消隐 | `KBCU_FLICKER_LENGTH` | 0 |
| 列屏蔽 | `KBCU_COLUMN_MASK` | 0 |

列周期 ≈ 35µs，整帧 ≈ 0.6ms。CCR 取 4（而不是最大值）是为了缩短列有效
窗口，避免相邻列同时被拉低造成鬼键；列周期过长或过短都会出现「按一个键
读出多个字符」，这组参数是实测可用的组合。

## 7. 低功耗与唤醒

USB 挂起（主机休眠）时固件进入 Cortex-M0 的 STOP：

- 停 KBCU 与 DMA；
- 15 条 COL、15 条 LED 行全部改成推挽输出低；
- 5 条 KEY 改成输入上拉；
- 对 KEY 引脚打开 EXTI 双边沿中断，任一按键按下即退出 STOP，
  随后重新配置 KBCU/DMA 并恢复灯效；
- 唤醒后主动 `usb_lld_wakeup_host()` 通知主机。

详见 [kbcu_suspend.c](kbcu_suspend.c)，总开关是 `config.h` 里的
`SK32_HAL_USE_LOWPOWER`。

### 7.1 VBUS 检测（PC1 / USB_CHECK）

- **PC1 接 `USB_CHECK` 网络**：VBUS 经 RC/分压支路接到 PC1，**高电平 = USB 供电在位**，
  低电平 = 未插线。它只反映 5V 是否存在，不代表枚举成功（充电器/无数据线也是高）。
- 固件把 PC1 配成**高阻浮空输入只读**（`PAL_MODE_INPUT`）：外部分压电路自带下拉，
  未插线时即为低电平，无需内部下拉；禁止推挽/开漏输出，避免向检测支路灌电流。
  R31（0Ω）/R32（0Ω）为分压下端的零欧姆跳线选项。
- 用途：USB 挂起时区分"主机睡眠"（VBUS 高，留在挂起循环、保留遥控唤醒）与
  "已拔线"（VBUS 消失，去抖约 50ms 后退出挂起并回落无线）；`USB_ACTIVE` 下也按
  50ms 去抖检测 VBUS 丢失，丢失后须重新枚举才恢复 USB 优先。电量采样仍走 PC0
  分压，不再操作 PC1。

## 8. 寄存器速查（KBCU 基址 0x40001C00）

| 偏移 | 名称 | 说明 |
| ---- | ---- | ---- |
| 0x00 | CR0 | bit0 EN、bit1 BEN（LED 闪烁使能，必须为 0）、bit2..5 CS = 列数-15、bit10 COP（PWM 极性）、bit24..31 CCR |
| 0x04 | CR1 | bit0..7 ARR、bit8..15 PSC |
| 0x14..0x28 | KSR0..KSR5 | 按键状态 |
| 0x2C..0x48 | LEDR0..LEDR7 | 行 LED 数据（本键盘用 0..4） |
| 0x50 | DCR | bit13..8 DBL（突发长度-1）、bit4..0 DBA（目标寄存器索引，0x0B = LEDR0） |
| 0x54 | DMAR | DMA 写入口，硬件每次取一个 burst |

> 注意：`CR0.BEN`（bit1）是 LED 闪烁使能，不是 DMA 使能。置位后灯会一直
> 闪烁，固件已明确清零；DMA 只需要 `DCR` + `kbcu_lld_led_dma_start()`。

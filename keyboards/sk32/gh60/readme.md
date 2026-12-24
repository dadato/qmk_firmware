# SK32 GH60

60% ANSI 配列（61 键）机械键盘，主控为 SK32F077（3Think Cortex-M0）。
按键扫描与 RGB 灯光矩阵全部由 SK32F077 内置的 **KBCU**（Keyboard Control
Unit）外设完成，不使用任何矩阵 GPIO 轮询或外部 LED 驱动芯片。

- 原理图来源：立创EDA 专业版工程 "SK32F077 GH60 三模机械键盘" V1.1
- 本键盘只实现有线（USB）部分，工程中的无线 / 充电 / 电池管理电路不参与
- 引脚分配、RGB 帧格式等硬件细节见 [hardware.md](hardware.md)

## 硬件解读

### 1. 矩阵拓扑

原理图中 61 颗灯珠（符号标为 `KAILH_WS2182B_3528`，实际物料是普通共阴 RGB
灯珠，按 ROW×COL 矩阵驱动，不是串行 WS2812），与 61 个按键开关共用一套
5 行 × 15 列的扫描网络：

| 方向 | 网络 | 用途 |
| ---- | ---- | ---- |
| 列（COL） | COL0..COL16（其中 2 条未接入） | KBCU 列扫描输出；同时是灯珠的**阴极** |
| 行（KEY） | KEY0..KEY4 | KBCU 行输入，接开关另一端 |
| 行（LED） | ROW0_R/G/B .. ROW4_R/G/B | KBCU 的 LED PWM 输出，接灯珠**阳极** |

也就是说：一次列扫描同时完成"该列按键状态采样"和"该列灯珠点亮"，硬件
天然把按键扫描与 LED 显示同步，CPU 只需读寄存器、写寄存器。

灯珠阳极按行并联（同一行所有灯珠的 R 共接 ROWx_R、G 共接 ROWx_G、B 共接
ROWx_B），阴极按列扫描，每个列周期内 DMA 把该列 5 个灯位字一次写入
`LEDR0..LEDR4`，因此每颗灯可以有独立颜色。

### 2. 按键与矩阵坐标

物理行（自下往上为 KEY0..KEY4，坐标按自顶向下的位置排列）：

```
row0: Esc  1  2  3  4  5  6  7  8  9  0  -  =   Bspc
row1: Tab  Q  W  E  R  T  Y  U  I  O  P  [  ]   \
row2: Caps A  S  D  F  G  H  J  K  L  ;  '   Enter
row3: Shift Z  X  C  V  B  N  M  ,  .  /      Shift
row4: Ctrl GUI Alt   Space        Alt GUI FN  Ctrl
```

61 个格位（物理列 0..14，行 0..4，行 0 在最上方）：

| 行 | 存在的物理列 | 数量 |
| -- | ------------ | ---- |
| 0 | 0,1,2,3,4,5,6,7,8,9,10,11,12,14 | 14 |
| 1 | 0,2,3,4,5,6,7,8,9,10,11,12,13,14 | 14 |
| 2 | 0,2,3,4,5,6,7,8,9,10,11,12,13 | 13 |
| 3 | 1,2,3,4,5,6,7,8,9,10,11,13 | 12 |
| 4 | 0,1,3,6,10,11,13,14 | 8 |

QMK 矩阵坐标（`keyboard.json` 的 `matrix_size` 为 5 行 × 15 列）与上表一致，
例如 Esc = `[0,0]`、Space = `[4,6]`、FN = `[4,13]`。

### 3. 引脚与复用功能

SK32F077 的 KBCU 引脚全部工作在复用功能（AF）模式，AF 号取自
《SK32F077xx Datasheet CN Rev1.01》复用功能表：

| 功能 | 引脚 | AF |
| ---- | ---- | -- |
| COL0 / COL1 / COL2 | PC7 / PC8 / PC9 | 7 |
| COL3 / COL4 / COL5 | PA8 / PA9 / PA10 | 7 |
| COL7 | PD7 | 7 |
| COL9 | PA15 | 7 |
| COL10..COL12 | PC10 / PC11 / PC12 | 7 |
| COL13 | PD2 | 7 |
| COL14 / COL15 | PB3 / PB4 | 7 |
| COL16 | PB7 | 8 |
| KEY0 | PD3 | 9 |
| KEY1 / KEY2 | PB8 / PB9 | 9 |
| KEY3 | PD4 | 9 |
| KEY4 | PF1 | 8 |
| ROW0_R/G/B | PA4 / PA5 / PA6 | 7 |
| ROW1_R/G/B | PA7 / PC4 / PC5 | 7 |
| ROW2_R/G/B | PB0 / PB1 / PB2 | 7 |
| ROW3_R/G/B | PB10 / PB11 / PB12 | 7 |
| ROW4_R/G/B | PB13 / PB14 / PB15 | 7 |

物理列 6（PA13/SWDIO）与物理列 8（PA14/SWCLK）在原理图中被 SWD 调试口占用，
未接入矩阵，所以 17 条 KBCU 列里只有 15 条有效，
`kbcu_matrix.c` 的 `kbcu_col_to_matrix[]` 对这两列填 `0xFF`。

### 4. KBCU 配置

| 参数 | 取值 | 说明 |
| ---- | ---- | ---- |
| `columns_num` | 17 | 扫描 0..16（含两条空列），CR0.CS = 2 |
| `columns_cycle_count`（ARR） | 0xFF | 8 位占空比满量程 |
| `columns_cycle_value`（CCR） | 0x04 | 列有效窗口，过宽会造成鬼键 |
| `clock_division`（PSC） | 9 | 72MHz / 10 = 7.2MHz 计数时钟 |
| `dead_time` | 0 | 列间死区 |
| `key_effective_level` / `columns_effective_level` | LOW | 开关接法为低有效 |
| `flicker_length` | 0 | 不做消隐 |

列周期 ≈ 35µs，整帧 ≈ 0.6ms（约 1.7kHz），远高于 QMK 的扫描与灯效刷新需求。
参数取值的实测依据见 [hardware.md](hardware.md) 第 6 节。

### 5. 软件结构

| 文件 | 作用 |
| ---- | ---- |
| `kbcu_matrix.c` | AF 引脚配置、KBCU 启动、`matrix_scan_custom()` 读 KSR 拼装矩阵、帧边界提交 LED 帧 |
| `kbcu_rgb.c` | `RGB_MATRIX_DRIVER = custom` 驱动实现（缓存每颗灯颜色，flush 时写入 `kbcu_led_frame`） |
| `kbcu_suspend.c` | USB 挂起进入 STOP、按键/总线唤醒与恢复 |
| `hardware.md` | 硬件连接说明（引脚、帧格式、实测特性） |
| `config.h` | KBCU 时序参数、RGB 默认值与灯效开关 |
| `keyboard.json` | 矩阵尺寸、61 键布局、75 个 LED 位置（5 × 15 全网格） |

LEDR 寄存器通过 DMA 以内存→外设方式循环写入，一次 burst = 5 行 × 4 字节，
DMA 启动后持续运行，固件只改 RAM 里的帧缓冲。写入时需要注意两点：DMA 比
列扫描超前一个 burst（`COLn` 取 `buf[n-1]`），以及全 0 的灯位字会让整列常亮，
具体见 [hardware.md](hardware.md) 第 4 节。

## 键位

图层 0 为标准 60% ANSI；按住 `FN`（右 Shift 左侧的 MO(1)）进入图层 1：

| 按键 | 图层 1 功能 |
| ---- | ----------- |
| Backspace | 启动（`QK_BOOT`，进入 sk32duino Bootloader） |
| `[` | 明亮▼（`RM_VALD`） |
| `]` | 明亮▲（`RM_VALU`） |
| `\` | 切换BL（`RM_TOGG`，RGB 灯光开关） |

其余按键透明。

## 编译

```
make sk32/gh60:default
```

进入 Bootloader：按住 Esc 上电（Bootmagic），或在图层 1 按 Backspace。

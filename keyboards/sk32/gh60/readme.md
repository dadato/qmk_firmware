# SK32 GH60 三模机械键盘

60% ANSI 配列（61 键），主控为 SK32F077xB（3Think Cortex-M0，**128 KB Flash / 10 KB SRAM**），无线芯片为
FR2012A。硬件面向 **USB 有线、蓝牙、2.4G 接收器三种连接模式**；按键扫描与
普通 RGB 背光由 SK32F077 内置的 **KBCU**（Keyboard Control Unit）外设完成，
不使用 WS2812 串行灯珠或外部 LED 矩阵驱动芯片。

- 硬件依据：立创 EDA 专业版工程 `ProDoc_SK32F077 GH60 三模机械键盘__V1.1_2026-12-25.epro2`。
- 本说明依据归档内的原理图、内嵌器件符号与网络连接整理；工程中的库名不等于实际装配型号。
- 当前 GH60 目标接入 `lib/qmk_wireless` 的 `bridge_fw_client`，使用 **wb_kbd V2**
  协议协调 USB、BLE 三槽及 2.4G 模式，并包含电量、状态灯、低功耗与无人值守恢复策略。
- **代码接入不等于量产验收**：本说明未进行实机验证或烧录，不声称三模、功耗或量产测试
  已成功；无线模块与接收器仍须烧录匹配的协议固件，并通过文末验证门禁。
- 引脚分配、RGB 帧格式等硬件细节另见 [hardware.md](hardware.md)。
- 调试方法、踩坑记录与版本管理约定见 [dev-notes.md](dev-notes.md)。
- 无人值守自动化测试（测试固件 + SWD 邮箱 + H2 日志 + HID 断言）见
  [selftest-plan.md](selftest-plan.md)，测试固件说明见下文「自动化测试固件」。
- 量产规格与历史核查问题清单见 [production-spec-and-issues.md](production-spec-and-issues.md)。

## 硬件连接解读

### 1. 总体分工与供电

| 器件/网络 | 连接与作用 |
| --------- | ---------- |
| U4：SK32F077xB | 128 KB Flash / 10 KB SRAM；扫描 61 键、驱动普通 RGB 背光、连接 USB，并通过串口与无线芯片通信 |
| U6：FR2012A（QFN32） | 无线侧处理器，外接 24MHz 晶体 X1、RF 匹配网络及 RF1 天线；蓝牙/2.4G 业务能力取决于无线固件 |
| USB1：Type-C | 提供 USB 数据与 `VBUS_C` 电源输入 |
| U7：TP30E11S3L | USB 输入过压保护；保护后的电源网络名为 `VBUS` |
| U1：TP4056EDTR | 单节锂电池充电，原理图标注约 500mA；电池正极为 `VBAT` |
| Q1、D3 等 | 构成 USB/电池供电切换路径，系统供电网络为 `V_POWER` |
| U2：MT3608L | 将 `V_POWER` 升压到 `+5V`，使能信号为 `DC_EN` |
| Q2、Q3、U3：ME6206A33M3G | 由 `RF_EN` 控制供电支路，再经 LDO 得到 `+3.3V` |
| `+5V` | 接 U4 的 VDD、VDDA 及相关去耦，不应与 3.3V IO 电源混为一谈 |
| `+3.3V` | 接 FR2012A 的 VCC、SK32 的 VDDIO，以及相应调试接口 |

FR2012A 的 `VDDIO` 另有同名网络与去耦电容，不能仅凭名称把它与整板 `+3.3V`
当成同一网络。本文说明原理图连接，不替代电源时序、电平兼容性或整机三模功能实测。

### 2. 普通 RGB 与按键共用扫描矩阵

实际装配为**普通 RGB 灯珠**，不是带控制 IC 的 WS2812/WS2812B 可寻址灯珠。
工程中 61 个按键/灯位组合符号沿用 `KAILH_WS2182B_3528 反贴` 的库名，
但其外部连接是 `R/G/B`、`ROW`、`COL1/COL2` 等矩阵网络，不能据库名判断为串行灯。

| 信号方向 | 原理图网络 | 用途 |
| -------- | ---------- | ---- |
| 列（COL） | `KBCU_RGB_COL0..COL16`，不使用 COL6、COL8 | 按键列扫描输出，同时连接该列灯珠的公共阴极 |
| 按键行（KEY） | `KBCU_KEY0..KEY4` | 按键行输入，与选中的低电平列组成按键检测回路 |
| 灯光行（ROW） | `KBCU_ROW0_R/G/B .. KBCU_ROW4_R/G/B` | 对应行的 R/G/B 阳极驱动，每行三条颜色线 |

同一行的各颗灯共用 R/G/B 阳极线，同一列共用阴极线；KBCU 依次选通不同列，
并为当前列装载各行的 RGB 占空比。因此每个 `(列, 行)` 灯位都能有独立颜色，
**并非“每行只能显示一种颜色”，也不需要按行求平均**。CPU 读取按键状态寄存器，
并更新由 DMA 连续送入 KBCU 的灯光帧缓冲。

### 3. 按键与矩阵坐标

从键盘顶行向下对应 `KEY0..KEY4`，也是 QMK 的 row 0..4。
原理图中元件绘制位置的上下关系不代表键盘装配方向。

```text
row0: Esc  1  2  3  4  5  6  7  8  9  0  -  =   Bspc
row1: Tab  Q  W  E  R  T  Y  U  I  O  P  [  ]   \
row2: Caps A  S  D  F  G  H  J  K  L  ;  '   Enter
row3: Shift Z  X  C  V  B  N  M  ,  .  /      Shift
row4: Ctrl GUI Alt   Space        Alt GUI FN  Ctrl
```

QMK 使用 5 行 × 15 列的逻辑矩阵；硬件扫描 17 条 KBCU 列，其中两条空列被跳过。
为避免混淆，下表的列号均指 **QMK 逻辑列**，不是原理图 COL 网络编号。

| QMK 行 | 存在按键的逻辑列 | 按键/灯位组合符号 | 数量 |
| ------ | ---------------- | ---------------- | ---- |
| 0 | 0,1,2,3,4,5,6,7,8,9,10,11,12,14 | C3..C16 | 14 |
| 1 | 0,2,3,4,5,6,7,8,9,10,11,12,13,14 | C24..C37 | 14 |
| 2 | 0,2,3,4,5,6,7,8,9,10,11,12,13 | C48..C60 | 13 |
| 3 | 1,2,3,4,5,6,7,8,9,10,11,13 | C61..C72 | 12 |
| 4 | 0,1,3,6,10,11,13,14 | C83..C90 | 8 |

合计 61 个实际键位，例如 Esc = `[0,0]`、Space = `[4,6]`、FN = `[4,13]`。

| QMK 逻辑列 | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 |
| ---------- | - | - | - | - | - | - | - | - | - | - | -- | -- | -- | -- | -- |
| KBCU COL 编号 | 0 | 1 | 2 | 3 | 4 | 5 | 7 | 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 |

### 4. KBCU 引脚与复用功能

原理图给出网络连接，AF 编号由当前驱动及 SK32F077 数据手册复用表确定。

| 功能 | SK32 引脚 | AF |
| ---- | --------- | -- |
| COL0 / COL1 / COL2 | PC7 / PC8 / PC9 | 7 |
| COL3 / COL4 / COL5 | PA8 / PA9 / PA10 | 7 |
| COL7 | PD7 | 7 |
| COL9 | PA15 | 7 |
| COL10 / COL11 / COL12 | PC10 / PC11 / PC12 | 7 |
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

COL6 对应 PA13/SWDIO，COL8 对应 PA14/SWCLK，均保留给 SWD，没有接入键盘矩阵。
`kbcu_col_to_matrix[]` 对这两列填 `0xFF`。

**原理图中 KEY0 还接到了 U4 的 PD0（31 脚）**，同时与 PD3（53 脚）同网；
当前驱动只将 PD3 配为 KBCU KEY0，不能把 PD0 当成另一条独立行线使用。

### 5. 三模无线通信与下载/调试接口

SK32 与 FR2012A 的业务 UART 经过 R19、R20 串联，TX/RX 交叉连接：

| 方向 | SK32 端 | 串联器件 | FR2012A 端 |
| ---- | ------- | -------- | ---------- |
| 主控 → 无线 | PA0，`USART1_TX`（U4-35） | R19，库型号对应 1kΩ | PD6，`RX1`（U6-27） |
| 无线 → 主控 | PA1，`USART1_RX`（U4-34） | R20，库型号对应 1kΩ | PD7，`TX1`（U6-26） |

H5 引出 `RX1`，H6 引出 `TX1`。这里的 FR2012A **PD6/PD7 业务 UART** 与
**PA0/PA1 下载 UART** 是两组不同引脚，移植无线固件时必须按此板接线配置，
不能直接套用其他板的 UART0 数据口默认值。原理图未见 SK32 与 FR2012A 间的
独立 WAKE/握手连接，也未见主控直接连接 FR2012A `RSTN` 的复位控制线。

| 接口 | 按引脚号排列的网络 |
| ---- | ------------------ |
| H1：SK32 调试口 | 1=GND，2=NRST，3=GND，4=SWCLK（PA14），5=SWDIO（PA13），6=VBUS |
| H2：SK32 日志口 | PD5，`USART2_TX`，仅在 `GH60_LOG_ENABLE=yes` 时启用：921600 8N1，仅 TX，关键节点输出（见 `gh60_log.c`） |
| H3：FR2012A 调试/日志口 | 1=+3.3V，2=RF_SWCLK（PC6），3=GND，4=RF_SWDIO（PC7），5=TX2_LOG（PA5），6=RX2_LOG（PA4） |
| H7 | FR2012A `RSTN`（U6-1），与 SK32 的 `NRST` 不是同一网络 |
| H8 | GND |
| H9 | FR2012A PA1，`TX0_DL`，串口下载 TX |
| H10 | FR2012A PA0，`RX0_DL`，串口下载 RX |
| H11 | +3.3V |

烧录器 TX 接 H10，RX 接 H9，另接 GND，复位控制接 H7；串口信号使用匹配的
3.3V 电平，不能将 H1-6 的 VBUS 误作 3.3V 参考电源。外部电源与板上供电并接前
应确认不会反向供电。

量产时 FR2012A 必须配置 **PD6/RX1、PD7/TX1，921600 baud、8N1**，并与
`bridge_fw_client` 的 **wb_kbd V2** 协议一致。模块及 2.4G 接收器的匹配协议固件位于
私有 `wireless-firmware` 仓库，**不在本仓库内**；不能用任意 FR2012A 固件或其他板的
UART 默认配置替代，也不能只烧录 SK32 就视为完成三模交付。

### 6. USB、电池采样与状态指示

| 信号 | SK32 引脚 | 原理图连接/含义 |
| ---- | --------- | --------------- |
| `USB_D+` / `USB_D-` | PA12 / PA11 | 经 USB 数据保护/串联电阻网络连接 Type-C 数据线 |
| `RF_EN` | PC2 | 经 R21 驱动 Q3，控制 Q2 与 U3 的供电支路；按此拓扑为高电平使能 |
| `DC_EN` | PF0 | 经 R9 接 U2 的 EN，控制 +5V 升压支路，EN 端有下拉 |
| `CHRG` | PB6 | 经 R4 接 TP4056 CHRG；需上拉，充电时低，非充电时为高阻，不能仅凭高电平断定充满 |
| `ADC_IN10` | PC0 | 电池电压分压采样点，R25 为 1MΩ、R27 为 510kΩ（按库型号），并接 C76 滤波 |
| `USB_CHECK` | PC1 | VBUS 检测网络（VBUS 经 RC/分压到 PC1），**高电平 = USB 供电在位**；固件按浮空输入只读，用于区分"主机睡眠"与"拔线" |
| `CAP_LOCK` | PB5 | 经 R30 驱动独立绿色 Caps 指示灯 LED2，阳极接 V_POWER，低电平点亮 |
| `LED_R/G/B` | PC13 / PC14 / PC15 | 独立共阴 RGB 指示灯 LED1，不属于 KBCU 的 61 颗按键背光 |

CN1 是三线电池座：1=VBAT，2=NTC_BAT，3=GND；另外的固定焊脚接地。
NTC_BAT 接 TP4056 TEMP。PC1（USB_CHECK）外部分压电路**自带下拉**，固件配置为
**高阻浮空输入**（`PAL_MODE_INPUT`）直接读取，未插线时由外部下拉保证低电平；
禁止推挽/开漏输出，避免向检测支路灌电流。R31/R32 为零欧姆跳线选项。

### 7. 电源控制边界与电量换算

- **PF0/DC_EN：RGB 点亮必须为高**。`+5V` 同时给 SK32 的 **VDD/VDDA** 供电，
  运行时不能仅因背光全黑就关闭升压；**本版在 STOP 中也不关闭升压**。关闭背光通过
  KBCU/灯光行线处理，不等于主控电源可以切断。
- **PC2/RF_EN：有线模式及无线深睡时拉低**。模块掉电前将 **PA0/PA1 UART 置高阻**，
  防止反灌；唤醒后启用供电，采用 **100ms 非阻塞冷启动等待**，随后重新同步
  **mode/profile/identity**。不能假定已断电的模块还能由 UART 唤醒。
- `+3.3V` 同时含 SK32 **VDDIO**。用户明确允许关闭此支路，但这并不证明主控 I/O
  断电安全：必须实测 **PA0/PA1、PD0（与 PD3 的 KEY0 同网）及其他 VDDIO 域**在
  断电/恢复时的电平、漏电、反灌和扫描唤醒行为；不可仅按无线模块供电来评估。
- PC0 使用 **12bit ADC、长采样时间**，分压按 **1MΩ/510kΩ** 换算。
  `VREFINT_CAL` 地址 **`0x1FFFF7BA`** 的值是 **VDDA=5V 的出厂参考**，用于结合
  VREFINT 实际读数计算当前供电电压；不能将运行时 VDDA 固定假设为 3.3V 或 5V。
- 电压到电量百分比的曲线仅为近似。无线模式下，连续 **3 次电压低于 3350mV**且
  无充电状态时进入低电锁定并请求深睡；锁定期间按键不会唤醒射频，需充电/VBUS
  在位，或连续 **3 次采样回升到 3550mV** 且无外电后才恢复（恢复滞回），避免在
  临界电压下反复睡醒。充电状态依据 PB6/CHRG，不能把非充电直接解释成充满。
- 高阻分压及 C76 的稳定时间、ADC 输入漏电/采样负载、VREFINT 校准与实际 VDDA、
  电阻误差、R31/R32 装配均影响结果。须以实板和仪表校准，验证阈值、误差及充电时读数。

### 8. Caps 与独立状态灯

- **PB5 低电平点亮 Caps**，通过所有 host 的 `led_update` 更新，包括 USB、BLE 与
  2.4G 的主机 LED 反馈；关闭时为**开漏释放**，不以推挽高电平关灯。
  LED2 阳极接 **V_POWER**，须验证 VDDIO 断电时经 LED/PB5 的灌电路径。
- LED1 为**共阴**：**PC13 红**、**PC14 绿**、**PC15 蓝**，高电平点亮。同一时刻只显示
  一个状态，按以下**优先级从高到低**取唯一命中（由 `status_led_update()` 实现）：
  1. **无线深睡 / USB suspend / 无线 IDLE、STANDBY**：全灭（最高优先级）；
  2. **无线模组通讯故障**（无线模式下与模组失联）：**黄（红+绿）每 2s 闪一次、每次亮 150ms**，
     通讯恢复后立即清除；该提示不改变低功耗策略，IDLE/STANDBY/深睡时仍全灭；
  3. **BLE 配对中**：蓝快闪 4Hz，持续；
  4. **BLE 已连接**：蓝常亮，15s 后熄灭；
  5. **BLE 未连接/广播**：蓝慢闪 1Hz，持续；
  6. **2.4G 配对中**：绿快闪 4Hz，持续；
  7. **2.4G 已连接**：绿常亮，15s 后熄灭；
  8. **2.4G 未连接**：绿慢闪 1Hz，持续；
  9. **USB 有线模式**：黄（红+绿）常亮，15s 后熄灭；
  10. **低电**：红慢闪 1Hz，持续（倒数第二：仅在 USB 黄灯 15s 窗口结束后显示，
      无线模式下链路/配对灯优先）；
  11. **充电中**：红常亮，持续（最低优先级：USB 黄灯窗口结束后且无低电时才显示，
      无线模式（含仅充电不枚举）下不显示）。
- **充电指示只在 USB 有线模式下用红灯表示**：仅供电（VBUS 在位但未枚举）时键盘
  仍处于无线模式，LED1 按 BLE/2.4G 状态显示，不显示充电中；低电红灯同样只在 USB
  黄灯窗口结束后显示，无线模式下不会掩盖配对/连接指示。
- 除**充电中**外，所有**常亮**状态在进入该状态亮 15s 后自动熄灭，状态变化时重新计时；
  充电中红灯常亮持续，闪烁状态不受 15s 限制，持续到状态结束。**无线深睡及 USB suspend 时所有指示灯关闭**。

## 当前固件中的 KBCU/RGB 实现

### 1. 扫描参数

以下为当前 `config.h` 的配置，不是从原理图推导出的寄存器默认值。

| 参数 | 当前取值 | 说明 |
| ---- | -------- | ---- |
| `columns_num` | 17 | 扫描 COL0..16，含两条未接矩阵的空列 |
| `columns_cycle_count`（ARR） | `0xFF` | 列周期计数上限 |
| `columns_cycle_value`（CCR） | `0x04` | 列有效窗口；旧说明中的 `0x7F` 已过时 |
| `clock_division`（PSC） | 9 | 按 72MHz KBCU 时钟估算，计数时钟为 7.2MHz |
| `dead_time` | 0 | 当前配置，不是旧说明中的 2 |
| `key_effective_level` / `columns_effective_level` | LOW | 按键与列扫描低有效 |
| `flicker_length` / `column_mask` | 0 / 0 | 当前扫描配置 |

按上述时钟估算，列周期约 35.6µs，17 列整帧约 0.60ms（约 1.65kHz），
这是硬件扫描频率，不是 QMK 灯效计算或 USB 报告频率。

引脚驱动能力在 `kbcu_lld_start()` 之后单独写入 `GPIOx_DCR`：**全部 COL 与 LED 行的
G/B 线为最强 7 级**，`ROWn_R` 保持 0 级以平衡行间色温；KBCU 启动会重写 KEY 通道的
`PUPDR`，因此启动后再补写一次内部上拉（`force_pullup()`）。边沿速度统一用中速
（`OSPEEDR` 只影响边沿，电流能力由 DCR 决定），避免测试板飞线串扰。

### 2. 软件与 DMA 帧布局

| 文件 | 作用 |
| ---- | ---- |
| `kbcu_matrix.c` | AF、输入上拉与驱动能力配置，启动 KBCU/DMA，读取 KSR 拼装矩阵，并提供挂起时的引脚接管 |
| `kbcu_rgb.c` | 自定义 RGB Matrix 驱动，缓存每个逻辑灯位的颜色并写入 DMA 帧，不做按行平均 |
| `kbcu_suspend.c` | USB 挂起与 STOP 唤醒流程 |
| `kbcu_gh60.h` | 行列映射、帧大小及驱动能力等共享定义 |
| `gh60_test.c` / `gh60_test.h` | 测试固件 SWD 邮箱（`GH60_TEST_MODE=0` 时为零代码零数据的空实现） |
| `keymaps/selftest_wireless`、`keymaps/selftest_trimode` | 无人值守测试固件入口，见 [selftest-plan.md](selftest-plan.md) |
| `hardware.md` | 硬件连接说明（引脚、帧格式、DMA 特性与实测结论） |
| `config.h` | KBCU 时序、低功耗及 RGB 默认参数 |
| `keyboard.json` | 5×15 矩阵、61 键布局及 RGB Matrix 逻辑灯位表 |
| `via.json` | VIA 键盘定义：61 键 KLE 布局、Lighting 菜单（All Off + 50 灯效）、无线自定义键码命名 |

DMA1 通道 4（请求码 `0x2E`）以内存→外设循环模式写入 `KBCU->DMAR`。
每个灯位占一个 32 位字，布局为 `R | G<<8 | B<<16 | mask<<24`，
按列优先排列，完整帧为 **17 列 × 5 行 × 4 字节 = 340 字节**，不是 20 字节。
DCR 每次突发传送 5 个行数据，DMA 启动一次后持续循环，扫描函数不在每帧重新装载 DMA。

当前驱动还补偿了实测的“一列 DMA 预取偏移”：COLn 取前一组缓冲，COL0 回绕到
第 16 组，因此写入下标为 `((COL编号 + 16) % 17) * 5 + 行号`。

`keyboard.json` 已收敛为 61 个真实装配灯位（与 61 键一一对应，不再包含 14 个
空占位灯位）。灯位字全 0 即占空比全 0、LED 完全熄灭；此前“全零导致整列常亮”
是写帧下标偏移和 COL6/COL8 占位映射错误造成的误判，修复映射后熄灭值直接使用
全 0（不能用 1/255 红色占位）。

亮度上限 `RGB_MATRIX_MAXIMUM_BRIGHTNESS` 与 `RGB_MATRIX_DEFAULT_VAL` 均为 **250**，
`RGB_MATRIX_VAL_STEP` 取 QMK 默认 16，对应 17 档（0、16、…、240、250）。上电按 EEPROM
中保存的灯光状态（enabled / 灯效 / 亮度 / 速度 / 颜色）恢复，即 VIA 里设置过的效果会保持；
只有出厂或清 EEPROM 后才会落到 `RGB_MATRIX_DEFAULT_ON = false`（默认全灭），此时按
`FN + \`（`RM_TOGG`）或在 VIA 里选一个灯效即可点亮。
`RGB_MATRIX_TIMEOUT` 为 0（不用 QMK 内置超时），无线模式空闲 60s 关灯由 `gh60.c`
的 `rgb_idle_update()` 处理，USB 有线模式不做定时熄灭，保持常亮。

灯效方面，`config.h` 已全量启用 RGB Matrix 内置灯效（`ENABLE_RGB_MATRIX_*` 共 49 个，
加上内核恒编的 Solid Color，共 **50 个**），键盘上可用 `FN + M / ,` 切换上一个/下一个，
`FN + \` 开关、`FN + [ / ]` 调亮度。固件里的灯效 ID 是按
`quantum/rgb_matrix/animations/rgb_matrix_effects.inc` 的包含顺序、对“已启用项”压缩
编号的，**`via.json` 的 Effect 下拉顺序必须与 `config.h` 的启用集合完全一致**：
增删任何一个 `ENABLE_RGB_MATRIX_*` 都会导致插入点之后的灯效 ID 顺移，必须同步修改
`via.json`，并在 VIA 里重新选一次效果。50 个灯效全开时 Flash 约 66KB（115KB 应用区），
RAM 余量只剩数百字节（详见“编译”一节）。

USB 挂起或无线深睡进入 STOP 前，驱动停止 KBCU/DMA，将 LED 阳极行线拉低、
列线全部拉低，KEY 行改为上拉输入并使用 EXTI 记录按键活动；恢复时重新配置引脚并
启动 KBCU/DMA。该流程不关闭 PF0 升压；模块支路及 UART 按上述电源边界处理。

## 三模、低功耗与无人值守策略

- 由 `lib/qmk_wireless` / `bridge_fw_client` / **wb_kbd V2** 管理无线模式、BLE 槽、
  配对及主机报告。模式切换与恢复必须同步 mode/profile/identity，不能沿用掉电前的
  UART 会话假定模块仍在线；切换前后的按键释放与全量状态同步须列入验收。
- USB 枚举在位（`USB_ACTIVE`/`USB_SUSPENDED`）即有线模式：主控会屏蔽全部无线
  控制键（`WB_KC_BLE`/`WB_KC_2G4`/`WB_PROFILE_1..3`/`WB_PAIR`/`GH60_FACTORY_RESET`），
  避免给 RF 模块误上电或触发会改写 `usb_last` 的配对流程；待执行的长按恢复出厂设置在
  插入 USB 时也会取消。
- BLE 设备名固定前缀 `GH60-` + 芯片 UID（`0x1FFFF7AC`）低 24 位十六进制，
  例如 `GH60-A1B2C3`（最长 12 字节），模组会追加槽位后缀 `-BT1..3`；制造商/产品
  名 `SK32` / `GH60 Trimode`。有线 USB、BLE DIS 与 2.4G 接收器三路统一为
  `3A27:FFC0`、厂商 `SK32`、产品 `GH60 Trimode`（三模同身份，VIA 只需一份键盘定义；
  主控开机时通过身份同步下发到模组与接收器）。
- 深睡唤醒策略带 `WB_KBD_POLICY_REPORT_WAKE_KEY`：休眠后的第一次按键既唤醒
  也正常上报，不会被吞掉；模块冷启动期间（100ms 等待及模式同步）的按下/释放
  报告会先缓存，待无线主机绑定完成后按序发出，不再只保留最后一个状态。
- 无线 Mac 键位：`FN + N` 仅在无线模式切换 Alt/GUI 交换并写入 user EEPROM；USB
  有线模式仍由 `OS_DETECTION` 自动识别，此时按 `FN + N` 被忽略且不写 EEPROM。
- USB 有线支持 QMK `NKRO_ENABLE`，且 **NKRO 默认常开、不提供切换组合键**
  （`NKRO_DEFAULT_ON = true`，上电强制 `keymap_config.nkro = true`）；无线链路经 FR2012A
  转发 HID 报告，其 2.4G/BLE 报告率与 NKRO 能力由模块固件规格决定，主控端没有额外切换
  开关，量产验收需按实机逐项确认。
- 无线空闲按 **idle 60s、standby 5min、深睡 30min**分级处理；**STANDBY 仅熄灭
  状态灯并保持无线链路（不再发送 OFFLINE 断链）**，避免离开 5 分钟后首键失效；
  30min 深睡时才断电模组。输入、VBUS 插入或充电插入（深睡唤醒循环内直接读取
  PC1/PB6，不依赖 STOP 中停走的 SysTick）均可唤醒；深睡后模块按 **100ms 非阻塞
  冷启动**重同步，不依赖断电 UART 唤醒。USB 拔出时刷新活动时间，不会立即进入
  STANDBY/深睡。
- USB **模式**判定依据协议栈 **USB_ACTIVE / USB_SUSPENDED**（是否枚举成功），
  物理 **VBUS 在位**判定依据 **PC1/USB_CHECK**，两者用途不同：仅供电充电线、
  未枚举的线缆不会进入 USB 模式（保持无线并充电），但 VBUS 会在位。
- 拔线与主机睡眠在协议栈里都表现为 `USB_SUSPENDED`。为避免拔线后键盘停在 USB
  模式无响应，[gh60.c](gh60.c) 实现平台弱钩子 `suspend_exit_condition()`
  （`platforms/suspend.h`）：挂起期间读 **PC1/USB_CHECK**，VBUS 在位则留在挂起
  循环（主机睡眠，保留遥控唤醒）；**VBUS 消失并去抖约 50ms** 即判定拔线，退出
  挂起循环并回落到最近的无线模式。`USB_ACTIVE` 下同样按 50ms 去抖检测 VBUS
  丢失（SysTick 在运行，按毫秒计时），避免主机异常掉电时卡在有线模式。
  VBUS 丢失后，仅靠 VBUS 重新变高不会恢复 USB 优先：必须收到新的 USB 配置/恢复
  枚举事件（`USB_DEVICE_STATE_CONFIGURED`）才清除丢失标志，防止充电线或浮空
  电平误判为已连接主机。
- 注意：`battery_sample()` 不再操作 PC1（原"ADC_BAT_EN 开漏拉低"的解读已废弃），
  PC1 只按输入读取，电量采样仍走 PC0 分压。
- IWDG 按 **40kHz LSI**估算约 **26s**超时，常规 task 与 USB 挂起路径均喂狗；
  实际 LSI 偏差及 STOP 下看门狗行为需实测。它用于卡死恢复，不代表故障已实机验证。
- **模块通信丢失连续 30s**后执行断电重试：至少保持断电 **20ms**，再上电等待
  **100ms**后恢复 UART、冷启动及状态重同步；这些等待均非阻塞。**未配对/未连接
  不等于通信故障**，不可因此反复重启模块。
- EEPROM 保存模式（无线偏好）与 BLE 槽，变更后**延迟 2s**写入，避免频繁擦写。
  2s 内掉电不保证保存最新选择；量产需验证保存窗口、掉电恢复与持久化一致性。

## 默认键位

图层 0 为标准 60% ANSI；按住底行右侧、右 Ctrl 左边的 `FN`（`MO(1)`）进入图层 1。

| 组合键 | 功能 |
| ------ | ---- |
| FN + Z / X / C 长按 3s | 直接切到 BLE 并选择 BLE1 / BLE2 / BLE3 通道（当前不在 BLE 时先切模式，模式确认后再设槽） |
| FN + `'` 长按 3s | `WB_KC_BLE`，直接切到 BLE（最近槽位）；via 键位有映射，默认键位该键透明 |
| FN + R 长按 3s | 切换 2.4G 模式 |
| FN + P 长按 3s | 在当前无线模式发起配对（BLE 为当前槽，2.4G 为当前接收器绑定），重新配对即覆盖旧绑定；USB 枚举在位时不生效 |
| FN + Esc 长按 3s | 恢复出厂设置：先逐槽清掉 BLE1/2/3 的绑定（`CLEAR_BOND` arg=0/1/2，**保留 2.4G Dongle 绑定**），再清主控 EEPROM（eeconfig + VIA 动态键位） |
| FN + N | 无线模式切换 Mac/Win 键位（Alt/GUI 交换，写入 EEPROM）；有线模式按 OS_DETECTION 自动判定，此键被屏蔽 |
| FN + W / A / S / D | 上 / 左 / 下 / 右（与 `gh60/revc`、`gh60/v1p3` 的 FN 方向键一致） |
| FN + Y / U / I / O | 上一曲 / 播放暂停 / 下一曲 / 静音 |
| FN + V / B | Insert / Delete |
| FN + F / G | PageUp / PageDown |
| FN + J | PrintScreen |
| FN + K / `;` | Home / End |
| FN + M / `,` | 前一个 / 后一个灯效 |
| FN + 1 / 2 / 3 / 4 / 5 / 6 / 7 / 8 / 9 / 0 / - / = | F1 / F2 / F3 / F4 / F5 / F6 / F7 / F8 / F9 / F10 / F11 / F12 |
| FN + `[` | `RM_VALD`，降低 RGB 亮度 |
| FN + `]` | `RM_VALU`，提高 RGB 亮度 |
| FN + `\` | `RM_TOGG`，切换 RGB 灯光开关 |

未另行定义的图层 1 按键保持透明。插入 USB 并枚举成功后自动进入有线模式，不需要切换键；无线模式下 `FN+'` 为 `WB_KC_BLE`（`T` 位已恢复透明；`FN + Backspace` 的 `QK_BOOT` 组合已删除，进 Bootloader 只能按住 Esc 上电）。USB 枚举在位时全部无线功能键（模式/槽位/配对/清全部）均被屏蔽，需要拔掉 USB（或使用仅充电不枚举的线缆）在无线模式下配对/切换。

### 配对与重配流程

- **BLE 配对/换主机**：需在未枚举 USB 时操作（拔掉 USB 数据线，或用仅充电、
  不枚举的线缆，键盘处于无线模式）；长按 `FN + Z/X/C` 3s 选槽（或长按 `FN + '` 3s 进最近
  BLE 槽），再长按 `FN + P` 3s 发起配对，状态灯蓝色快闪 4Hz 表示配对中，配对成功转
  蓝色常亮 15s；重新配对会直接覆盖该槽旧绑定，无需先手动解绑；长按 `FN + Esc` 3s 可
  清除全部绑定。USB 枚举在位时这些无线控制键会被屏蔽。
- **BLE 可发现规则**：只有在 `PAIR` 配对窗口内（蓝灯快闪，默认 60s 超时）键盘才会广播
  可发现信号并出现在电脑蓝牙扫描列表；日常回连/未配对状态只做不可发现广播，电脑扫描
  不到属于正常现象。配对超时后自动退出配对模式并停止可发现广播。
- **BLE 搜不到/连接失败**：确认电脑蓝牙已开启，再长按 `FN + P` 至蓝色指示灯快速闪烁
  后重试；电脑端删除旧配对记录不影响键盘其他 BLE 槽，也不需要先“清除键盘绑定/恢复
  出厂”；只有重进配对模式仍失败时才考虑清除电脑端旧条目或长按 `FN + Esc` 清绑定。
- **2.4G 接收器配对/重配**：把接收器插入主机 USB（键盘不接 USB），长按 `FN + R` 3s
  切到 2.4G，长按 `FN + P` 3s 进入配对，状态灯绿色快闪 4Hz 配对中、绿色常亮 15s 表示
  已连接；重新对码直接长按 `FN + P` 3s，覆盖旧接收器绑定。
- **2.4G 搜不到/连不上**：检查接收器是否插好并重新上电插拔、键盘是否处于 2.4G 模式，
  仍失败时长按 `FN + P` 3s 重新对码；2.4G 配对只发生在键盘与接收器之间，不调用电脑
  蓝牙，也不会出现在电脑蓝牙扫描列表；电脑端删除蓝牙配对记录不影响 2.4G 使用，无需
  重新对码。
- **模块无响应**：连续 30s 通信丢失会自动断电重启模块。
  状态灯在无线 IDLE/STANDBY/深睡及 USB suspend 时全灭，不再长时间闪烁。

## 编译

```sh
# 默认：11KB Boot 布局（IAP sk_-boot_-tool 与历史 sk32duino DFU 共用），
# 应用从 0x08002C00 链接，应用区 115KB（128 KB Flash，末 2KB 0x0801F800 做 EEPROM）
make sk32/gh60:default
make sk32/gh60:via
# 16KB Boot 布局（app 0x08004000 / 110KB）
make sk32/gh60:default SK32_BOOT=dfu16
# 无 bootloader（SWD 直烧，app 0x08000000 / 126KB）
make sk32/gh60:default SK32_BOOT=noboot
# 调试日志（USART2 PD5，921600）：默认关闭，需要时开启
make sk32/gh60:default GH60_LOG_ENABLE=yes
# 无人值守自动化测试固件（三模保留完整逻辑 / 无线强制视为 USB 未插入），
# 两个 keymap 的 rules.mk 均自带 -DGH60_LOG_ENABLE 与 GH60_TEST_MODE
make sk32/gh60:selftest_trimode
make sk32/gh60:selftest_wireless
```

LTO 在 115KB 应用区内保留三模、RGB（61 灯）、NKRO、扩展键与（via 版本）动态键位
/RAW HID；Arm GCC 11.3 下 default 与 via 均能放入应用区，via 版本 RAM 已接近
9728B 上限（已关闭默认不用的 USART2 驱动对象释放约 352B）。具体 text/data/RAM
用量以每次构建输出为准。

进入 Bootloader：按住 Esc 上电（Bootmagic，`FN + Backspace` 组合已取消）。默认 `SK32_BOOT=iap`
布局同时兼容 11KB sk_-boot_-tool IAP（VID:PID `2E3C:AF01`）与历史 11KB sk32duino
DFU（`1EAF:0003`）；两者都使用 `0x200001F0` 魔数握手。`SK32_BOOT=dfu16` 为
16KB Boot（app 0x08004000，110KB），`SK32_BOOT=noboot` 无 Boot（QK_BOOT/Bootmagic
仅复位回 App）。所有方案的 Flash 尾部 2KB（128KB 器件 `0x0801F800..0x0801FFFF`）
均留给 vendor EEPROM，烧录前须核对实际 boot 与链接地址。

EEPROM 使用 vendor 驱动 + 磨损均衡：Flash 擦除页 512 B，
`WEAR_LEVELING_BACKING_SIZE` 1536 B / `WEAR_LEVELING_LOGICAL_SIZE` 768 B（3 个扇区），
RAM 缓存 768 B；4 层 VIA 动态键位表（600 B）+ eeconfig/VIA 头/macro 刚好放得下。

## VIA 键盘定义

`via.json` 与 `keymaps/via` 配套，放在键盘目录下（`keyboards/sk32/gh60/via.json`），
不随 QMK 上游分发，需要单独复制到使用 VIA 的机器上。

- **身份与布局**：`vendorId 0x3A27` / `productId 0xFFC0`（有线 USB、BLE、2.4G 三路同一身份），
  `matrix` 5×15，KLE 布局由 `keyboard.json` 的 `LAYOUT_60_ansi` 转换而来，共 61 键。
- **导入方式**：VIA（usevia.app）→ Design 页 → 载入 `via.json` → 回到 Configure 页即可看到
  标准键位与 Lighting 页。三路模式共用这一份定义，不需要分别导入。
- **Lighting 菜单**：Brightness / Effect / Effect Speed / Color，其中 Effect 下拉为
  `All Off` + 50 个灯效，选项索引与固件 `rgb_matrix_effect_t` 编号一一对应（见
  `config.h` 的 `ENABLE_RGB_MATRIX_*` 顺序）。不要用 VIA 内置的 `qmk_rgb_matrix` 菜单，
  内置表按 QMK 全部 44+ 灯效编号，与本固件“按启用项压缩编号”的 ID 不一致。
- **`customKeycodes`**：共 8 项，编号与固件严格对应且**只保留实际下发到键位上的功能**
  （未使用的模式循环、切 USB、解绑当前槽、复位模组、主机槽切换等键码已从固件删除）：

  | 位置 | 名称 | 键码 | 触发 |
  | --- | --- | --- | --- |
  | 0 | `BLE` | `WB_KC_BLE` | 长按 3 s |
  | 1 | `2.4G` | `WB_KC_2G4` | 长按 3 s |
  | 2 | `Pair` | `WB_PAIR` | 长按 3 s |
  | 3 | `BT1` | `WB_PROFILE_1` | 长按 3 s |
  | 4 | `BT2` | `WB_PROFILE_2` | 长按 3 s |
  | 5 | `BT3` | `WB_PROFILE_3` | 长按 3 s |
  | 6 | `MacWin` | `GH60_MAC_TOGGLE`（`QK_KB_6`） | 单击 |
  | 7 | `Factory` | `GH60_FACTORY_RESET`（`QK_KB_7`） | 长按 3 s |

  0~5 来自 `wb_keycodes.h` 的 `WB_*` 枚举（`QK_KB_0..5`），6/7 是键盘侧定义在 `config.h`
  的 `GH60_MAC_TOGGLE` / `GH60_FACTORY_RESET`；增删任一项都要同步调整数组顺序，否则
  VIA 会把名字挂到错误的键码上。`MacWin` 兼容旧的 `QK_USER_0` 键码（`CUSTOM(64)`），
  固件仍会响应。
- **动态键位优先级**：VIA 改过的位置会写入 EEPROM 的动态键位表，覆盖 `keymap.c` 的默认值；
  重刷固件不会清除这些记录。要恢复默认需在 VIA 里逐格改回，或长按 `FN + Esc`
  （恢复出厂设置，会同时清除灯光配置与全部自定义键位）。
- **灯效编号变动**：增删灯效后，EEPROM 里保存的 Effect 数字会指向别的效果，首次上电
  可能显示成另一个灯效，在 VIA 里重新选一次即可。

## 自动化测试固件

`selftest_wireless` / `selftest_trimode` 为无人值守测试固件：编译期打开
`GH60_TEST_MODE`，在量产逻辑之上叠加一层 SWD 邮箱覆盖。**量产固件（default / via）
不编译任何测试代码**，`gh60_test.c` 在 `GH60_TEST_MODE=0` 时为零代码零数据实现。

| keymap | `GH60_TEST_MODE` | 行为 |
| ------ | ---------------- | ---- |
| `selftest_trimode` | 2 | USB/无线完整逻辑保留，只叠加邮箱覆盖；USB、VBUS、充电、电池、按键均可由邮箱注入 |
| `selftest_wireless` | 1 | 逻辑上强制视为 USB 未连接，避免真实 USB 枚举干扰无线测试 |

邮箱 `gh60_test_mb`（见 `gh60_test.h`）固定在 RAM 中、共 48 字节、字段 32 位对齐：

| 字段 | 作用 |
| ---- | ---- |
| `magic` | 写 `0x47485431`（`GHT1`）后其余字段才生效，写 0 关闭全部覆盖 |
| `mode` | 固件启动时写入实际 `GH60_TEST_MODE`，供脚本确认固件类型 |
| `adc_ctrl` / `battery_raw` / `vref_raw` | 覆盖 PC0 电池 ADC 与 VREFINT 原始值（bit0/bit1） |
| `vbus_ctrl` / `charge_ctrl` | bit0 = 模拟值，bit1 = 覆盖使能（VBUS 在位 / 充电中） |
| `keys[5]` | 行位图注入按键，`keys[0..4]` 对应 row0..row4，bit n = 矩阵列 n 按下 |

脚本从 ELF 解析 `gh60_test_mb` 地址后经 DAPLink 读写（CMSIS-DAP 必须指定
`cmsis_dap_backend hid`），禁止硬编码地址。测试固件默认开启 H2 日志
（PD5，921600 8N1，仅 TX）：按键结果以 HID 报告为准，H2 日志只对低频事件
（`[batt]`/`[pwr]`/`[usb]`/`[wl]`/`[key]`）做强断言。完整接线、流程与断言设计见
[selftest-plan.md](selftest-plan.md)。

## 量产与无人值守验证门禁

以下均为**必须完成的实板验证项目，不是已通过的测试记录**。模块与接收器协议版本、
UART 引脚/速率及装配版本一致后，才可开展整机验收：

- **掉电与恢复**：电池/USB 断开、棕断、模式/槽变更后 2s 内外掉电、模块断电重试，
  验证 EEPROM、bond、mode/profile/identity 恢复及按键释放；确认无启动循环。
- **三模/三槽**：USB、2.4G、BLE1/2/3 切换、各槽配对/重连、长按 3s 清全部 bond，
  验证模块与接收器兼容性；覆盖未配对、断链、充电线和 USB 未枚举/挂起场景，
  以及 USB 在位时全部无线控制键（含配对/清绑定/复位）被屏蔽、长按清绑定被 USB
  插入取消、首键唤醒与冷启动期间短按按序上报、无线 Mac 手动切换与状态灯在
  IDLE/STANDBY 熄灭等新增行为。
- **Caps 与指示灯**：所有 host 的 Caps LED 反馈、开漏释放、充电/低电和连接闪烁，
  以及深睡/USB suspend 全关；检查 LED2 阳极 V_POWER 的断电灌电。
- **输入完整性**：61 键逐键、满按、快速组合、FN 功能、模式切换和睡眠唤醒后的释放，
  确认无丢键、重复报告或卡键；普通 RGB 61 灯逐灯颜色及全黑/亮度也须验证。
- **电源与长时间运行**：测量各模式、idle/standby/深睡/USB suspend 的实际电流，
  检查 DC_EN、RF_EN、UART 高阻及 VDDIO 域（含 PD0）的断电/反灌行为；长时间
  无人值守覆盖 30s 通信故障恢复、100ms 冷启动、IWDG 与输入/USB 唤醒。
- **ADC/电池**：实测 VDDA、VREFINT 校准、分压装配与高阻采样误差；覆盖充电、低电、
  连续三次低于 3350mV 的低电锁定/深睡请求、锁定期间按按键不唤醒射频，以及外电
  解除或连续三次回升到 3550mV 后的恢复；校准近似电量曲线，不能只看软件显示值。
- **USB/VBUS 异常**：覆盖 ACTIVE 下拔线/掉电约 50ms 去抖后回落无线、VBUS 恢复但
  未重新枚举时不切回 USB、重新枚举后恢复有线，以及挂起期间主机睡眠与拔线的区分。
- **接收器/USB 转发**：验证接收器队列满时释放兜底、System Wake 转换（0x81/82/83
  对应描述符电源/睡眠/唤醒位）、BIOS/UEFI Boot 协议 8 字节键盘报告及 NKRO 转换。
- **boot/IAP**：核对 `0x08002C00`（或 `SK32_BOOT=dfu16` 的 `0x08004000`）、尾部
  2KB EEPROM 与 `2E3C:AF01`；验证 Bootmagic（按住 Esc 上电）、升级与掉电保护；两种
  Boot 共用同一应用镜像（仅偏移/大小不同，按实际烧录的 Boot 选择链接脚本）。
- **无线 STANDBY/深睡**：5min STANDBY 不断链，离开 5min 后首键应直接可用；30min
  深睡后首键需唤醒+重连（模块 100ms 冷启动 + 广播重连）；VBUS/充电插入能唤醒。

### 本轮软件验证

- 默认 11KB Boot 布局（`SK32F077xB_iap.ld`）已构建通过（Arm GCC 11.3，LTO）：
  default / via 均低于 115KB 应用区上限，向量表位于 **0x08002C00**；具体
  text/data/RAM 用量以构建输出为准。
- 两个 selftest keymap（`selftest_trimode` / `selftest_wireless`）都开启 VIA、
  SWD 邮箱与 H2 日志，RAM 余量最小；构建后须确认 data+bss 不超过 9728B。
- 无线库主机测试 `make -C lib/qmk_wireless/bridge_fw_client/test test` 全部通过
  （队列 32/8/7、UART 部分发送/取消、应用生命周期、硬断电/冷启动/槽位与身份同步、
  失联与永久拒绝丢帧策略）。
- GH60 默认构建已关闭调试日志与 USART2（`GH60_LOG_ENABLE=no`），抓日志或串口调试时
  重新以 `GH60_LOG_ENABLE=yes` 构建；VIA 构建与 default 共用同一无线/键位逻辑。
- 主仓库、`lib/qmk_wireless` 与 `wireless-firmware` 三个仓库的改动均已提交，可在
  对应 commit 上复现；`wireless-firmware` 的 module/dongle 均通过编译验证。

当前文档不构成量产合格证明；尚未实机验证、尚未烧录，不能宣称上述门禁已通过。

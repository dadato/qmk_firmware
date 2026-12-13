---
name: fr2012a-dev
description: FR2012A (FreqChip FR800x, Cortex-M3) local dev guide covering the vendor SDK v2.2, FREQCHIP_Download UART burn and J-Link FR8000.FLM flashing, arm-none-eabi make builds, memory map and jump_table boot contract, BLE stack init, keyscan/GPIO/UART/flash drivers, and this repo's wireless/bridge_fw port/fr2012a. Use when building, flashing or debugging FR2012A/FR8000U firmware, editing wireless/vendor/FREQCHIP, or writing FR800x SDK code.
---

# FR2012A / FR800x 开发（本机 · 本仓库）

富芮坤 FR2012A-U：Cortex-M3（12–96 MHz），BLE 5.3，256–512 KB Flash（XIP，基址
`0x10000000`），32 KB SRAM（基址 `0x11000000`），USB 2.0 FS，36 GPIO，硬件 keyscan
（8 行 × 20 列），3×UART、2×SPI Master、1×SPI Slave、2×I2C、8×PWM、9 通道 10 bit ADC。
协议栈 controller 在 ROM、host + OSAL 在闭源库，用户只写 `user_main()` 之后的部分。

本技能只记录**本机实测可通过**的命令与**易踩的坑**；寄存器细节查参考手册，不要在这里猜。

## 0. 资料与工程位置

| 用途 | 路径 |
| --- | --- |
| 桌面资料总包（参考手册、规格书、sdk_v2.2） | `C:\Users\Administrator\Desktop\qmk\FR2012资料` |
| SDK v2.2（FR8000U 增强版，含 driver_enhance） | 同上 `sdk_v2.2\fr8000u-customer`（`docs/`、`examples/none_evm/`、`components/`） |
| 仓库内厂商资料包（手册 / SDK） | `wireless/vendor/FREQCHIP`（`sdk_v2.2/fr8000u-customer` + 两份 PDF） |
| 桥固件**实际链接**的 SDK | `wireless/vendor/FREQCHIP/sdk_v2.2/fr8000u-customer` |
| 本工程芯片适配层 | `wireless/bridge_fw/port/fr2012a` |

仓库内 SDK 即 `sdk_v2.2/fr8000u-customer` 整包拷贝（含 `components/`、`examples/`、`docs/`、`tools/`）；
`port/fr2012a/port.mk` 的 `FR_ROOT` 默认指向该目录。旧 `Dongle-TGK621-V1.0.0` 已删除。
`libfr800x_stack.a` 现在**导出** `double_rate_init/enable`、`disenable_conn_param_check`、
`set_start_freq_step`；`evt_time_min_slot_enable` 虽存在，但其内部引用未导出的
`lld_con_evt_time_update_patch`，**调用会导致链接失败**。

常用文档（`FR201x-U资料打包/1，文档/`）：`FR201x-U 参考手册V1.0.pdf`（寄存器）、
`FR8000 SDK 用户手册 V1.1.pdf`（启动/烧录/GATT）、`FR800x-U_SDK_Guide.pdf`（射频增强）、
`AN2615_富芮坤产品系列GCC编译环境搭建.pdf`；烧录见 `4，烧录/FREQCHIP_Download烧录说明.pdf`。

## 1. 一条命令构建（推荐）

```powershell
$S = ".trae\skills\fr2012a-dev\scripts\fr2012a.ps1"
& $S -Target keyboard          # 模组
& $S -Target dongle            # 接收器
& $S -Target both              # 两个都编
& $S -Target keyboard -Clean   # 先 clean
& $S -Target keyboard -Log 0   # release（日志代码整体移除）
```

脚本负责把工具链与 MSYS make 拼进 `PATH`，无需手工设环境变量。产物：

| 角色 | 产物 |
| --- | --- |
| 模组 | `wireless/bridge_fw/build/keyboard-fr2012a/bridge_keyboard.{elf,hex,bin}` |
| 接收器 | `wireless/bridge_fw/build/dongle-fr2012a/bridge_dongle.{elf,hex,bin}` |

## 2. 手工构建

```powershell
$env:PATH = "C:\ChibiStudio\tools\GNU Tools ARM Embedded\11.3 2022.08\bin;D:\QMK_MSYS\usr\bin;" + $env:PATH
cd wireless\bridge_fw
make keyboard CHIP=fr2012a
make dongle   CHIP=fr2012a
make both     CHIP=fr2012a
make keyboard CHIP=fr2012a LOG=0
make clean
```

工具链为 `arm-none-eabi-`（GCC 11.3，`C:\ChibiStudio\...\11.3 2022.08\bin`），
要求 `-mcpu=cortex-m3 -mthumb`。`make` 用 MSYS 的 `D:\QMK_MSYS\usr\bin\make.exe`。
`CROSS=` 可覆盖工具链前缀；输出目录带 `-fr2012a` 后缀，不与 CH58x 的 `.o` 混用。

本机实测（`LOG=1`）：模组 text 162246 / data 504 / bss 31388，接收器
text 164746 / data 812 / bss 30904，均链接通过。链接期固定出现 newlib 的
`_close/_fstat/_isatty/_lseek/_read/_kill` 未实现警告（`--specs=nosys.specs` 正常现象），
以及一条 `start of section .core_driver_entry changed by 2`，非错误，不必处理。

## 3. 存储与分区（务必先对齐）

| 区 | 地址 / 大小 | 说明 |
| --- | --- | --- |
| FLASH（XIP） | `0x10000000`，512 KB | App 按 **256 KB** 链接（`FLASH_CAPACITY=0x80000` 只影响协议栈分区宏） |
| 复位向量/向量表 | `0x11000000`，`0x100` | `.isr_vector` 上电由启动代码拷到 RAM，`SCB->VTOR = 0x11000000` |
| RAM | `0x11001000`，`0xB000`（应用） | 厂商默认 `0xD000`；`0x1100C000` 以上是闭源栈的 `__initial_sp` 区，应用不能占 |
| NV（本工程） | `0x7A000` | 桥配置 / 名称，4 KB 扇区读-改-写 |
| MAC | `0x7B000` | 首次上电由 Flash ID 生成 |
| BLE 绑定 / 对端服务 / 密钥 | `0x7D000` / `0x7E000` / `0x7F000` | 与厂商 `app_config.h` 默认一致 |

Flash 驱动 `flash_*()` 的 `offset` 是**相对 Flash 基址**的偏移（例如 OTA 镜像写
`0x32000`），不是绝对地址。OTA 是双备份：A 区运行、B 区待升级，bootloader 按两个
“固件信息区”的有效标识决定是否搬运。

## 4. 启动契约（写裸机工程必看）

```
ROM Reset_Handler → ROM bootloader（串口握手烧录 / OTA 判据）
  → 读 jump_table_3 设 MSP → 跳 App 入口（lib 内 app_main）
  → 拷 .data / 清 .bss / 取关键 ram_code 到 RAM / VTOR=0x11000000 / intc_init
  → user_main()            ← 用户代码起点
```

三个硬性约定，少一个就起不来：

1. **不要定义 `main()`**。入口是 `user_main()`；`main` 与 `app_main` 都在闭源库里。
2. 必须提供 `jump_table_3`（`stack_top_address` + `firmware_version`）和
   `jump_table_1`（`image_size`、`image_type = IMAGE_TYPE_APP`），并用
   `__attribute__((section("stack_section")))` 放一块栈。参考
   [bridge_fr2012a_boot.c](file:///c:/Users/Administrator/Desktop/qmk/qmk_firmware/wireless/bridge_fw/port/fr2012a/bridge_fr2012a_boot.c)。
3. 主循环必须驱动协议栈，且单次用户轮询不得超过几十 ms（会打断 baseband 调度）：

```c
for (;;) {
    if (ble_stack_schedule_allow()) ble_stack_schedule();
    /* 用户轮询 */
}
```

链路脚本必须同时给两个 `-T`：`-T ldscript.ld -T syscall_gcc.txt`，且
`libfr800x_stack.a` 放在命令行最后。`syscall_gcc.txt` 是闭源库的符号地址表，
缺它会出现一堆 `undefined reference` 到 ROM 函数。

## 5. BLE 协议栈初始化顺序

顺序错会卡在 `ble_stack_init()` 或直接 HardFault：

```c
log_init();                                   /* 先日志，后面才有打印 */
pmu_sub_init();
NVIC_EnableIRQ(PMU_IRQn);
pmu_calibration_start(PMU_CALI_SEL_RCLFOSC, LP_RC_CALIB_CNT);
system_set_clock(SYSTEM_CLOCK_SEL);           /* 5=96MHz，4=48MHz，2=24MHz，1=16MHz */
gap_address_set(&mac, BLE_ADDR_TYPE_PUBLIC);  /* ble_stack_init 之前 */
ble_stack_configure(mesh, conn_num, rx_cnt, rx_size, tx_cnt, tx_size, adv_size, retention, key_offset);
GLOBAL_INT_START();                           /* 初始化期间会有中断进来 */
ble_stack_init();
patch_init();                                 /* 库内符号，需自行 extern */
gap_bond_manager_init(BLE_BONDING_INFO_SAVE_ADDR, BLE_REMOTE_SERVICE_SAVE_ADDR, 8, true);
gap_set_cb_func(app_gap_evt);                 /* 之后才能收 GAP 事件 */
```

`ble_stack_configure()` 的 8 个参数只决定协议栈 buffer 预算，收发共用的那块 RAM 只有
8 KB，连接数 × buffer 数 × 包长超过预算会在运行期踩内存。96 MHz 是厂商量产配置；
48 MHz 也能跑，但部分射频/校准流程按 96 MHz 标定。

## 6. 烧录（本机用串口，不用 J-Link）

**PC 串口烧录（当前唯一可用的方式，本机未装 SEGGER J-Link）**

1. 接线：串口工具 TX→芯片 **PA0**（芯片 RX），RX→芯片 **PA1**（芯片 TX），再接 VBAT、GND。
2. 打开 `FREQCHIP_Download`（`FR201x-U资料打包/4，烧录/` 下 V1.3.9.x 压缩包），芯片型号选
   **FR201x / FR2012**，按芯片 Flash 选擦除空间，加载 `bridge_*.bin`。
3. 选 COM 口 → 打开串口 → 点“打开烧录”进入等待握手；给芯片**上电或复位**即握手成功。
4. 勾“自动重启”则烧完自动运行。开发期建议勾“整片擦除”避免旧 NV/绑定信息干扰。

烧录口复用 PA0/PA1，而键盘模组的数据面正好也改用 UART0（PA0/PA1，复用号 0x04），
所以**烧录时必须断开与 SK32 的连接**；日志走 UART2 TX = PA5（复用号 0x0B），不与烧录口冲突。

**J-Link（备用，需另装软件）**：SWD 在 **PC6 = SWCLK，PC7 = SWO**。把
`FR8000.FLM` 放进 `Keil\ARM\Flash\`（Keil 调试/下载），或放进
`SEGGER\JLink\Devices\Freqchip\` 并在 `JLinkDevices.xml` 加设备声明
（`Core=JLINK_CORE_CORTEX_M3`、`WorkRAMAddr=0x11000000`、`BaseAddr=0x10000000`、
`MaxSize=0x80000`）。J-Flash 打开数据文件时起始地址必须是 `0x10000000`。
两个文件在 `sdk_v2.2/fr8000u-customer/tools/`。

## 7. 读厂商 PDF

中文文件名先 `Copy-Item` 成 ASCII 名，再用 `pypdf`（本机已装 6.18）：

```powershell
python -c "import sys;from pypdf import PdfReader;r=PdfReader(sys.argv[1]);print(len(r.pages));[print('--- page',i+1,'---',r.pages[i].extract_text()) for i in range(min(6,len(r.pages)))]" "ascii-name.pdf"
```

PDF MCP 只接受相对路径，且对中文名解析不稳定，不要直接喂绝对路径。

## 8. 本仓库端口 port/fr2012a

`wireless/bridge_fw/port/fr2012a` 已把 FR2012A 接入“换芯片只换 port/<chip>”的分层：
`bridge_chip_boot/poll` 是 app 层唯一入口，`bridge_fr2012a_sdk.c/.h` 是**全工程唯一**
`#include` 厂商 SDK 头的文件，因此 core 逻辑可在 PC 上跑（`test_host` 用 `sdk_stub.c` 顶替）。

| 要点 | 值 |
| --- | --- |
| 角色入口 | `bridge_fr2012a_boot.c` 提供 `user_main()`，不定义 `main()` |
| 键盘模组 | UART0 = PA0(RX)/PA1(TX)，WAKE = PB2，nRESET = PB3，DBG_TX = PA5(UART2) |
| 接收器 | USB D+/D- = PA4/PA5，LED = PB1，PAIR_KEY = PB0，DBG_TX = PA1 |
| 编译 | `make keyboard CHIP=fr2012a` / `make dongle CHIP=fr2012a` |
| 板级头 | 在 `port/fr2012a/board/{keyboard,dongle}/bridge_board.h`；`-I` 顺序必须排在同名 CH58x 板级头之前 |
| v1 能力边界 | 无 BOOT/OTA 双区、无 BLE 多主机、无私有 2.4G 物理层（2.4G 角色由低延迟 BLE 私有链路 0xFFF0 承载） |

引脚为初版默认值，投板前必须对照 `FR201x-U_GPIO复用功能表` 与 EVB 原理图核对，
详见 `wireless/bridge_fw/docs/pinmap_fr2012a.md`。

## 9. 坑位清单

- **驱动源集合与库的分工变了**：SDK v2.2 的库不再提供 `flash_*`/USB 驱动实现，
  必须随工程编译 `driver_pmu.c`、`driver_gpio.c`、`driver_uart_ex.c`、`driver_flash.c`、
  `co_log.c`、`boot_vectors.c`；接收器另编 SDK 的 `usb_core.c`/`usb_dev.c`。
  不要再沿用旧 SDK「只编 pmu」的源集合。
- **`flash_capacity` 由库定义**（`sys_utisl.o`），工程里重复定义会 multiple definition。
- **中断/睡眠回调要放 RAM**：`ram_code` 段里的代码在 Flash 停振时仍需执行，睡眠前后
  回调（`user_entry_before_sleep_imp` / `user_entry_after_sleep_imp`）必须加
  `__attribute__((section("ram_code")))`。
- **睡眠后外设全掉电**：唤醒要重新初始化 UART/GPIO/定时器，并把未用 GPIO 设成固定
  状态防漏电。
- **连接间隔下限**：SDK v2.2 已导出 `double_rate_init/enable` +
  `disenable_conn_param_check`，桥端口启用后 1.25 ms 可用；
  `evt_time_min_slot_enable` 会引入未导出符号，**不要调用**。
- **boot 串口脚**：PA0/PA1 是 ROM bootloader 的握手口，键盘模组已把它们用作数据面，
  烧录时必须断开 SK32。
- **日志波特率**：`LOG_UART_BAUDRATE_CFG` 单位不是 bps（`1152`=115200，`9216`=921600），
  接串口时按 `115200` 或 `921600` 打开即可。
- **`FR2012A` 是 `FR800x` 家族的一员**：仓库里 `FR800x` / `fr8000u` 都指同一套 SDK 代码；
  旧 `TGK621` 目录已删除，不要再按该路径引用。

## 10. 展开阅读

- `references/sdk-api.md` — 驱动 API 速查：GPIO 复用、UART、keyscan 行列映射、Flash、PMU、BLE
- `references/build-flash.md` — SDK 目录结构、例程 Makefile 改造、新建工程、烧录与 OTA 细节
- `references/project-port.md` — 本仓库 `port/fr2012a` 文件职责、桥协议对接触点、调试方法

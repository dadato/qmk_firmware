# FR800x SDK 驱动 API 速查

头文件在 `components/driver/include/`，BLE 在 `components/ble/include/{gap,gatt}/`。
所有外设在睡眠时掉电，唤醒后必须重新初始化。

## GPIO

```c
typedef struct {          /* driver_gpio.h */
    uint32_t Pin;         /* 1 << n，n = 0..7 */
    uint32_t Mode;        /* GPIO_MODE_INPUT / OUTPUT_PP / AF_PP / EXTI_IT_* */
    uint32_t Pull;        /* GPIO_NOPULL / GPIO_PULLUP / GPIO_PULLDOWN */
    uint32_t Alternate;   /* 复用功能号（GPIO_MODE_AF_PP 时使用） */
} GPIO_InitTypeDef;

void gpio_init(enum_GPIOx_t port, GPIO_InitTypeDef *init);   /* GPIO_A..GPIO_E */
void gpio_set_portpull(enum_GPIOx_t port, uint8_t pin_mask, enum_Pull_t pull);
void gpio_write_pin(enum_GPIOx_t port, uint8_t pin_mask, enum_PinStatus_t val);
void gpio_write_group(enum_GPIOx_t port, uint8_t val);
enum_PinStatus_t gpio_read_pin(enum_GPIOx_t port, uint8_t pin_mask);
uint8_t gpio_read_group(enum_GPIOx_t port);
```

复用分两套，选错会出现“配了但没输出”：

- **CPU 域普通外设**（UART/I2C/SPI/PWM 常规功能）：`system_set_port_mux(port_idx, bit, func)`，
  `port_idx` 是 `0=A,1=B,2=C,3=D`，`func` 是参考手册的复用功能号：
  **UART0 = `0x04`、UART1 = `0x05`、UART2 = `0x0B`**（见参考手册附录 I）。
  注意 `driver/include/driver_uart_ex.h` 只导出 `Uart0/Uart1`，用 UART2 时自行
  `#define Uart2 ((struct_UART_t *)UART2_BASE)`（`driver_enhance` 版才有该句柄）。
- **PMU/低功耗域**（唤醒、keyscan 行列）：`pmu_set_pin_to_PMU()` /
  `pmu_set_pin_to_CPU()` + `pmu_set_pin_mux(port, bit, PMU_PIN_FUNC_GPIO|PWM|KEYSCAN)`。
  这套只有 3 个功能可选，别拿它配 UART。

EXTI 线号固定：`PA0..PA7 = LINE0..7`，`PB = LINE8..15`，`PC = 16..23`，
`PD = 24..31`，`PE0..PE3 = 32..35`。使能后用 `exti_interrupt_enable()`，
`exti_clear_LineStatus()` 清挂起，滤波器 `exti_set_Filter(line, div, cnt)`。

## UART

```c
/* 简单方式：只要波特率，无中断 */
uart_init(Uart0, 115200);
uart_putc_noint(Uart0, 'x');
uart_putc_noint_no_wait(Uart0, 'x');
uart_write(Uart0, buf, len);
uart_read(Uart0, buf, len);

/* 完整方式：FIFO / 中断 / DMA */
UART_HandleTypeDef h = {0};
h.UARTx            = Uart0;           /* Uart0 / Uart1 / Uart2(UART2_BASE) */
h.Init.BaudRate    = 921600;
h.Init.DataLength  = UART_DATA_LENGTH_8BIT;
h.Init.StopBits    = UART_STOPBITS_1;
h.Init.Parity      = UART_PARITY_NONE;
h.Init.FIFO_Mode   = UART_FIFO_ENABLE;
uart_init_ex(&h);
h.RxCpltCallback = on_rx;             /* uart_receive_IT 完成后回调 */
__UART_INT_RX_ENABLE(Uart0);
NVIC_EnableIRQ(UART0_IRQn);
uart_receive_IT(&h, buf, len);
```

FIFO 状态宏（`driver_uart_ex.h`）：`__UART_IS_TxFIFO_FULL(x)`、
`__UART_IS_TxFIFO_EMPTY(x)`、`__UART_IS_RxFIFO_EMPTY(x)`、`__UART_RxFIFO_Reset(x)`。

注意 **PA0/PA1 是 ROM bootloader 的串口烧录口**（PA0=芯片 RX，PA1=芯片 TX），
这两个脚最好保留可烧录能力。日志默认走 UART0（`app_config.h` 的
`LOG_OUTPUT_SEL`，`LOG_UART_BAUDRATE_CFG` 是分频值不是 bps：`1152`=115200，
`9216`=921600）。

## KeyScan（矩阵键盘）

```c
str_KeyScanParam_t p = {0};           /* driver_keyscan.h */
p.RowSelect_Port = ROW_PORT_D;        /* 行只能选同一端口的连续 8 位 */
p.RowSelect_Pin  = 0xFF;              /* bit n = 第 n 行 */
p.ColSelect_Pin_GroupA = 0xFFFFD;     /* bit n = 第 n 列（见下映射） */
p.ScanInterval  = 0xF;
p.FilterValue   = 0x05;               /* 4 bit 去抖计数 */
keyscan_init(p);
NVIC_EnableIRQ(PMU_IRQn);             /* keyscan 中断挂在 PMU 上 */
```

列号 → 引脚固定映射（GroupA，`ColSelect_Pin_GroupA`）：

| 列号 | 0..7 | 8..15 | 16..19 |
| --- | --- | --- | --- |
| 引脚 | PA0..PA7 | PB0..PB7 | PC0..PC3 |

GroupB（`ColSelect_Pin_GroupB`，bit0..11）：`PC4..PC7`（bit0..3）、`PD0..PD7`（bit4..11）。
两组可混用，但同一列不能重复选。

读键值：中断里 `pmu_keyscan_isr()` → 先 `keyscan_IRQHandler()`（清 VAL 有效标志，
内部会 delay 约 30 µs），再 `keyscan_ReadKeyValue(uint32_t kv[5])`。

**位布局（官方例程没写，实测/寄存器推导）**：`VAL_00..VAL_13` 共 20 个字节，
**每列一字节、bit j = 第 j 行**。驱动按 32 位成对读，因此：

```c
/* col = 0..19, row = 0..7 */
bool pressed = (kv[col >> 2] >> (((col & 3) * 8) + row)) & 1u;
```

行线内部上拉，键按下把列拉低，所以读到的位是「按下=1」还是「=0」取决于
`PMU_KEYSCAN_CTRL` 的极性配置，首次移植时先用单键打印 `kv[]` 确认，不要凭猜写矩阵。

## Flash（片内 512 KB，XIP 基址 0x10000000）

```c
flash_init_controller(FLASH_RD_TYPE_QUAD, FLASH_WR_TYPE_SINGLE);  /* 或 flash_init() */
flash_erase(offset, size);                    /* offset 相对 0x10000000，按 4KB 扇区 */
flash_write(offset, len, buf);
flash_read(offset, len, buf);
uint32_t id = flash_read_id();
```

- `offset` 是**偏移**不是绝对地址；写 `0x32000` 就是写 `0x10032000`。
- 擦除粒度 4 KB；跨扇区要自己拆。擦写期间 CPU 从 Flash 取指会停，`ram_code` 里的
  代码不受影响。
- 保护：`flash_protect_enable/disable(wr_mode)`；低功耗：`flash_enter/exit_deep_sleep()`。
- OTA 的 A/B 双区与固件信息区用同一套 API 直接写，见 `build-flash.md`。

## 系统 / 时钟 / 低功耗

```c
system_set_clock(5);          /* 1=16M 2=24M 4=48M 5=96M 6=64M 7=128M */
system_get_clock();
system_sleep_enable();        /* 只是允许，是否真睡由协议栈判断 */
system_sleep_disable();
uint32_t ms = system_get_curr_time();     /* 上电毫秒，约 83886079 回绕 */
pmu_port_wakeup_func_set(GPIO_PORT_A, 0x01);   /* PA0 唤醒 */
pmu_set_pin_pull(GPIO_PORT_A, 0x01, GPIO_PULLUP);
```

睡眠回调必须放 RAM 段，否则 Flash 停振后取指失败：

```c
__attribute__((section("ram_code"))) void user_entry_before_sleep_imp(void);
__attribute__((section("ram_code"))) void user_entry_after_sleep_imp(void);
```

前者里停校准、把 GPIO 设成固定电平防漏电；后者重新 `log_init()`、重开 PMU 中断、
重启 RC 校准、重新初始化 UART/定时器等。

电源相关：`pmu_enable_charge(cur, term_vol, en)`、`pmu_battery_full_monitor_en()`、
`pmu_charging_monitor_en()`、`pmu_buck_mode_enable()`、`pmu_shutdown()`、
`lvd_threshold()` + `pmu_lvd_en()`。

## BLE 常用入口

```c
gap_address_set(&mac, BLE_ADDR_TYPE_PUBLIC);      /* ble_stack_init 之前 */
ble_stack_configure(mesh, conns, rx_cnt, rx_size, tx_cnt, tx_size, adv_size,
                    retention_ram, key_offset);
ble_stack_init();
patch_init();                                     /* 库内符号，自行 extern */
gap_bond_manager_init(bond_addr, remote_svc_addr, max_bond, true);
gap_set_cb_func(app_gap_evt);
gap_dev_name_set("FR8000", 6);
gap_get_dev_appearance() / gap_set_dev_appearance();

gap_adv_param_t ap = {0};  gap_set_advertising_param(&ap);
gap_set_advertising_data(buf, len);
gap_set_advertising_rsp_data(buf, len);
gap_start_advertising(0);  gap_stop_advertising();

gap_conn_phy_update(conidx, ...);   /* LE 2M 提速 */
system_set_tx_power(RF_TX_POWER_POS_4dBm);
```

GAP 事件类型见 `gap_api.h` 的 `gap_event_t`：`GAP_EVT_ADV_REPORT`、
`GAP_EVT_MASTER_CONNECT`、`GAP_EVT_SLAVE_CONNECT`、`GAP_EVT_ALL_SVC_ADDED`、
`GAP_EVT_DISCONNECT` 等。GATT 服务端用属性表注册，参考
`components/ble/profiles/` 下的 `ble_hid`、`ble_batt`、`ble_dev_info`、`ble_ota`。

日志：`LOG_I(tag, fmt, ...)` / `LOG_D` / `LOG_E`（`co_log.h`），依赖 `app_config.h`
里的 `LOG_ENABLE` 与 `LOG_OUTPUT_SEL`；`LOG_USE_SIMPLIFIED_PRINTF` 可避免拖入 newlib
的完整 printf。

## 头文件包含顺序

厂商例程与桥工程的顺序一致：`plf.h` → `driver_system.h` / `driver_pmu.h` /
`driver_gpio.h` / `driver_uart_ex.h` → `ble_stack.h` → `gap_api.h` →
`app_config.h`。`app_config.h` 决定时钟、日志、Flash 分区和协议栈 buffer，
必须在调用 `ble_stack_configure()` 的翻译单元里于协议栈头之后被包含，
保证 `BLE_STACK_*` 宏先于使用处展开成你的值。

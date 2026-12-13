# FR800x SDK 目录、构建与烧录

## 1. SDK 结构

```
fr8000u-customer/                 (仓库内: wireless/vendor/FREQCHIP/sdk_v2.2/fr8000u-customer)
├── components/
│   ├── driver/                   外设源码 + include/ 头文件 + drv_common/
│   ├── driver_enhance/           FR8000U 增强包（只有 sdk_v2.2 有：adc_pro/rgb/wdt_plus/...）
│   ├── ble/
│   │   ├── include/{gap,gatt,mesh}/   GAP/GATT 头
│   │   ├── library/libfr800x_stack.a  闭源 host+OSAL，Cortex-M3 目标文件
│   │   ├── library/syscall_gcc.txt    ROM 符号地址表（必须作为第二个 -T）
│   │   ├── library/fr8000_stack.lib   Keil/armcc 版
│   │   └── profiles/                  ble_hid / ble_batt / ble_dev_info / ble_ota 源码
│   ├── modules/                  os / platform(cmsis) / common(co_log) / sys / freertos
│   └── toolchain/
│       ├── gcc/{boot_vectors.c, ldscript.ld}
│       └── armcc/fr800x.sct
├── examples/none_evm/
│   ├── ble_hid_kbd_mice/         HID 键盘鼠标（最接近本项目）
│   ├── ble_AT/                   串口 AT 指令（带 gcc/Makefile，可参照）
│   ├── ble_simple_peripheral/    外设例程（app_config 从这抄）
│   ├── ble_simple_central/       主机例程
│   ├── ble_freertos_demo/ ble_RT-thread_demo/
│   └── peripheral_demo/{gpio,uart,keyscan,flash,adc,i2c,spi,pwm,dma,timer,usb_*}/...
├── docs/                         用户手册 / Specification / 使用说明
└── tools/{FR8000.FLM, JLinkDevices.xml}
```

每个例程三件套：`code/`（业务源码 + `app_config.h`）、`proj/`（Keil `.uvproj`）、
`gcc/`（Makefile，部分例程自带 .hex/.map）。

## 2. 例程 Makefile 解剖（`examples/none_evm/ble_AT/gcc/Makefile`）

```make
TOP_DIR := ../../../..          # 相对 gcc/ 到 SDK 根
PROJECT_DIR := ../code
TOOLCHAIN := arm-none-eabi
LD   := $(TOP_DIR)/components/toolchain/gcc/ldscript.ld
LD_C := $(TOP_DIR)/components/ble/library/syscall_gcc.txt
LIB  := $(TOP_DIR)/components/ble/library/libfr800x_stack.a
CFLAGS += -mcpu=cortex-m3 -mthumb -O3 -ffunction-sections -fdata-sections -std=gnu11
LDFLAGS += -mcpu=cortex-m3 -mthumb -Xlinker --gc-sections --specs=nosys.specs
$(CC) $(LDFLAGS) -T $(LD) -T $(LD_C) -Wl,-Map,"$(PROJECT_NAME).map" \
      -o $(PROJECT_NAME).elf $(OBJS) $(LIB)
$(OBJCOPY) -O binary -S ...bin ; $(OBJCOPY) -O ihex ...hex ; $(OBJDUMP) -D ...dis
```

新建工程的改动点只有四处：`PROJECT_NAME`、`SRC_FILES`、`INC_PATH`、`TOP_DIR` 深度。
链接命令里 **`-T ldscript.ld -T syscall_gcc.txt` 的顺序不能反，`$(LIB)` 必须最后**。

`SRC_FILES` 的取舍原则：`driver_pmu.c`、`driver_gpio.c`、`driver_uart_ex.c`、
`driver_flash.c`、`boot_vectors.c`、`co_log.c` 由你自己编；
**不要**再编 `driver_system.c` 之类已在库里的实现，否则 `multiple definition`
（`flash_capacity` 由库里的 `sys_utisl.o` 定义，工程里不要再定义）。
桥工程（`port/fr2012a/port.mk`）编全这 6 个，接收器再编 SDK 的 `usb_core.c`/`usb_dev.c`。

## 3. 链接脚本与内存

厂商 `ldscript.ld`：

```
FLASH   (rx)  : ORIGIN = 0x10000000, LENGTH = 256K
RST_MEM (xrw) : ORIGIN = 0x11000000, LENGTH = 0x100
RAM     (xrw) : ORIGIN = 0x11001000, LENGTH = 0xD000
```

特殊段：`.jump_table`（镜像类型/大小/栈顶）、`.isr_vector`（`>RST_MEM AT>FLASH`，
启动时拷到 `0x11000000` 并设 `VTOR`）、`.critical_regions`（`ram_code`，同时放启动
代码与中断服务）、`.inits`（`.data/.bss` 初始化数组）、`.user_heap_section`（0x400）。

桥工程 `port/fr2012a/ld/app.ld` 把 RAM 收到 `0xB000`，因为闭源栈的
`__initial_sp = 0x1100C000`，应用越过这条线会在中断进栈时踩栈。

## 4. 烧录

### 4.1 PC 串口（开发与量产都用这个）

工具：`wireless/vendor/FREQCHIP/FR201x-U资料打包/4，烧录/FreqChip_Download V1.3.9.3.zip`。
流程：

1. 接线 `TX→PA0`、`RX→PA1`、`VCC→VBAT`、`GND`（只接 TX/RX 也可以，靠给芯片重新上电触发握手）。
2. 选芯片型号（FR309X/FR509X 统一选 FR30XX；FR201x 选 FR201x/FR2012），
   右上角下拉框选擦除空间大小。
3. 加载 `*.bin`（FR309X/FR303X 才需要 `_burn.bin`；FR2012 用普通 bin）。
4. 打开串口 → “打开烧录” → 芯片复位/上电 → 显示“已经连接（flash）”。
5. 勾选：自动烧录（或手动点擦除/烧录）、自动重启、必要时整片擦除。

烧录模式来自 ROM bootloader：上电后它先尝试与上位机握手，握手失败才跳 App。
所以**烧不上先查 PA0/PA1 有没有被别的复用功能占掉**。

### 4.2 J-Link

SWD：`PC6 = SWCLK`，`PC7 = SWO`。需要 `tools/FR8000.FLM`：

- Keil：`FR8000.FLM` 放到 `Keil\ARM\Flash\`，Debug 选 J-LINK/J-TRACE Cortex、SW 模式、
  Utilities 勾 Use Debug Driver。
- J-Flash：`SEGGER\JLink\Devices\Freqchip\FR8000.FLM` + `JLinkDevices.xml` 加：

```xml
<Device>
  <ChipInfo Vendor="FreqChip" Name="FR8000" Core="JLINK_CORE_CORTEX_M3"
            WorkRAMAddr="0x11000000" WorkRAMSize="0x4000"/>
  <FlashBankInfo Name="External Flash" BaseAddr="0x10000000" MaxSize="0x80000"
                 Loader="Devices/Freqchip/FR8000.FLM" LoaderType="FLASH_ALGO_TYPE_OPEN"
                 AlwaysPresent="1"/>
</Device>
```

Open data file 的起始地址写 `0x10000000`。本机未安装 SEGGER J-Link，实际请走串口。

## 5. 镜像格式与 OTA

- 编译出的 bin 从 `0x10000000` 起，直接可给 PC 烧录工具。
- 做 OTA 时：镜像尾补 `0xFF` 到 **4 KB 对齐**，再在“固件信息字段”填校验、长度、
  镜像类型等；`jump_table_1.image_size` 报实际镜像大小（桥工程固定 `0x32000`）。
- OTA 双备份：A 区运行、B 区待升级。写入顺序：
  1) 写“B 区固件信息” → 2) 取 A 区结束位置按 4 KB 对齐得 `B_offset` →
  3) 从 `B_offset` 写固件体 → 4) 校验通过后填 `固件存储地址`+`B 区有效标识`+写保护 →
  5) 重启，bootloader 搬运 B→A。
- 掉电安全靠两个“有效标识”与校验位，写入过程中断电只会丢 B 区，A 区仍可启动。

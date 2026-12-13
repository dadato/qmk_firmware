# 本仓库 `port/fr2012a` 集成说明

## 1. 分层位置

```
wireless/bridge_fw/
├── hal/bridge_port.h        芯片无关硬件抽象（core 唯一依赖）
├── core/                    协议 / 会话 / HID / 配置 / 电源 / 模式（与芯片无关）
├── port/fr2012a/            本芯片适配层
│   ├── bridge_chip.h         app 层唯一入口：bridge_chip_boot() / bridge_chip_poll()
│   ├── bridge_fr2012a_boot.c  jump_table + 协议栈初始化 + user_main() 主循环
│   ├── bridge_fr2012a_sdk.c/.h  全工程唯一 #include 厂商 SDK 头的文件
│   ├── bridge_ble_fr2012a.c   BLE 适配（键盘 HOGP 外设 / 接收器 GATT 主机）
│   ├── bridge_gatt_fr2012a.c  私有桥服务 0xFFF0（0xFFF1 写 / 0xFFF2 通知）
│   ├── bridge_usb_fr2012a.c   接收器 USB 复合 HID 封装
│   ├── bridge_port_fr2012a.c  hal/bridge_port.h 全部实现 + 芯片事件桥
│   ├── bridge_vendor_compat.c 厂商示例里的符号（master_write_data/show_reg）
│   ├── board/{keyboard,dongle}/bridge_board.h   板级引脚与角色宏
│   ├── usb/                   本工程复合 HID 描述符 + SET_REPORT 处理（USB 核心栈来自 SDK）
│   ├── hid/                   HOGP HID 服务（SDK 版 + 桥接弱钩子）
│   ├── ld/app.ld              App 链接脚本
│   └── port.mk                工具链 / SDK 源集 / 链接脚本 / 宏
└── app/{main.c,keyboard,dongle}   角色应用与板级工程
```

**移植/换芯片只看 `port/<chip>/`**：新增 `bridge_chip.h`、`bridge_port.h` 的全部
`port_*` 实现、`port.mk`，然后 `make keyboard CHIP=<chip>`。

## 2. 关键设计约束（改动前必读）

1. `bridge_fr2012a_sdk.c` 是**唯一**接触厂商头的文件；`bridge_fr2012a_sdk.h` 只暴露
   纯 C 原语（`sdk_data_uart_write_byte`、`sdk_dbg_uart_write`、`sdk_gpio_write`、
   `sdk_flash_write`…）。
   这样 `test_host/sdk_stub.c` 能顶替 SDK，让 core 在 PC 上真跑。
   加新外设时：先加 `sdk_*` 原语，再由 `bridge_port_fr2012a.c` 映射到 `hal/` 接口。
2. 角色入口是 `user_main()`，不是 `main()`。`CHIP_APP_MAIN` 在 `port.mk` 里指向
   `bridge_fr2012a_boot.c`，所以 `app/main.c` 不参与 fr2012a 构建。
3. 板级头放在 `port/fr2012a/board/$(TARGET)/`，`port.mk` 的 `CHIP_INCS` 必须排在
   `-Iapp/$(TARGET)` 之前，否则会误用 CH58x 的同名 `bridge_board.h`。
4. 输出目录用 `CHIP_OUT_SUFFIX=-fr2012a`，与 CH58x 的 `build/<target>/` 隔离，
   避免两种架构的 `.o` 混链。

## 3. 板级配置

`board/keyboard/bridge_board.h`（纯数据，无 SDK 类型，host 端也能编）：

| 宏 | 默认 | 说明 |
| --- | --- | --- |
| `BRIDGE_PIN_UART_RX_PORT/NUM` | `'A'` / `0` | UART0_RXD，接 SK32 TX |
| `BRIDGE_PIN_UART_TX_PORT/NUM` | `'A'` / `1` | UART0_TXD，接 SK32 RX |
| `BRIDGE_PIN_WAKE_PORT/NUM` | `'B'` / `2` | 输出，高有效 |
| `BRIDGE_PIN_NRESET_PORT/NUM` | `'B'` / `3` | 输入上拉，SK32 控制模组复位 |
| `BRIDGE_PIN_DBG_TX_PORT/NUM` | `'A'` / `5` | UART2_TXD（复用号 0x0B），仅日志 |
| `BRIDGE_DBG_UART` | `2`（键盘）/ `0`（接收器） | 选择调试串口实例 |
| `BRIDGE_BOARD_HAS_USB` | `0`（键盘）/ `1`（接收器） | 决定是否编 USB 栈 |
| `BRIDGE_BOARD_HAS_PAIR_KEY` | `0` | 配对由协议命令触发 |

接收器另有 `BRIDGE_USB_VID/PID`（默认 `0x0194/0x0463`），只是 NV 首次初始化的默认值，
运行期由 `CMD_SET_USB_ID (0x20)` / `CMD_SET_NAME (0x1F)` 改写并重枚举。

**烧录脚冲突**：PA0/PA1 是 ROM 串口烧录口，键盘模组已把它们用作 UART0 数据面，
所以**烧录时必须断开与 SK32 的连接**；调试日志改走 PA5(UART2)，不再占用烧录脚。

## 4. Flash / NV 布局（本工程）

| 偏移 | 用途 |
| --- | --- |
| `0x00000`–`0x3FFFF` | App（链接 256 KB，`jump_table_1.image_size = 0x32000`） |
| `0x7A000` | 桥配置 / 名称（4 KB 扇区读-改-写） |
| `0x7B000` | MAC（首上电由 Flash ID 生成并固化） |
| `0x7D000` / `0x7E000` / `0x7F000` | BLE 绑定信息 / 对端服务表 / 密钥 |

RAM 只用到 `0x11001000 + 0xB000`；SP 由 `jump_table_3.stack_top_address` 指向
`.stack_section` 末尾。

## 5. 构建与验证

```powershell
# 目标固件（本机实测通过）
make keyboard CHIP=fr2012a
make dongle   CHIP=fr2012a

# 主机回归（不接硬件，验证 core + port 逻辑）
make -C test_host test
make -C test_host test DONGLE=1
```

- 产物：`build/keyboard-fr2012a/bridge_keyboard.{elf,hex,bin}`、
  `build/dongle-fr2012a/bridge_dongle.{elf,hex,bin}`。
- 只构建 App，不合并 BOOT：`port.mk` 里 `CHIP_BOOT_*` 全空，v1 没有常驻 BOOT 与
  双区 OTA，`port_fw_*` 返回 `BRIDGE_ERR_UNSUPPORTED`。

## 6. 已知能力边界与替换点

| 能力 | 状态 | 替换点 |
| --- | --- | --- |
| BLE HOGP 直连主机 | 支持（8B 键盘 / 2B 多媒体 / 4B 鼠标） | `hid/hid_service.c` |
| 2.4G 低延迟链路 | 用 BLE 私有服务 0xFFF0 承载，非厂商 RF_PHY | `bridge_ble_fr2012a.c` + `bridge_gatt_fr2012a.c` |
| 连接间隔 1.25 ms | 支持（SDK v2.2 导出 double rate 接口） | `bridge_fr2012a_sdk.c` 的 `sdk_rf_fast_response_enable()` |
| BLE 多主机 | 未实现 | `port_ble_slots` / `port_radio_connect_profile` |
| 2.4G 定频/诊断 | 返回 UNSUPPORTED | `port_radio_test_mode` / `port_radio_diag` |
| 模组 OTA / 常驻 BOOT | v1 不做 | `port_fw_*` + `port.mk` 的 `CHIP_BOOT_*` |
| 休眠 | v1 常醒（`system_sleep_disable()`） | `sdk_sleep_disable` 与 `bridge_power` 策略 |

若厂商提供 RF_PHY / 私有 2.4G 库，只改上面两个文件；`core/`、`hal/`、`app/` 不动。

## 7. 调试手法

1. **串口日志**：`BRIDGE_BOARD_LOG_LEVEL=4`，键盘 UART2 TX = PA5、接收器 UART0 TX = PA1，
   波特率看 `app_config.h` 的 `LOG_UART_BAUDRATE_CFG`（`9216` = 921600）。
   接 USB-TTL 到对应 TX + GND 即可；不要把键盘日志改回 PA0/PA1（数据面）。
2. **先确认跑到哪一步**：`bridge_chip_boot()` 末尾有 `LOG_I(BRIDGE_MOD_BOOT, "fr2012a up ...")`，
   没打出来说明卡在时钟/协议栈初始化；打出来但没广播，查 `bridge_fr_ble_init()`。
3. **蓝牙侧**：用 `tools/ble_scan.ps1` / `ble_probe.ps1` 扫广播、验证 RID 与 HID 服务。
4. **协议侧**：`tools/sk32sim/` 可在 PC 上模拟 SK32 走串口桥协议，不接键盘也能测模组。
5. **HardFault**：先看 `jump_table_3.stack_top_address` 是否指向 `.stack_section` 末尾、
   RAM 是否越过 `0x1100C000`、`ram_code` 回调是否漏了段属性。

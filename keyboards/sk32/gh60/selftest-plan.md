# GH60 无人值守自动化测试方案

适用范围：`sk32/gh60`（SK32F077xB，128 KB Flash / 10 KB SRAM，三模键盘）。

测试方式基于**测试专用固件 + SWD 测试邮箱 + H2 调试日志 + HID 报告观测**，不依赖人工按键。测试固件包含：

- `selftest_wireless`（`GH60_TEST_MODE=1`）：无线测试模式，固件逻辑强制视为 USB 未连接。
- `selftest_trimode`（`GH60_TEST_MODE=2`）：三模测试模式，保留完整 USB/无线逻辑，只叠加邮箱覆盖。

配套脚本按本文档实现后，可在无人值守条件下自动完成烧录校验、测试、统计、报告与失败恢复。

---

## 1. 测试环境

### 1.1 硬件与接线

| 设备 | 连接 | 说明 |
|---|---|---|
| GH60 测试板 | USB 接 PC 或 5 V 电源 | USB 模式测试必须接 PC；无线测试可用纯供电 |
| DAPLink（CMSIS-DAP） | SWDIO=PA13、SWCLK=PA14、GND、参考电压 | **GH60 烧录与 SWD 邮箱读写统一走 DAPLink**；不要用 ST-Link 连 GH60 |
| USB-TTL 串口 | GH60 H2（PD5，USART2_TX）→ 串口 RX，GND 共地 | 921600 8N1、3.3 V TTL；仅需单向监听 |
| 2.4G Dongle | USB 接 PC | 需预先与键盘完成 2.4G 配对；HID 观测走 Dongle |
| BLE 主机 | PC 系统蓝牙 | 需预先人工配对并保持活动连接；纯自动配对不可靠 |
| F4 测试工具（可选） | PB15→PC1(VBUS_CHECK)、DAC1 PA4→PC0(电池 ADC 分压节点)、矩阵 20 线 | 仅在需要绕过邮箱模拟 VBUS/DAC 电池或验证物理矩阵/KBCU 时接入；邮箱方案可不接 |

注意：

- DAPLink 的 VID/PID 实测为 `0xC251:0xF001`，必须在 OpenOCD 中指定 HID 后端：
  `-c "adapter driver cmsis-dap" -c "cmsis_dap_backend hid" -c "transport select swd"`，否则会误选 CDC 接口。
- H2 日志为 921600 8N1、非阻塞 16 B 分段发送，高负载下可能丢整行；只有低频事件（`[batt]`/`[pwr]`/`[usb]`/`[wl]`/`[key]`）可做强断言，按键核对以 HID 报告为准。
- 所有测试固件默认开启 `GH60_LOG_ENABLE`（H2 日志），RAM 占用已通过向量区/Flash 页/WB 库优化腾出余量。

### 1.2 软件环境

| 项 | 要求 |
|---|---|
| 构建 | Windows + MSYS2 MINGW64；`qmk` CLI；ChibiStudio ARM GCC 11.3.1（见 `sk32-qmk-debug` 技能） |
| Python | 3.11+；`pyocd`（或 CMSIS-DAP 内存读写实现）、`hidapi`、`pyserial`、`tqdm`、`pytest`（可选） |
| 固件符号 | 每次构建后从 ELF 解析 `gh60_test_mb` 地址，禁止硬编码 |
| 设备占用 | 测试期间关闭 VIA、QMK Toolbox、串口助手、网页服务等占用 HID/COM 的程序 |

### 1.3 设备识别

| 链路 | VID:PID | 观测方式 |
|---|---|---|
| GH60 有线 USB | `0x3A27:0xFFC0` | `hidapi` 读 HID 输入报告（与无线统一身份） |
| 2.4G Dongle | `0x3A27:0xFFC0` | `hidapi` 读 HID 输入报告（有线与 Dongle 同时在线时按接口/路径区分） |
| BLE | 预配对后系统 HID 设备 | `hidapi` 枚举或系统键盘事件观测（需预先人工配对） |
| H2 日志 | USB-TTL COM 口 | `pyserial` 按行读取，匹配 `[ms] ...` |

---

## 2. 测试固件与烧录

### 2.1 构建

```bash
# 三模测试模式（用于 USB / 模拟插拔 / 睡眠唤醒 / 电量 等全部逻辑测试）
qmk compile -kb sk32/gh60 -km selftest_trimode
# 无线测试模式（强制 USB 不在位，不受真实 USB 影响）
qmk compile -kb sk32/gh60 -km selftest_wireless
```

产物：

- `.build/sk32_gh60_selftest_trimode.bin` / `.elf`
- `.build/sk32_gh60_selftest_wireless.bin` / `.elf`
- 同时会复制到仓库根目录同名 `.bin/.hex`（`.gitignore` 忽略）

关键编译配置（测试固件继承 GH60 rules）：

- `GH60_TEST_MODE=1/2`、`VIA_ENABLE=yes`、`GH60_LOG_ENABLE`
- `WB_MAX_PAYLOAD=36`、`WB_DIAG_STATS=0`（如需 SWD 诊断计数，可临时 `-e WB_DIAG_STATS=1` 重编）
- `WEAR_LEVELING_BACKING_SIZE=1536` / `LOGICAL_SIZE=768`，Flash 擦除页 512 B（`FLASH->ECR=0`）
- 10 KB SRAM：`via` 版 heap 余量约 1 KB，测试固件（含日志）约 600 B

### 2.2 烧录（DAPLink + OpenOCD）

先确认当前硬件布局：

- **带 11 KB IAP/DFU bootloader 布局**（默认 `SK32_BOOT=iap`，App 链接在 `0x08002C00`）：
  ```powershell
  openocd -s C:/ChibiStudio/tools/openocd/scripts `
    -c "adapter driver cmsis-dap" -c "cmsis_dap_backend hid" -c "transport select swd" `
    -f target/stm32f0x.cfg -c "init" -c "halt" `
    -c "program .build/sk32_gh60_selftest_trimode.bin 0x08002C00 verify" `
    -c "reset run" -c "shutdown"
  ```
- **无 bootloader（noboot）布局**：先用 `qmk compile -kb sk32/gh60 -km selftest_trimode -e SK32_BOOT=noboot` 重新链接，再烧到 `0x08000000`：
  ```powershell
  ... -c "program .build/sk32_gh60_selftest_trimode.bin 0x08000000 verify" ...
  ```

烧录后校验：

1. 从 ELF 取邮箱地址：
   `arm-none-eabi-nm .build/sk32_gh60_selftest_trimode.elf | findstr gh60_test_mb`
2. SWD 读 `addr+4`（`mode` 字段）应等于 `2`（或无线版 `1`）；
3. H2 串口应出现 `[test] mode=2`（或 `mode=1`）以及 `[boot] GH60 ...`。

### 2.3 测试邮箱（`gh60_test_mb`）

48 字节、全 32 位对齐，任何字段写入前必须先写 `magic = 0x47485431`（"GHT1"）；写 `magic=0` 或其它值即全部覆盖失效。

| 偏移 | 字段 | 说明 |
|---:|---|---|
| 0 | `magic` | `0x47485431` 生效；其它值 = 无覆盖 |
| 4 | `mode` | 固件启动写入 1（无线测试）/ 2（三模测试），只读确认 |
| 8 | `adc_ctrl` | bit0=覆盖电池 ADC raw；bit1=覆盖 VREFINT raw |
| 12 | `battery_raw` | PC0 电池 ADC 12 bit 原始值 0..4095 |
| 16 | `vref_raw` | VREFINT ADC 12 bit 原始值；0 会被固件判为无效样本 |
| 20 | `vbus_ctrl` | bit0=VBUS 值（1=在位）；bit1=覆盖使能 |
| 24 | `charge_ctrl` | bit0=charging 值（1=充电中）；bit1=覆盖使能 |
| 28..47 | `keys[0..4]` | 行位图：`bit n = 矩阵列 n`，置位=按住；每行 32 位 |

基本操作：

- 按键：写 `keys[row] |= (1<<col)` 按下，写 0 松开；一次可同时置多位实现组合键。
- 电池覆盖：`adc_ctrl=0b11`，`vref_raw = 出厂校准值`（`*(uint16_t*)0x1FFFF7BA`，SWD 读取），`battery_raw` 按目标电压换算；`adc_ctrl=0` 恢复真实 ADC。
- VBUS/充电：`vbus_ctrl=0b10/0b11` 表示强制无/有 VBUS；`charge_ctrl=0b10/0b11` 表示强制未充电/充电中；写 0 关闭覆盖。
- 清理：物理按键 `keys` 清零，控制位清 0；建议每用例前/后都做一次“邮箱清空 + 等待 HID 报告为空”。

电池折算公式（固件 `battery_sample()`）：

```text
vdda    = 5000 * calibration / reference   (calibration 读 0x1FFFF7BA)
voltage = raw * vdda * 1510 / (4095 * 510)  (mV，电池侧电压)
valid: vdda 2000..5500 mV 且 voltage 2500..4500 mV
filtered = (3*filtered + voltage) / 4      (EMA，采样周期 1 s)
```

推荐设置 `vref_raw = calibration`，使 `vdda` 固定按 5000 mV 计算：`battery_raw ≈ Vbat_mV / 3.615`。

| 模拟电池 | `battery_raw` | 说明 |
|---|---:|---|
| 4200 mV | 1162 | 满电 |
| 4000 mV | 1106 | 较高 |
| 3750 mV | 1037 | 约 80% |
| 3700 mV | 1023 | 约 70% |
| 3500 mV | 968 | 低电阈值附近 |
| 3350 mV | 927 | 低电锁定阈值（`<3350` 连续 3 次） |
| 3300 mV | 913 | 锁定区 |
| 3000 mV | 830 | 严重低电 |
| 2500 mV | 692 | 下限 |

> 注意：过滤初值为首次样本直接赋值，之后按 3/4 惯性收敛；测试脚本切换电压后要留足收敛时间（建议 ≥8 个采样周期，约 8–10 s），或在序列中按单向变化设计。

---

## 3. 自动化架构与无人值守要求

### 3.1 脚本分层（建议目录 `keyboards/sk32/gh60/tools/selftest/`）

| 模块 | 职责 |
|---|---|
| `config.py` | YAML/JSON 配置：DAPLink 序列号、H2 COM 口、HID VID/PID、ELF 路径、邮箱符号名、超时、重试次数、套件开关 |
| `swd.py` | CMSIS-DAP/pyOCD 连接；32 位 RAM 读写、`reset`；自动解析 ELF 中的 `gh60_test_mb` 地址；STOP 期间写入重试 |
| `mailbox.py` | 邮箱字段封装：`magic_on/off`、`press(row,col)`、`release_all()`、`combo(cells)`、`set_battery(raw, vref)`、`set_vbus(val, override)`、`set_charge(val, override)`、`wait_mode(expected)` |
| `hidlink.py` | `hidapi` 打开/重连指定 VID:PID；解析 8 字节 Boot 键盘报告和 NKRO 位图报告；事件回调 + 队列 |
| `h2log.py` | 串口守护线程、按行解析 `[ms] 内容`、正则等待（带超时）、日志落盘 |
| `cases.py` | 用例集，返回 PASS/FAIL/SKIP 及证据 |
| `runner.py` | 调度、前置检查、用例隔离、失败恢复、超时看门狗、进度条、报告输出 |

### 3.2 用例隔离与恢复（保证无人值守）

每个用例执行前后必须执行统一模板：

```text
1. 清空邮箱（magic=0；keys 全 0；vbus/charge/adc_ctrl=0）
2. 若用例要求复位：DAPLink reset → 等待 H2 `[test] mode=`/`[boot]` 行 → 读 mode 确认
3. 等待 HID 报告进入“全释放”稳定态（无按键）
4. 执行步骤与断言（带超时）
5. 无论成功失败：清空邮箱、释放所有按键、恢复控制覆盖、消费残留 HID/日志
6. 失败时：最多重试当前用例 1 次；重连 HID/串口/SWD；记录原始日志片段
```

特殊情形处理：

- **STOP 深睡期间 SWD 掉线/超时**：`sk32_lowpower_stop_enter()` 已写 `DBGMCU->CR |= DBG_STOP`，CPU 每 10 ms 由 TIM6 唤醒一次；SWD 写失败时脚本按 20–50 ms 间隔重试，连续失败则重新打开 DAPLink 会话；H2 UART 在 STOP 期间可能停发属正常，靠唤醒后的日志判定。
- **DAPLink/探针卡死**：先结束占用进程（`openocd.exe` 等），重新枚举/重插 DAPLink，再重连；记录环境错误并尝试恢复，超过重试上限退出码 2。
- **HID 设备消失/重枚举**：USB 模式切回无线后 HID 路径/接口会变化（三路统一 `3A27:FFC0`，USB 与 Dongle 同时在线时按接口/路径区分），`hidlink` 按当前用例期望的 HID 接口重新打开，必要时轮询等待 ≤5 s。
- **日志行丢弃**：不要求逐行完整；关键状态使用“重复检查 + 超时”或 HID 结果断言。
- **EEPROM 变更**：VIA/清空用例会改变 EEPROM（当前逻辑 768 B，450+150 B 动态键位），测试前记录/或接受恢复默认；建议把会改 EEPROM 的用例放在套件末尾并统一清理。

### 3.3 运行入口与报告

```text
python -m selftest.runner --profile trimode --suite all \
  --elf .build/sk32_gh60_selftest_trimode.elf \
  --port COMx --hid 3A27:FFC0 --dongle 3A27:FFC0 \
  --report reports/trimode-YYYYmmdd-HHMMSS.json --junit reports/...xml
```

- 进度显示：用例级进度条 + 压测采样进度条（`tqdm`）。
- 报告 JSON：环境信息、固件 ELF 哈希/构建时间、邮箱地址、每个 case 的 `id/status/duration/expected/observed/retries/evidence`、延迟统计、丢包统计。
- 退出码：`0`=全部 PASS/SKIP；`1`=存在 FAIL；`2`=环境/连接错误；`3`=被中断。
- 控制台与 `runner.log` 同步输出，失败自动保留 H2 原始日志与 HID 事件流水。

---

## 4. 测试用例

标记：**M2**=`selftest_trimode`，**M1**=`selftest_wireless`，**通用**=两模式均适用。

### 4.1 环境与启动自检

| ID | 模式 | 步骤 | 预期/断言 |
|---|---|---|---|
| ENV-01 | 通用 | 连接 DAPLink、打开 H2、解析 ELF 邮箱地址；清邮箱并读 `magic/mode` | `mode` == 期望（2/1）；SWD 可读写；串口无错误 |
| ENV-02 | 通用 | 烧录后复位；抓取 H2 启动日志 | 出现 `[test] mode=2/1` 与 `[boot] GH60 ...`；无异常重启循环 |
| ENV-03 | 通用 | 在邮箱清空时读取 `keys` 并观察 HID 5 s | 无任何按键报告（无卡键/幽灵键） |
| ENV-04 | 通用 | 依次读写邮箱所有字段（magic 关/开、翻转各控位），由固件行为/回读验证 | 字段无越界/错位；`magic=0` 后覆盖全部失效 |

### 4.2 按键注入与矩阵功能（邮箱键位图）

所有用例通过 `keys[5]` 位图注入，走真实 `raw_matrix → debounce → keymap → HID/无线` 路径；脚本从 `keyboard.json`/keymap 生成 `(row,col) → HID usage` 期望表。

| ID | 模式 | 步骤 | 预期/断言 |
|---|---|---|---|
| KEY-01 | 通用 | 对 `LAYOUT_60_ansi` 全部 61 个按键位逐个：置位 → 等 HID → 清零 → 等释放 | 每次仅出现期望 HID usage；无额外键；按下/释放各 1 次 |
| KEY-02 | 通用 | 对矩阵中未使用位（如 `(0,13),(1,1),(2,1),(3,0),(3,12),(3,14),(4,2)` 等）逐个置位 100 ms | HID 一直为空，无幽灵键 |
| KEY-03 | 通用 | 同列/同行组合键：同时置 `(0,0)+(1,0)`（Esc+Tab）、`(0,0)+(0,1)+(0,2)` 等 | HID 同时包含全部期望键，松开全部释放 |
| KEY-04 | 通用 | 随机 6/8/12 键组合（覆盖全部 5 行 15 列），持续 100 ms 后释放 | NKRO 报告/6KRO 报告与置位集合一致，无丢键/错键 |
| KEY-05 | 通用 | 长按：单键置位 2 s；观察 HID 与 OS 重复行为 | 按下只报一次按下，不重复发 down；松开报 release |
| KEY-06 | 通用 | 快速交替按下/释放（脉宽 2/5/10/20/50 ms）100 次 | 每次合法事件无丢失/错序；不出现释放态丢 release 或粘键 |
| KEY-07 | 通用 | 连续随机混合键序列 1000 次（不同键/组合/间隔） | 按发送序列逐事件比对，期望零丢失零重复（记录延迟统计） |

> 说明：测试固件注入发生在 `matrix_scan_custom()` 的 `raw_matrix` 之前，不经过 KBCU 硬件扫描与物理行列线；物理矩阵/焊接/KBCU 扫描由 F4 接线方案另行验证。

### 4.3 键位层与 FN 功能键

| ID | 模式 | 步骤 | 预期/断言 |
|---|---|---|---|
| LAY-01 | 通用 | 单独置位 `MO(_FN)=(4,13)`，再加 `(0,1)`（Base=1）观察 100 ms | 输出 `F1`（FN 层），Base 层 1 不触发；松开 FN 后再按 `(0,1)` 输出 `1` |
| LAY-02 | 通用 | 依次用邮箱触发 FN 层无害键：`(1,7)`=MPRV、`(1,8)`=MPLY、`(1,9)`=MNXT、`(1,10)`=MUTE、`(2,9)`=Home、`(2,11)`=End、`(1,3)`=Up、`(2,2)`=Left、`(2,3)`=Down、`(2,4)`=Right | HID/Consumer/System 报告符合预期；FN 层映射正确 |
| LAY-03 | 通用 | 按住 FN，长按 ≥3s 按 `(1,5)`（WB_KC_2G4，R 键）或 `(2,12)`（WB_KC_BLE，`'` 键） | 短按仅 `[key] hold start` 不切模式；长按 3s 后 H2 日志出现 `[key] mode 2G4` / `[key] mode BLE`；无线模式下允许切换，USB 模式下被屏蔽（见 USB 用例） |
| LAY-04 | M2 无线 | 短按 `WB_PROFILE_1/2/3`（`(3,2)/(3,3)/(3,4)` = Z/X/C）或 `WB_KC_BLE`/`WB_KC_2G4`/`WB_PAIR`/`GH60_FACTORY_RESET` 不触发；长按 ≥3s 触发 | H2 日志：短按仅 `[key] hold start`（恢复出厂为 `[key] factory-reset hold start`）；长按 3s 后出现对应 `[key] profile N / mode BLE / mode 2G4 / pair / factory reset armed`，恢复出厂随后依次出现 `clear BLE slot 1/2/3` 与 `factory reset done`；`(3,10)/(3,11)`（`.`、`/`）已透明 |

> 恢复出厂设置在 `(0,0)`（FN+Esc）长按 3s 触发，会清 BLE 三槽绑定与主控 EEPROM（键位/灯光全部回默认），不在常规套件自动触发；EEPROM 用例单独管理。`QK_BOOT` 组合已从键位删除，进 Bootloader 只能按住 Esc 上电（Bootmagic）。

### 4.4 VIA 与 EEPROM（512 B Flash 页 / 768 B 逻辑容量验证）

| ID | 模式 | 步骤 | 预期/断言 |
|---|---|---|---|
| VIA-01 | M2 USB | 通过 raw HID（usage page `0xFF60`, usage `0x61`）按 VIA 协议读协议版本 | 回复版本号合法、无超时（命令字见 `quantum/via.h`） |
| VIA-02 | M2 USB | 读动态键位表一个键值 → 改成另一个合法键码 → 回读 → 复位键盘 → 再次读 | 写入后立即回读一致；复位后仍保留（验证 512 B 页磨损均衡持久化） |
| VIA-03 | M2 USB | 恢复原键值并回读；必要时长按 `FN+Esc` 触发恢复出厂（清 BLE 绑定 + EEPROM）后复位 | 键位恢复默认；H2 日志出现 `factory reset done`，无 HardFault 或重启循环 |
| VIA-04 | M2 USB | 连续写入 200 个不同动态键位值（触发多次磨损均衡/页切换）→ 回读核对 | 数据一致；期间键盘扫描/HID 正常（验证页擦除/写入时序） |

> 说明：当前 EEPROM 逻辑布局为 768 B（eeconfig 37 B + VIA 头 4 B + 4 层键位 600 B + 剩余宏区 127 B）；旧板 1024 B 布局数据会被重新初始化，属预期。

### 4.5 电量、充电与低电保护

电池样本由邮箱 `adc_ctrl/battery_raw/vref_raw` 覆盖；充电由 `charge_ctrl` 覆盖；等待 1 s 采样 + EMA 收敛（每步 ≥8–10 s，或用 `[batt] ...mV` 日志确认稳定）。

| ID | 模式 | 步骤 | 预期/断言 |
|---|---|---|---|
| BAT-01 | 通用 | `vref_raw=calibration`，依次设 `battery_raw` 4200/4000/3750/3700/3500 mV 对应值，等待日志稳定 | H2 `[batt] pct% mvV` 的 mV 与设定值误差在容差内（如 ±30 mV，含 EMA），百分比符合 `gh60.c` 曲线 |
| BAT-02 | 通用 | 设 3300 mV / 3000 mV 低于 3350 连续 3 个样本 | 触发低电/严重低电事件（`[batt] low` / `[batt] critical`）；`battery_locked` 生效（见 BAT-04） |
| BAT-03 | 通用 | 设 3300 mV 稳定后置 `charge_ctrl=0b11`（充电中），再清覆盖 | 充电中状态日志/上报变化；低电锁定立即解除；清覆盖后恢复真实/当前样本 |
| BAT-04 | 通用 | 先设 3000 mV 等锁定（约 4 s），再测试按键注入 | `battery_locked && !vbus && !charging` 时按键被屏蔽（HID 无输出）；置 `charge_ctrl=0b11` 或 `vbus_ctrl=0b11` 后按键恢复 |
| BAT-05 | 通用 | 锁定状态下把 `battery_raw` 调回 ≥3550 mV 对应值，等待 3+ 样本 | 连续 3 次 ≥3550 mV 后解除锁定；H2 日志恢复/功能恢复 |
| BAT-06 | 通用 | 设置非法 ADC 样本：`raw=0`、`vref_raw=0`、`raw=4095` 等 | 采样返回无效，不产生越界电量/跳变/异常事件；按键与无线链路正常 |
| BAT-07 | 通用 | 清理邮箱 `adc_ctrl=0`，恢复真实 ADC | 无覆盖生效，行为回到真实板级采样（无电池/无效值时静默） |

### 4.6 休眠与唤醒（无线 STOP 路径）

测试固件让 `keys` 非零也能作为休眠唤醒源（原硬件只有物理按键/VBUS/充电）；`battery_locked` 状态下的唤醒需充电/VBUS 覆盖或电池恢复。

| ID | 模式 | 步骤 | 预期/断言 |
|---|---|---|---|
| PWR-01 | 通用 | 设 `battery_raw` 对应 3200 mV（`adc_ctrl=3`），等待至 H2 出现 `[pwr] sleep` | 3 次采样 <3350 后锁定并进入 SLEEP/STOP，日志出现 `[pwr] sleep` |
| PWR-02 | 通用 | 入睡后写 `charge_ctrl=0b11`（充电中） | 日志出现 `[pwr] wake`；随后按键注入恢复正常；电池锁定解除 |
| PWR-03 | 通用 | 入睡后写 `vbus_ctrl=0b11`（模拟 VBUS 在位） | 唤醒并解除锁定/允许按键（M1 下 vbus 覆盖仍可作用于唤醒） |
| PWR-04 | 通用 | 先让电池恢复路径：设 3200 mV 入睡，再改 3700 mV 对应 raw，等待 ≥3 个电池采样 | `[pwr] wake`，锁定解除，电量恢复；期间 SWD 写入能自动重试通过 |
| PWR-05 | 通用 | 非锁定入睡（需等待空闲超时，或本用例标记慢测/默认跳过），睡后置 `keys` 非零、`charge_ctrl=0b11` 清除锁定 | 按键位图触发出睡（`gh60_test_keys_active()`），`[pwr] wake`，按键事件正常上报 |
| PWR-06 | 通用 | 入睡态下反复轮询 HID 与 H2；唤醒后检查连接状态 | 睡眠期间无 HID 输出；唤醒后 HID 链路（USB/2.4G）恢复，无卡死/重启 |

> 空闲自动睡眠超时为 60 s IDLE / 5 min STANDBY / 30 min SLEEP；常规无人值守套件用电池锁定快速触发入睡，PWR-05 的完整空闲超时路径列为慢测/可选。

### 4.7 USB 与三模切换逻辑（MODE=2）

**前置**：键盘 USB 线接测试 PC，系统已枚举 `3A27:FFC0`；2.4G Dongle 已预先与键盘配对并插在 PC 上（与 USB 同 VID/PID，按接口/路径区分）。

| ID | 模式 | 步骤 | 预期/断言 |
|---|---|---|---|
| USB-01 | M2 | 保持真实 USB 连接，复位后等待日志/HID | 启动日志 `[boot] ... usb=1`（或枚举完成后进入 USB）；HID 走 USB 接口 `3A27:FFC0`；按键注入经 USB HID 上报 |
| USB-02 | M2 | USB 在位时按 FN+`WB_KC_BLE=(2,12)`、FN+`WB_KC_2G4=(1,5)`、FN+PAIR 等 | 日志 `[key] ignored: usb active`；模式不变；HID 仍走 USB |
| USB-03 | M2 | USB 在位时写 `vbus_ctrl=0b10`（强制 VBUS 缺失） | ≤约 50 ms 内 H2 出现 `[usb] active vbus gone`；固件视为主机丢失并回落无线（HID 观测转到 Dongle/BLE）；确认键注入走无线路径 |
| USB-04 | M2 | 紧接着执行 DAPLink 复位（恢复真实 VBUS/重新枚举），重新打开 USB HID | 启动后重新枚举 USB，日志 `[boot] ... usb=1`（或 `host back`），USB 优先恢复，按键回到 USB HID |
| USB-05 | M2 | 无线模式（USB 未连接或 VBUS 缺失）下长按 FN+`WB_KC_BLE`/`WB_KC_2G4`/`WB_PAIR` 3s | 按键不被屏蔽，日志出现模式切换/配对事件；无线 HID 链路建立或按预期切换槽位 |
| USB-06 | M2 | 真实 USB 热插拔：使用外部可控 USB 开关（若有）或人工插拔（无人值守默认 SKIP，记录环境原因） | 真实拔出→无线回落；重新插入→重新枚举恢复 USB。无外部开关时仅作为手工/可选用例 |
| USB-07 | M2 | 主机挂起（PC 睡眠/USB 端口 suspend）后的挂起循环与恢复：需要可编程主机挂起或外部开关，默认 SKIP | 挂起期间进入 `[pwr] usb suspend`，VBUS 丢失时退出挂起回落无线，恢复后回 USB。无外部控制时仅记录为限制 |

> 说明：`vbus_ctrl` 覆盖只能改固件判断，不能制造真实 USB 枚举；USB-03/04 通过“伪 VBUS 丢失 + 复位重枚举”在不拔线的情况下覆盖核心回落/恢复逻辑。

### 4.8 无线模式（MODE=2 无线路径 + MODE=1 专用）

| ID | 模式 | 步骤 | 预期/断言 |
|---|---|---|---|
| WL-01 | M2 | 使 USB 不在位（默认或 `vbus_ctrl=0b10`），长按 FN+`WB_KC_2G4=(1,5)` 3s（或 BLE），等待链路 | H2 日志 `[key] mode 2G4`/`[wl] mode -> ...`、`[wl] link up`；Dongle HID 路径可用 |
| WL-02 | M2 | 2.4G 链路建立后，执行 KEY-01 的抽样键位（全部 61 键或 ≥10 键） | Dongle `3A27:FFC0` 收到期望 HID 报告；延迟在阈值内 |
| WL-03 | M2 | 邮件设置 6–12 键并发（无线 NKRO） | 无线 HID 报告含全部键；释放全部清零 |
| WL-04 | M2 | 无线模式下检查 `battery`/状态上报（BAT-01 抽样）与充电事件 | 模组/链路状态日志与电量事件正常；无异常断链 |
| WL-05 | M1 | 键盘 USB 线接 PC 或充电器，复位 `selftest_wireless` | 启动日志 `[boot] ... usb=0 vbus=0`；`gh60_usb_present()` 恒 false；HID 走无线（Dongle/BLE），不走 USB 设备 |
| WL-06 | M1 | 在 M1 下执行 KEY 抽样、FN 键（含 `WB_KC_USB` 观察被忽略逻辑）、电量/充电/睡眠唤醒用例 | 键值与无线链路正常；USB 模式键不生效（日志保持 `[key] ignored: usb needed?` / 固件逻辑按无线运行）；实际 USB 连接不干扰无线 |
| WL-07 | M1/M2 | BLE 专项（需预先系统配对并连接）：`WB_KC_BLE`、HID 键注入、BLE BAS 电量通知/log | 仅当 `--allow-ble` 且系统已连接时执行；否则 SKIP（自动配对 Windows BLE 不可靠） |
| WL-08 | M2 | 模块失联 30 s 自动恢复（慢测可选）；`WB_RESET` 键已移除，不再提供手动复位键 | 日志出现 `[wl] module recovered`，链路重新建立，HID 恢复 |

> 2.4G 配对/解绑需真实 Dongle 与键盘既有绑定；若需重配对，作为环境准备步骤人工完成（FN+P 发起配对窗口，Dongle 侧按配对流程），不纳入无人值守自动配对。

### 4.9 压测与统计（Soak）

按用户测试偏好，使用脚本批量驱动并输出完整统计与进度条。

| ID | 模式 | 步骤 | 预期/统计 |
|---|---|---|---|
| SOAK-01 | 通用（USB） | 随机选键/组合，循环 `N` 次（默认 10,000，可配至 100,000）：置位→等待 HID→释放→等待释放；每步记录 Time | 丢键率 0、错键/重复 0、粘键 0；输出 press/release 延迟 mean/p50/p95/p99/max（ms），进度条每 100 次刷新 |
| SOAK-02 | M2（2.4G） | 同上走 Dongle 路径 `N=10,000`（可扩展 100,000） | 同 SOAK-01，分链路汇总；延迟与丢包写 CSV/JSON |
| SOAK-03 | 通用 | 睡眠/唤醒循环 50 次：电池锁定→入睡→充电覆盖唤醒→稳定→清覆盖 | 每轮均 `[pwr] sleep`/`[pwr] wake` 成功，无死机、无丢链；失败计数 0 |
| SOAK-04 | 通用 | 重启循环 100 次：DAPLink reset→等待 `[test] mode=`/boot→读邮箱 mode→KEY 抽样 1 键→复位 | 启动稳定，无 HardFault/看门狗复位循环，mode 字段一致，按键可用 |
| SOAK-05 | M2 | VIA 动态键位随机写读 + 复位核对（如 100 轮） | EEPROM 持久化正确，磨损均衡页切换无损坏（可选慢测） |

延迟阈值建议（作为报告告警而非硬性失败阈）：

- USB 模式 press 注入→HID 报告：典型 < 20 ms（含 SWD 写 + 5 ms 防抖 + USB 轮询）；p99 可设告警阈值 50 ms。
- 2.4G Dongle 路径：典型 < 30–50 ms（受无线模组与 Dongle 轮询影响）；p99 告警阈值 100 ms（实测基线后调整）。
- 超时判失败：单次事件等待 HID > 1 s 判丢键。

---

## 5. 套件划分与执行顺序

| 套件 | 内容 | 默认 |
|---|---|---|
| `smoke` | ENV-01..04、KEY-01 抽样（每个行/列至少 1 键）、USB-01、WL-01/WL-02 抽样 | 每次修改固件后必跑，约 1–2 min |
| `core` | ENV + KEY 全量 + LAY + BAT + PWR 快速路径 + VIA | 回归主套件 |
| `trimode` | core + USB-01..05 + WL-01..04、WL-08 | `selftest_trimode` 全量（可无人值守） |
| `wireless` | core（跳过 USB 优先相关）+ WL-05..06 + PWR | `selftest_wireless` |
| `ble`（可选） | WL-07 | 需 `--allow-ble` 且预先配对 |
| `slow`（可选） | PWR-05 空闲睡眠、USB-06/07（需外部开关）、SOAK 大循环、WL-08 失联 30 s | 按需开启 |
| `soak` | SOAK-01..04（默认 10,000 次） | 发布前/长期回归 |

推荐无人值守流程：

```text
1) 构建/解析 ELF 符号 → 烧录 selftest_trimode → 复位
2) ENV 自检（串口/HID/DAPLink/邮箱 mode=2）
3) 按套件顺序执行用例，用例间隔离与自动恢复
4) 切换 selftest_wireless（如配置了自动重烧）重复流程
5) 汇总报告（JSON/JUnit/CSV）→ 退出码
```

---

## 6. 判定标准与产物

### 6.1 通过标准

- ENV/KEY/LAY/BAT/PWR/USB/WL 功能用例全部 PASS（或带明确 SKIP 原因）。
- 无卡键、无幽灵键、无意外复位/HardFault、无 HID 丢失（按用例定义）。
- SOAK 丢键率 0、重复/错序 0；统计指标在报告中输出。
- 报告可追溯到固件 ELF 哈希、邮箱地址、DAPLink 序列号、串口号、测试开始/结束时间。

### 6.2 产物

```text
reports/
  <profile>-<timestamp>.json      # 汇总 + 每用例证据
  <profile>-<timestamp>.xml       # JUnit（可选 CI 展示）
  <profile>-latency.csv           # SOAK 延迟明细
  <profile>-h2.log                # H2 原始日志
  <profile>-runner.log            # 脚本运行日志与异常
```

### 6.3 失败处理与重试

- 单用例超时（默认按键等待 1 s、日志等待 3 s、电池收敛 15 s）：先自动清理邮箱/重连 HID/串口，重试 1 次；仍失败判 FAIL。
- 环境类错误（SWD 连接失败、串口打不开、HID 设备不存在）：重试 3 次（间隔 1 s）；仍失败退出码 2 并保留现场日志。
- DAPLink/串口/HID 依赖的测试切换（USB↔Dongle）由 `hidlink` 自动重枚举等待，避免人工干预。

---

## 7. 已知限制（需人工/外部条件）

1. **物理矩阵与 KBCU 硬件扫描**：邮箱注入绕过 KBCU/物理行列线，测不到焊接、二极管方向、KBCU 实际扫描时序；需 F4 工具接 20 根线方案另行验证（SHORT 镜像受 20 µs 采样与列周期限制，GH60 原生 KBCU 需先评估时序）。
2. **真实 USB 热插拔与主机挂起**：没有外部可控 USB 开关/可编程主机 suspend 时，USB-06/07 标记 SKIP；USB-03/04 用 VBUS 覆盖 + MCU 复位重枚举覆盖逻辑层。
3. **BLE 自动配对**：Windows 蓝牙配对无法稳定全自动，WL-07 需要预先人工配对并保持连接，或外部 BLE central 脚本。
4. **真机 S3 睡眠/USB suspend STOP 路径**：需要主机进入睡眠或可控 USB 端口 suspend；否则只覆盖无线电池锁定唤醒路径。
5. **EEA/EEPROM 旧数据**：测试固件采用 512 B 页 + 768 B 逻辑 EEPROM，旧 1024 B 布局数据会被重置；切勿在生产固件与测试固件间直接混用 VIA 数据。
6. **H2 日志丢行**：非阻塞日志在高频按键/高负载下可能丢行，脚本不得以“每条按键都有日志”作为唯一判据，HID 事件为主。
7. **测试模式差异**：`selftest_wireless` 逻辑上强制 USB 不在位，不代表真实量产固件在 USB 在位时的行为；三模行为以 `selftest_trimode` 为准。
8. **Wear-leveling/Flash 页改动**：`FLASH->ECR=0` 与 512 B 页由 `platform_setup()` 设置；若回归旧版 `sk32duino` DFU bootloader 或其他 SK32 板，需验证其页擦写与 EEPROM 兼容性（kb17/ld7_oled 已编译通过，实机仍建议各跑一次 VIA/EEPROM 用例）。

# SK32 GH60 开发经验记录

记录移植、调试过程中踩过的坑与验证方法，供后续改板、改驱动或排查故障时参考。
硬件连接细节见 [hardware.md](hardware.md)，键盘功能说明见 [readme.md](readme.md)。

## 1. 构建与烧录

| 场景 | 做法 |
| ---- | ---- |
| 编译（MSYS2） | `qmk compile -kb sk32/gh60 -km default`，`-e MCU_LDSCRIPT=SK32F077xB_noboot` 走无 bootloader 链接脚本 |
| 11KB Boot 布局（默认，量产；IAP 2E3C:AF01 与历史 sk32duino DFU 共用） | [ld/SK32F077xB_iap.ld](ld/SK32F077xB_iap.ld)，128KB 器件，应用基址 `0x08002C00`，上限 115KB，尾部 2KB `0x0801F800` 作 EEPROM；`rules.mk` 默认 `SK32_BOOT=iap` |
| 16KB Boot 布局（可选） | `SK32_BOOT=dfu16` → `SK32F077xB.ld`，应用基址 `0x08004000`，上限 110KB |
| 无 bootloader（SWD 直烧） | `SK32_BOOT=noboot` → [ld/SK32F077xB_noboot.ld](ld/SK32F077xB_noboot.ld)，基址 `0x08000000`，上限 126KB |
| 烧录 | 本机 DAP（VID 0xC251 PID 0xF001，LU_2022_8888）走 HID 后端，必须显式指定，默认 `-f interface/cmsis-dap.cfg` 会误选 CDC 接口 1 并报 `could not claim interface`：<br>`openocd -s C:/ChibiStudio/tools/openocd/scripts -c "adapter driver cmsis-dap" -c "cmsis_dap_backend hid" -c "transport select swd" -f target/stm32f0x.cfg -c "init" -c "halt" -c "program <bin> 0x08000000 verify" -c "reset run" -c "shutdown"` |
| 读寄存器 | 同一命令行里接 `-c "init" -c "halt" -c "mdw <addr> <n>" -c "resume" -c "shutdown"` |

### 1.1 本机编译环境（Windows + MSYS2）

| 组件 | 路径 / 版本 |
| ---- | ----------- |
| 代码仓库 | `D:\GitHub\My\qmk_firmware` |
| MSYS2 | `C:\msys64`（工具链在 **ucrt64**） |
| 交叉编译器 | `C:\msys64\ucrt64\bin\arm-none-eabi-gcc.exe` |
| make | `C:\msys64\usr\bin\make.exe` |
| Python | `C:\Users\Z00398\AppData\Local\Programs\Python\Python312\python.exe` |
| QMK CLI | `C:\Users\Z00398\AppData\Roaming\Python\Python312\Scripts\qmk.exe`（`qmk_cli` 1.2.0，用户级安装） |
| openocd | `C:\Users\Z00398\.cache\openocd\xpack-openocd-0.12.0-7\bin\openocd.exe` |

`C:\msys64\opt\qmkvenv` 里只有 pip/python，没有安装 `qmk` 包，不要用它跑编译。

**在 PowerShell 下调起编译**：直接 `C:\msys64\usr\bin\bash.exe -lc "qmk compile ..."` 有两个坑：

1. 登录 shell 的 `PATH` 里没有 `qmk.exe`，报 `qmk: 未找到命令`；
2. `qmk_cli` 在 Windows 上强制检查 `MSYSTEM=MINGW64` **且** `sys.executable` 路径含 `mingw64`，否则报
   `ERROR: It seems you are not using the MINGW64 terminal.`；而本机 `qmk.exe` 绑定的是
   `AppData\Local\Programs\Python\Python312`，不满足第二条。

解决办法是在 `%TEMP%` 下放三个文件（`C:\Users\Z00398\AppData\Local\Temp\`）：

- `qmk_gh60_cli.py`：把 `sys.executable` 伪装成 `C:\msys64\mingw64\bin\python.exe`、设置
  `MSYSTEM=MINGW64` 后调用 `qmk_cli.script_qmk.main()`；
- `qmkbin\qmk`：`exec python.exe qmk_gh60_cli.py "$@"` 的 bash 包装脚本；
- `build_gh60.sh`：

```sh
#!/bin/bash
export PATH="/c/Users/Z00398/AppData/Local/Temp/qmkbin:/c/msys64/ucrt64/bin:/c/msys64/usr/bin:/c/Users/Z00398/AppData/Local/Programs/Python/Python312:/c/Users/Z00398/AppData/Local/Programs/Python/Python312/Scripts:$PATH"
export MSYSTEM=MINGW64
cd /d/GitHub/My/qmk_firmware || exit 1
qmk compile -kb sk32/gh60 -km default 2>&1 | tail -40
```

然后 `C:\msys64\usr\bin\bash.exe -lc "bash /c/Users/Z00398/AppData/Local/Temp/build_gh60.sh"` 即可。

说明：

- 顶层 `Makefile` 的 `QMK_BIN` 默认就是 `qmk`，并会在解析阶段反复调用 `qmk hello / env /
  list-keyboards / list-keymaps / resolve-alias`，所以包装脚本 **必须在 PATH 里**，
  否则报 `Platform not defined` 或 `No rule to make target 'sk32/gh60:default'`。
- 以前 `%TEMP%\qmkbin\build_noboot.sh` 曾可用，但 `%TEMP%` 会被清理，脚本丢失后按上面的内容重建即可。
- 无 bootloader（SWD 直烧）需要在编译参数里覆盖链接脚本为 `SK32F077xB_noboot`；
  `rules.mk` 里写死了 `MCU_LDSCRIPT`，命令行 `-e` 不一定压得过，建议直接改
  `rules.mk`（当前本地为 `SK32F077xB_noboot`，带 boot 构建改回 `SK32F077xB`）或向 `make` 传参。
- 该环境单线程全量编译耗时较长（十几分钟），增量编译只重编改动的文件会快很多；
  编译日志经过 `tail` 缓冲，只有进程结束才会一次性输出。

经验：

- 链接脚本换基址后必须整包重编（`qmk clean`），否则残留的 `.build` 产物仍按旧地址链接。
- 判断固件有没有真正跑起来，先看 `KBCU->CR0`（`0x40001C00`）是否等于预期值，比看灯更可靠。
- 出现 `DAP hid_write / WaitForSingleObject timeout`，八成不是 DAP 坏了，而是 **MCU 处于 STOP 低功耗模式，SWD 访问不到内核**。插拔键盘 USB 或用按键唤醒即可恢复；不要靠反复强杀 openocd 解决，强杀反而会给 DAP 留下未完成事务。

## 2. KBCU 调试方法

### 2.1 寄存器核对顺序

1. `CR0`：`EN=1`、`BEN=0`、`CS = 列数 - 15`、`CCR`；
2. `CR1`：`ARR`、`PSC`；
3. `DCR`：`DBL = 行数 - 1`、`DBA = 0x0B`（LEDR0）；
4. `KSR0..5`：空闲时应全 0，按键时只有对应位为 1；
5. `LEDR0..4`：随灯效实时变化。

### 2.2 不重编固件也能验证灯效

调灯效/映射时不要每次都编译烧录（一轮几分钟）。做法是 **halt 内核后用 SWD 直接改
`kbcu_led_frame`**：KBCU 与 DMA 由硬件独立运行，内核暂停期间灯照常刷新，改完立刻
能看到效果。需要保持观察时在 Tcl 里 `sleep` 住再 `resume`。

样例（把通道 6 涂绿、通道 8 涂蓝，其余红色）：

```tcl
init
halt
set base 0x20001C68
for {set g 0} {$g < 17} {incr g} {
    if {$g == 6} { set v 0x0000FF00 } elseif {$g == 8} { set v 0x00FF0000 } else { set v 0x000000FF }
    for {set r 0} {$r < 5} {incr r} { mww [expr {$base + ($g * 5 + $r) * 4}] $v }
}
sleep 600000
resume
shutdown
```

### 2.3 用 SWD 读数组

`mdw` 的输出容易被 shell 管道吞掉。可靠做法是在 openocd 的 Tcl 里用 `[mrw addr]` /
`[mrb addr]` 逐个读、`puts` 到本地文件，跑完再读文件。

## 3. 踩过的坑

| 现象 | 根因 | 处理 |
| ---- | ---- | ---- |
| RGB 一直整体闪烁 | `CR0.BEN`（bit1）是 **LED 闪烁使能**，不是 DMA 使能，`kbcu_lld_led_dma_start()` 里把它置位了 | 清 `BEN`，DMA 只需 `DCR` + 启动函数，实测灯照常刷新 |
| 一个按键打出整排字符 | `KEYn` 行线没有上拉，浮空被当成按下 | KBCU 使能会重写引脚配置，必须在 `kbcu_lld_start()` **之后**再直接写 `PUPDR` 强制上拉 |
| 灯不亮、鬼键 | 列有效窗口 `CCR` 过大或列周期过短 | 取实测可用组合：`PSC=9`、`ARR=0xFF`、`CCR=0x04`、死区 0 |
| 驱动能力设了不生效 | SK32 的 `OSPEEDR` 只决定边沿速度，灌/拉电流由 `GPIOx_DCR` 决定（每引脚 4 位，0..7） | COL 与 LED 非 R 线写 `DCR = 7`，且在 `kbcu_lld_start()` 之后写 |
| 第 7、8 列整列常亮白光 | 见下节，两个硬件特性叠加 | 写帧时前移一组并修正 COL6/COL8 占位映射 |
| `PD3` 当普通 GPIO 不生效 | 复位后是 `BOOT0` | 选项字节 `USER.BOOT_SEL` 清 0（量产板已清，`FLASH_OBR.BOOT_SEL=0`） |
| 长时间 halt 后 SWD 连不上 | USB 挂起 → 固件进 STOP → 内核时钟关闭 | 插拔 USB 或按一下键唤醒后再连 |

## 4. 灯矩阵映射特性

**DMA 比列扫描超前一个 burst**：`COLn` 取的是 `buf[n-1]`，`buf[16]` 回绕给 `COL0`。
所以写入下标要把 COL 编号减一（`(COL + 16) % 17`）。

全 0 的灯位字就是占空比全 0、完全熄灭；此前“全 0 点亮整列”的结论是写帧
下标偏移 + COL6/COL8 占位映射错误造成的误判，修复映射后熄灭值用全 0。
不要改回 `0x00000001`，那会让 RGB 熄灭后所有灯微亮红灯。

## 5. 案例复盘：第 7、8 列整列常亮白光

**现象**：起初是第 7、8 两列 RGB 整列不亮，改过映射后变成这两列**一直亮白光**；其余
13 列灯效正常，且这两列的按键仍能正常出字（按键侧映射是对的）。

**排查过程**：

1. 用 SWD 读运行中固件的 `kbcu_led_frame`，发现只有 `buf[6]`、`buf[8]` 两组是全 0，
   其余 15 组都有颜色 —— 与"恰好两列异常"的数量吻合。
2. 先用全白常亮确认整条链路（供电、DMA、列扫描）是通的。
3. 再用颜色编码测试定出硬件对应关系：`buf[6] → 第 7 列`、`buf[8] → 第 8 列`、
   `buf[15] → 第 15 列`、`buf[16] → 第 1 列`。

**根因是两层叠加**：

1. **列的通道编号**：灯珠阴极接在 `COL0~5、COL7、COL9~16`，`COL6/COL8` 只是缓冲区占位、
   没有接灯。所以矩阵列 6、7 对应的是 `COL7`、`COL9`，不是 `COL6`、`COL8`。
2. **DMA 超前一个 burst**：`COLn` 实际取 `buf[n-1]`，`buf[16]` 回绕给 `COL0`。
   写帧时索引必须前移一组：`(COL + 17 - 1) % 17`。
   旧代码按 `buf[COL]` 写入，第 7、8 列的显示数据落到了第 9、10 列。

两者任何一个修错都会重新出现"某列不亮或常亮"的同类现象。

**修复**（[kbcu_rgb.c](kbcu_rgb.c)）：

- 新增 `kbcu_led_col_index[]`：矩阵列 → COL 编号，跳过 6/8
  （`0,1,2,3,4,5,7,9,10,11,12,13,14,15,16`）；
- 写帧下标改为 `(COL + KBCU_COL_COUNT - 1) % KBCU_COL_COUNT`，即前移一组；
- 熄灭值与帧缓冲初始值保持全 0（全 0 即占空比 0，LED 完全熄灭）。

**烧录后实测索引（row 0）**：

| 矩阵列 | 1 | 7 | 8 | 15 |
| ------ | - | - | - | -- |
| COL 编号 | 0 | 7 | 9 | 16 |
| 写入组号 | 16 | 6 | 8 | 15 |
| `buf` 下标 | 80 | 30 | 40 | 75 |

`buf[5]`、`buf[7]`（对应 `COL6`、`COL8`，无灯珠）保持占位值即可。

**可复用做法**：改灯映射时按「实机颜色编码 → 帧下标 → 硬件 COL → 矩阵列」逐层核对，
烧录后再 dump 一次 `led_word_index` 表（`0x20001290`，75 字节）确认没有 0xFF 空洞。

## 6. 定位列映射的方法（可复用）

排查"某列不亮/常亮"这类映射问题时：

- 先做**全白常亮**测试，确认整条链路（供电、DMA、扫描）是通的；
- 再做**颜色编码测试**：给可疑通道各写一种高辨识度颜色（红/绿/蓝），让用户只需回答
  "第几列是什么颜色"，一次问清映射关系；
- 结论必须写成"电量到哪一列"的表格，并回填到代码注释里。

教训：

- 亮度、数量、"有没有闪一下"这类指标不可靠，用户很可能没看到那一瞬间；用**颜色 +
  长时间保持**代替。
- 厂商文档/原理图可能和实物不一致（例如灯珠符号写成 `WS2182B`、COL 网络名与实际
  扫描编号差一位），**以实机测量为准**，测完把结论写进 [hardware.md](hardware.md)。
- 单次采样 `KSR` 为 0 不代表键盘坏了，先确认对方是否真的在采样窗口内按了键。

## 7. 低功耗与唤醒

- 进入 STOP 前：停 KBCU/DMA，15 条 COL 与 15 条 LED 行改推挽输出低，5 条 KEY 改输入
  上拉，KEY 引脚开 EXTI 双边沿；退出 STOP 后重新配置引脚并重启 KBCU/DMA。
- QMK 的唤醒路径受 `USB_GETSTATUS_REMOTE_WAKEUP_ENABLED` 门控，主机未使能远程唤醒时
  不会通知主机，因此 [kbcu_suspend.c](kbcu_suspend.c) 直接调用 `usb_lld_wakeup_host()`。
- 调试期间长时间 halt 会让 USB 掉线并触发 STOP，这不是休眠逻辑的 bug，反而可以作为
  "休眠确实生效"的旁证。
- **挂起 → 无线回落**：QMK 在 `USB_SUSPENDED` 下会阻塞在 `protocol_pre_task()` 的
  `while` 循环里（不再扫矩阵、不跑 `housekeeping_task_kb`），因此拔线后无法自动切无线。
  平台侧新增弱钩子 `suspend_exit_condition()`（`platforms/suspend.h`，`chibios.c` 的
  循环条件里调用），[gh60.c](gh60.c) 实现为：挂起期间读 **PC1/USB_CHECK**（VBUS 分压，
  高=供电在位）；VBUS 在位说明主机只是睡眠，清零计数并留在挂起循环保留遥控唤醒；
  VBUS 消失连续 3 轮（一轮 ≈ `wait_ms(17)` + 一个 STOP 窗口，约 50ms；STOP 期间
  SysTick 停走，不能用 `timer_read32()` 计时）即置 `s_usb_host_lost`、调用
  `suspend_wakeup_init()` 恢复 KBCU/矩阵并让主循环退出挂起分支，随后 `wb_kbd_task`
  检测到 USB 不在位并 `module_start(last_wireless_mode)` 回落无线。
  `USB_ACTIVE` 下也用 50ms 去抖检测 VBUS 丢失。丢失标志置位后，仅 VBUS 重新变高
  不能恢复 USB 优先：`gh60_usb_present()` 要求先收到新的 `CONFIGURED` 枚举事件
  （`notify_usb_device_state_change_kb()` 记录边沿），才清除标志并恢复 USB 优先。
- **PC1 语义纠正**：PC1 接 `USB_CHECK` 网络（VBUS 检测），不是"电池分压使能"；
  外部电路自带下拉，固件只按**高阻浮空输入**读取，禁止推挽/开漏输出。
  `battery_sample()` 已移除原先对 PC1 的开漏拉低，电量采样仍走 PC0 分压。

## 8. 版本管理

- `feat/sk32` 是有线版主线，`feat/sk32-wireless` 是三模（USB/BLE/2.4G）开发分支，
  两者都会改动 `keyboards/sk32/gh60`，readme 容易冲突。
- 从一条分支往另一条搬改动时用 `cherry-pick`；`readme.md` 冲突优先保留内容更新更全的
  那一侧，再补齐另一侧的入口链接，不要整段覆盖。
- 推送前先 `git fetch` 比对 `--left-right --count`，避免把重复提交（同内容不同哈希）
  一起推上去。

## 9. USART2 调试日志通道（H2 / PD5）

- 复用：PD5 的 `USART2_TX` 是 **AF11**（与 PA2 同组；PA9 的 `USART1_TX` 是 AF10）。
  `mcuconf.h` 里 `SK32_SERIAL_USE_USART2 TRUE` 使能 `SD2`，速率 **921600 8N1**、只发不收。
- 实现见 [gh60_log.c](gh60_log.c)：自写精简格式化（`%s %c %u %d %x %X` 与 `%02X` 补零），
  按 16 字节分块 `sdWriteTimeout(..., 2ms)`，队列满即丢弃，不阻塞主循环；每行带
  `[<timer_read32()>]` 时间戳。`gh60_log_flush()` 最多等约 4 ms 把最后一个字节移出，
  只在进 STOP / USB 挂起前调用。
- 埋点：启动横幅、无线功能键意图、模式/槽位/链路/电量/充电、模块失联与重启、休眠与
  唤醒、USB 插入/拔出/挂起/恢复、恢复出厂（逐槽清 BLE + 清 EEPROM）流程。普通字符键不记录。
- 接法：H2 的 PD5 接 USB 串口模块 RX（3.3V 电平，需共地），921600 8N1 打开即可。
- 本机工具链坑：msys64 ucrt64 的 **arm-none-eabi-binutils 2.47.20260726** 有 `INCLUDE`
  回归，ChibiOS 的 `rules.ld` 嵌套包含会报 `appears multiple times` 链接失败；已用
  `pacman -U` 降级到 2.46.1 解决（`ld.exe`/`ld.bfd.exe` 备份在 `%TEMP%`）。升级工具链前
  先跑一次 `make sk32/gh60:default` 验证。

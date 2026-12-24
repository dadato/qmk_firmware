# sk32

Keyboards built around the **3Think SK32F07x** Cortex-M0 MCU.  The SK32 ChibiOS
platform in `lib/chibios-contrib` provides native drivers for every peripheral
(SK32F0xx port) and does not depend on the shared STM32 low-level drivers.

* [W17PAD (kb17)](./kb17/) — 17-key numpad with RGB matrix and VIA support.
* [LD7 (ld7_oled)](./ld7_oled/) — 7-key macropad with 7-LED RGB strip and 128x32 OLED.
* [GH60](./gh60/) — 60% board with KBCU matrix, RGB and suspend handling.

## Building

`lib/chibios-contrib` is pinned to a commit that only exists in the
[dadato fork](https://github.com/dadato/ChibiOS-Contrib)
(`fix/sk32-kbcu-led-dma`), so initialise the submodules before building:

```bash
git submodule update --init lib/chibios lib/chibios-contrib
```

The SK32 platform is validated with **arm-none-eabi-gcc 11.3**, the toolchain
shipped with ChibiStudio. Newer GCC releases reject the SK32 build because
`ldrules.ld` ends up on the linker command line twice. Put that toolchain's
`bin` directory first in `PATH`.

The MSYS2 `ucrt64/bin` directory also has to be reachable: `dfu-suffix` from
`mingw-w64-ucrt-x86_64-dfu-util` adds the DFU suffix to the binary. It can be
appended after the 11.3 toolchain so that it never shadows the compiler.

```bash
make sk32/gh60:default
```

The build produces `.build/sk32_gh60_default.elf` and
`.build/sk32_gh60_default.bin`.

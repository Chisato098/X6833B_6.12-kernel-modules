# Infinix X6833B Linux 6.12 board modules

This development branch follows `RapStuff/device_tecno_kj7-kernel-modules-6.12@75d531b86e848d0712210cc5bebd9253ba2c9cfe`. The X6833B targets include the AW36515 flashlight, [NXP I²C NFC](nfc/pn553/README.md), [V908 DSI panels](display/x6833b/) and [HX Novatek SPI touch](touchscreen/x6833b/) for the Infinix Note 30 (MT6789).

The X6833B V908 flashlight data confirms the register tables and both device entries: rear/main on channel 1, front/sub on channel 0. The driver uses the stock `flashlights-aw36515` device name for both entries and keeps the `torch` and `sub_torch` sysfs interfaces. Runtime torch and camera flash tests are pending.

From the companion kernel repository, dispatch the **X6833B Linux 6.12 development build** workflow with this repository's `owner/repo` and full commit SHA. The script `scripts/build_x6833b_modules.sh KERNEL_SRC KERNEL_OUT DIST` requires a complete, signed arm64 6.12 kernel build with `Module.symvers`. It compiles the flashlight core, AW36515 and PN553, then signs them with that build's key. Keep the resulting modules with that kernel. The separate MediaTek Kleaf build uses the DDK targets here and the BSP's own flashlight core.

## V908 display

The BSP DDK builds `panel-x6833b.ko` with MediaTek's panel extension. Channel 0 uses the NT36672E HX/HX panel observed on the device. The driver checks the DSI graph, preserves the bootloader GPIO state during probe, and uses the separate I²C bias supply at 0x3e. The ILI7807S TXD/BOE variant is retained for comparison. It still needs a matching touch reset and resume sequence before use. Both variants have 1080 × 2460 modes at 120, 90 and 60 Hz. Power, brightness, suspend and mode switching require hardware validation. Keep the nodes disabled during offline testing.

To check the generated tables with local V908 inputs, use Python 3.10+, pyelftools and llvm-objdump. Pass an unstripped build to check command bytes, delays and timings in the compiled driver. Omit the optional flag to check only the source data.

```sh
python3 scripts/x6833b_panel_data.py "$V908_DRIVERS" --verify-module "$OUT/panel-x6833b.ko" > "$OUT/panel-v908.h"
cmp display/x6833b/panel-v908.h "$OUT/panel-v908.h"
```

## V908 HX touch

The X6833B BSP target `x6833b-nvt.ko` follows the channel 0 HX panel through the DRM panel follower API. It uses SPI mode 0 at up to 8 MHz with a falling-edge interrupt on GPIO 9. V908 uses a software reset sequence, so the driver leaves GPIO 152 alone. Supply the original `novatek_ts_fw.bin` through the Android firmware loader before probing. The V908 file is 139264 bytes with SHA-256 `ef2d21eb724e803a9faa6121e8683ff10b2ca76c6e389ca805148f257eeb2813`. The driver verifies it before accessing the controller, checks for an NT36675-compatible trim ID, loads the three V908 SRAM sections and enables reporting only for the matching 0x22 F1 format.

The running HX device reports version 0x22 and a 16 × 36 grid. Its physical trim ID still needs confirmation. Keep touch disabled until the HX power sequence, IRQ, input ranges and resume are tested. The driver uses deep sleep without gestures. It does not support the alternate ILI or Goodix assemblies.

The following host check uses synthetic touch packets and no Android files.

```sh
clang -std=c11 -Wall -Wextra -Werror tests/test_x6833b_touch.c -o "$OUT/test-touch"
"$OUT/test-touch"
```

KJ7 panel, touch and ST21 NFC sources are retained as reference. This repository contains no X6833B 5.10 binaries or Android partition images.

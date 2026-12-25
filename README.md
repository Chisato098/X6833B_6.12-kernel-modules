# Infinix X6833B Linux 6.12 board modules

This development branch follows `RapStuff/device_tecno_kj7-kernel-modules-6.12@75d531b86e848d0712210cc5bebd9253ba2c9cfe`. It builds the AW36515 flashlight driver and matching MediaTek flashlight core for the Infinix Note 30 (X6833B, MT6789).

The X6833B V908 flashlight data confirms the register tables and both device entries: rear/main on channel 1, front/sub on channel 0. The driver uses the stock `flashlights-aw36515` device name for both entries and keeps the `torch` and `sub_torch` sysfs interfaces. Runtime torch and camera flash tests are pending.

From the companion kernel repository, dispatch the **X6833B Linux 6.12 development build** workflow with this repository's `owner/repo` and full commit SHA. The script `scripts/build_x6833b_modules.sh KERNEL_SRC KERNEL_OUT DIST` requires a complete, signed arm64 6.12 kernel build with `Module.symvers`. It compiles the BSP flashlight core and the board driver together, then signs both modules with the key from that kernel build. Keep the resulting modules with that build's kernel.

KJ7 panel, touch and NFC sources are retained as reference. The X6833B build only selects AW36515. Matching X6833B panel, touch, NFC, camera and other vendor drivers still need porting. This repository contains no X6833B 5.10 binaries or Android partition images.

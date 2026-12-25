# Infinix X6833B Linux 6.12 board modules

This development branch follows `RapStuff/device_tecno_kj7-kernel-modules-6.12@75d531b86e848d0712210cc5bebd9253ba2c9cfe`. The X6833B targets include the AW36515 flashlight and [NXP I²C NFC](nfc/pn553/README.md) for the Infinix Note 30 (MT6789).

The X6833B V908 flashlight data confirms the register tables and both device entries: rear/main on channel 1, front/sub on channel 0. The driver uses the stock `flashlights-aw36515` device name for both entries and keeps the `torch` and `sub_torch` sysfs interfaces. Runtime torch and camera flash tests are pending.

From the companion kernel repository, dispatch the **X6833B Linux 6.12 development build** workflow with this repository's `owner/repo` and full commit SHA. The script `scripts/build_x6833b_modules.sh KERNEL_SRC KERNEL_OUT DIST` requires a complete, signed arm64 6.12 kernel build with `Module.symvers`. It compiles the flashlight core, AW36515 and PN553, then signs them with that build's key. Keep the resulting modules with that kernel. The separate MediaTek Kleaf build uses the DDK targets here and the BSP's own flashlight core.

KJ7 panel, touch and ST21 NFC sources are retained as reference. This repository contains no X6833B 5.10 binaries or Android partition images.

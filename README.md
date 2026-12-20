# TECNO KJ7 board kernel modules

Source for six external modules used by TECNO Spark 20 Pro+ (KJ7 / MT6789):

| Selection | Output | Source status |
| --- | --- | --- |
| `panel-nt37703a` | `nt37703a_fhdp_dsi_vdo_dsc_tm_tm_120hz_kj7.ko` | Reconstructed KJ7 panel driver |
| `panel-rm69220` | `rm69220_fhdp_dsi_vdo_dsc_csot_csot_120hz_kj7.ko` | Reconstructed KJ7 panel driver |
| `nfc` | `st21nfc.ko` | ST21 NFC source with KJ7 integration |
| `touch` | `gt9916_common.ko` | Goodix GT9916 source with KJ7 integration |
| `touch-ft3683g` | `focaltech_ft3683g.ko` | FocalTech FT3683G SPI-V2 source with KJ7 integration |
| `flashlight` | `flashlights-aw36515.ko` | Awinic AW36515 dual-channel flash driver for 6.12 |

Check out this repository at `kernel/tecno/kj7-modules`. The repository name
does not require placing it under `device/`. Existing local history is retained.

These sources on the `lineage-24.0-6.12` branch target the `android16-6.12`
(`6.12.121-RoryKernel`) MT6789 BSP interfaces. The panel drivers are
reconstructions adapted to the 6.12 MediaTek DRM ABI (`mtk_panel_ext.h` with
`CONFIG_USDM_PANEL_BIG_LOCK` no-op lock hooks, `CUSTOMER_USE_SIMPLE_API=1`
`set_lcm_backlight_cmdq`, and `mtk_panel_ext_param_get`), alongside Linux 6.12
ports of `gt9916_common` and `st21nfc`.

This repository does not replace the storage, GPU, camera, charging or other
vendor modules. GT9916 support does not cover every KJ7 touchscreen variant.

## Build

Use the exact arm64 kernel source, configuration, LLVM toolchain and built
output corresponding to the target kernel. The output must contain `.config`,
generated headers and the original `Module.symvers`. `modules_prepare` alone
does not supply the symbol versions needed for a modversions-enabled kernel.

```bash
kernel/tecno/kj7-modules/scripts/build_kj7_modules.sh \
    --kernel-src /path/to/kernel/source \
    --kernel-out /path/to/kernel/output \
    --clang-bin /path/to/matching/clang/bin \
    --extra-symbols /path/to/vendor/bsp/Module.symvers \
    --output /path/to/output/kj7-modules
```

`--extra-symbols` can be repeated for separately built BSP providers. Omit it
only when the kernel's `Module.symvers` already contains every required export.
The build reports unresolved symbols rather than deriving CRCs from prebuilt
modules. Matching CRCs alone would not establish structure or callback ABI
compatibility.

All four modules are built by default. For a smaller selection, add for example
`--modules 'nfc touch'` or `--modules panel-nt37703a`. Use a separate output
directory for each kernel and selection: only selected modules are copied, and
previous outputs are not removed. Build objects use a temporary directory;
driver sources remain clean. The script builds external modules only and never
loads modules, flashes images or builds the full kernel.

For a BSP-native Kbuild invocation, the root `Makefile` also supports
`KERNEL_SRC`, `O`, `ARCH`, `LLVM`, `KBUILD_EXTRA_SYMBOLS` and `KJ7_MODULES`.

## Android integration

The existing `device/tecno/kj7-kernel/modules.mk` substitutes these four outputs
when `KJ7_BUILD_EXT_MODULES_FROM_SOURCE := true`. This repository's `Android.mk`
provides their build rules. Set the following in the surrounding build only
after preparing and validating a matching kernel/BSP output:

```make
KJ7_BUILD_EXT_MODULES_FROM_SOURCE := true
KJ7_MODULES_KERNEL_SOURCE := path/to/kernel/source
KJ7_MODULES_KERNEL_OUT := path/to/kernel/output
KJ7_MODULES_CLANG_BIN := path/to/matching/clang/bin
KJ7_MODULES_EXTRA_SYMVERS := path/to/vendor/bsp/Module.symvers
```

`KJ7_MODULES_EXTRA_SYMVERS` accepts a space-separated list of files. Android
integration builds all four outputs because the prebuilt packaging rules expect
all four. Source builds remain opt-in; this publication does not change the
device tree, load lists or active prebuilts. A successful compilation still
requires ABI review and hardware tests before replacing shipping modules.

## Licensing

Driver licenses and copyright notices are retained in their source files.
Goodix files declare GPL version 2 or later; ST21 files declare GPL-2.0-only;
the reconstructed panel files and local interface headers declare GPL-2.0.
The GPL version 2 text is provided in `COPYING`. Android makefiles use
Apache-2.0, with the text in `LICENSES/Apache-2.0.txt`.

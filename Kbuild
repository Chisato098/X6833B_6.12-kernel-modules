# SPDX-License-Identifier: GPL-2.0-only
KJ7_MODULES ?= panel-nt37703a panel-rm69220 nfc touch touch-ft3683g flashlight
export KJ7_MODULES

ifneq ($(filter panel-nt37703a panel-rm69220,$(KJ7_MODULES)),)
obj-m += display/mtk_drm_panels/
endif
ifneq ($(filter nfc,$(KJ7_MODULES)),)
obj-m += nfc/st21nfc/
endif
ifneq ($(filter touch,$(KJ7_MODULES)),)
obj-m += touchscreen/gt9916_common/
endif
ifneq ($(filter touch-ft3683g,$(KJ7_MODULES)),)
obj-m += touchscreen/focaltech_ft3683g/
endif
ifneq ($(filter flashlight,$(KJ7_MODULES)),)
obj-m += flashlight/flashlights-aw36515/
endif

# X6833B NXP NFC transport

The starting source is `nfc/` from [NXP's Android 12 NCI driver](https://github.com/NXPNFCProject/NXPNFC_I2CDriver/tree/42b91bc9505fe3994e981ec12a993b117fee59f2/nfc) (GPL-2.0-or-later). V908 uses the earlier `nxp,pn544` GPIO names and `/dev/pn553`. Its fourth ioctl, `NFC_SET_RESET_READ_PENDING`, follows [NXP Android 13](https://github.com/NXPNFCProject/NXPNFC_I2CDriver/tree/0ad5ba738de9373f24720dbaa8946de6d4ab6d20/nfc). The common code checks all four command numbers at compile time. A pending HAL reader handles proprietary responses; otherwise the ioctl may read the response under the read lock.

The 6.12 transport uses one I²C client, a level-high interrupt and the V908 IRQ/VEN/FW pins (GPIOs 1/44/10, I²C3 address 0x28). It bounds transfers, preserves probe deferral, keeps open descriptors valid through unbind and drains transfers before GPIO teardown. The two legacy in-kernel eSE exports have no consumers in the V908 module dependency lists and are omitted. The eSE power ioctls are retained.

The expected output is `nfc_i2c.ko`. Hardware validation is pending: verify HAL open, read cancellation, NCI initialization, tag detection, power cycling and suspend/resume on V908 before enabling it by default.

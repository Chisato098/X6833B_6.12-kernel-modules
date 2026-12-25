/* SPDX-License-Identifier: GPL-2.0-only */
/* Shared with the offline V908 controller protocol tests. */
#ifndef X6833B_NVT_PROTOCOL_H
#define X6833B_NVT_PROTOCOL_H

#ifdef __KERNEL__
#include <linux/errno.h>
#include <linux/types.h>
#else
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
#endif

#define NVT_WIDTH 1080
#define NVT_HEIGHT 2460
#define NVT_SLOTS 10
#define NVT_PACKET_SIZE 65
#define NVT_FW_SIZE 0x22000
#define NVT_FW_INFO_SIZE 38

struct nvt_point {
	u16 x, y;
	u8 pressure;
};

/* V908 trim table entries for the NT36675 map with the 3-byte CRC length. */
static inline bool nvt_supported_trim(const u8 *id)
{
	if (id[4] != 0x66 || id[5] != 0x03)
		return false;
	switch (id[3]) {
	case 0x72:
		return id[0] == 0x0c || id[0] == 0x0d || id[0] == 0x0e || id[0] == 0x20;
	case 0x75:
	case 0x77:
		return true;
	case 0x80:
		return id[0] == 0;
	default:
		return false;
	}
}

static inline unsigned int nvt_be16(const u8 *p)
{
	return (p[0] << 8) | p[1];
}

static inline bool nvt_supported_info(const u8 *info)
{
	/* V908 HX uses F1 reports, 16 x 36 electrodes and no virtual buttons. */
	return info[0] == 0x22 && info[1] == 0xdd && info[2] == 16 && info[3] == 36 &&
	       info[10] == 0 && info[12] == 0xf1 &&
	       ((nvt_be16(info + 4) == NVT_WIDTH && nvt_be16(info + 6) == NVT_HEIGHT) ||
		(nvt_be16(info + 4) == 8 * NVT_WIDTH && nvt_be16(info + 6) == 8 * NVT_HEIGHT));
}

/* F1 reports big-endian coordinates in eighths of a pixel. The first six
 * bytes per contact are ID/status, X high/low, Y high/low and pressure.
 * The Y low byte is not an independent contact width measurement.
 * Decode the complete frame before publishing any slot changes.
 */
static inline int nvt_decode_frame(const u8 *packet, struct nvt_point *points)
{
	unsigned int i, active = 0;
	u8 sum = 0;

	for (i = 0; i < NVT_PACKET_SIZE; i++)
		sum += packet[i];
	if (sum)
		return -EBADMSG;
	for (i = 0; i < NVT_SLOTS; i++) {
		const u8 *p = packet + 6 * i;
		unsigned int state = p[0] & 7;
		unsigned int id = p[0] >> 3;
		unsigned int x, y;
		struct nvt_point *point;

		if (state != 1 && state != 2)
			continue;
		if (!id || id > NVT_SLOTS || (active & (1U << (id - 1))))
			return -EINVAL;
		x = nvt_be16(p + 1);
		y = nvt_be16(p + 3);
		if (x > NVT_WIDTH * 8 || y > NVT_HEIGHT * 8)
			return -ERANGE;
		point = &points[id - 1];
		point->x = x / 8;
		point->y = y / 8;
		point->pressure = p[5] ? p[5] : 1;
		active |= 1U << (id - 1);
	}
	return active;
}
#endif

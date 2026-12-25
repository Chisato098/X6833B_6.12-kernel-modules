// SPDX-License-Identifier: GPL-2.0-only
/* Build on the host without any device or firmware input. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../touchscreen/x6833b/x6833b-nvt-protocol.h"

static void checksum(u8 *p)
{
	u8 sum = 0;

	for (int i = 0; i < NVT_PACKET_SIZE - 1; i++)
		sum += p[i];
	p[NVT_PACKET_SIZE - 1] = -sum;
}

static void contact(u8 *p, unsigned int id, unsigned int state, int x, int y, u8 pressure)
{
	p[0] = (id << 3) | state;
	p[1] = x >> 8;
	p[2] = x;
	p[3] = y >> 8;
	p[4] = y;
	p[5] = pressure;
}

int main(void)
{
	u8 id[] = { 0x0e, 0x52, 0x99, 0x72, 0x66, 3 };
	u8 info[NVT_FW_INFO_SIZE] = { 0x22, 0xdd, 16, 36, 4, 0x38, 9, 0x9c, [12] = 0xf1 };
	u8 frame[NVT_PACKET_SIZE] = { 0 };
	struct nvt_point points[NVT_SLOTS];

	assert(nvt_supported_trim(id));
	id[0] = 3;
	assert(!nvt_supported_trim(id));
	id[3] = 0x75;
	assert(nvt_supported_trim(id));
	id[3] = 0x32;
	id[4] = 0x65;
	assert(!nvt_supported_trim(id));
	assert(nvt_supported_info(info));
	info[4] = 0x21;
	info[5] = 0xc0;
	assert(!nvt_supported_info(info)); /* no mixed scales */
	info[6] = 0x4c;
	info[7] = 0xe0;
	assert(nvt_supported_info(info));
	info[12] = 0;
	assert(!nvt_supported_info(info));
	info[12] = 0xf1;
	info[3] = 35;
	assert(!nvt_supported_info(info));
	assert(nvt_decode_frame(frame, points) == 0);
	for (int i = 0; i < NVT_SLOTS; i++)
		contact(frame + 6 * i, NVT_SLOTS - i, 1, 100 * i * 8 + 7, 250 * i * 8 + 3, i);
	checksum(frame);
	assert(nvt_decode_frame(frame, points) == 0x3ff);
	for (int i = 0; i < NVT_SLOTS; i++) {
		struct nvt_point pt = points[NVT_SLOTS - 1 - i];

		assert(pt.x == 100 * i && pt.y == 250 * i && pt.pressure == (i ? i : 1));
	}
	for (int i = 0; i < NVT_PACKET_SIZE; i++) {
		for (int bit = 0; bit < 8; bit++) {
			frame[i] ^= 1U << bit;
			assert(nvt_decode_frame(frame, points) == -EBADMSG);
			frame[i] ^= 1U << bit;
		}
	}
	memset(frame, 0xff, sizeof(frame));
	contact(frame, 3, 2, 8640, 19680, 255);
	checksum(frame);
	assert(nvt_decode_frame(frame, points) == 4);
	assert(points[2].x == 1080 && points[2].y == 2460 && points[2].pressure == 255);
	contact(frame + 6, 3, 2, 0, 0, 1);
	checksum(frame);
	assert(nvt_decode_frame(frame, points) == -EINVAL);
	contact(frame + 6, 0, 2, 0, 0, 1);
	checksum(frame);
	assert(nvt_decode_frame(frame, points) == -EINVAL);
	contact(frame + 6, 11, 1, 0, 0, 1);
	checksum(frame);
	assert(nvt_decode_frame(frame, points) == -EINVAL);
	contact(frame + 6, 2, 1, 0, 19681, 1);
	checksum(frame);
	assert(nvt_decode_frame(frame, points) == -ERANGE);
	contact(frame, 3, 3, 0, 0, 0);
	contact(frame + 6, 2, 3, 0, 0, 0);
	checksum(frame);
	assert(nvt_decode_frame(frame, points) == 0);
	puts("V908 trim, firmware info, F1 contacts and invalid frames passed");
	return 0;
}

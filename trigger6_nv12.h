/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TRIGGER6_NV12_H
#define TRIGGER6_NV12_H

/* Fixed 1080p NV12 layout. Addresses are always chosen by the kernel. */
#define T6_NV_WIDTH 1920U
#define T6_NV_HEIGHT 1080U
#define T6_NV_Y (T6_NV_WIDTH * T6_NV_HEIGHT)
#define T6_NV_SIZE (T6_NV_Y + T6_NV_Y / 2)
#define T6_NV_PACKET (TRIGGER6_HEADER_SIZE + T6_NV_SIZE)
#ifdef TRIGGER6_VK
/* Keep all three stream slots clear of the BGR scanout on either flip. */
#define T6_NV_BASE (6U * 1024 * 1024)
#define T6_NV_SLOT (3U * 1024 * 1024)
#else
#define T6_NV_BASE 0U
#define T6_NV_SLOT (4U * 1024 * 1024)
#endif
#define T6_NV_STEPS 4U

static inline unsigned int t6_nv_address(unsigned int step)
{
	return T6_NV_BASE + (step % 3) * T6_NV_SLOT;
}

/* Same 12 little-endian words as the five raw NV12 flips in the JUA365
 * trace. The second copy of the Y address is intentional (word 7).
 */
static inline void t6_nv_header(unsigned char *packet, unsigned int step)
{
	unsigned int y = t6_nv_address(step) + TRIGGER6_HEADER_SIZE;
	unsigned int pitch = T6_NV_WIDTH | (T6_NV_WIDTH << 16);
	unsigned int words[] = {3, T6_NV_SIZE, step + 2, 6, pitch,
				y, y + T6_NV_Y, y, 6, 0, 0, 0};
	unsigned int i;

	for (i = 0; i < 12; i++) {
		packet[4*i] = words[i];
		packet[4*i+1] = words[i] >> 8;
		packet[4*i+2] = words[i] >> 16;
		packet[4*i+3] = words[i] >> 24;
	}
}

static inline void t6_nv_pattern(unsigned char *packet, unsigned int step)
{
	static const unsigned char bars[8][3] = {
		{235,128,128}, {210,16,146}, {170,166,16}, {145,54,34},
		{106,202,222}, {81,90,240}, {41,240,110}, {16,128,128}
	};
	unsigned char *luma = packet + TRIGGER6_HEADER_SIZE;
	unsigned char *uv = luma + T6_NV_Y;
	unsigned int x, row;

	t6_nv_header(packet, step);
	for (x = 0; x < T6_NV_WIDTH; x += 2) {
		unsigned int col = x / 240;
		const unsigned char *color = bars[step == 2 ? 7 - col : col];

		luma[x] = luma[x+1] = step == 1 ? 16 + col * 31 : color[0];
		uv[x] = step == 1 ? 128 : color[1];
		uv[x+1] = step == 1 ? 128 : color[2];
	}
	for (row = 1; row < T6_NV_HEIGHT; row++)
		memcpy(luma + row * T6_NV_WIDTH, luma, T6_NV_WIDTH);
	for (row = 1; row < T6_NV_HEIGHT / 2; row++)
		memcpy(uv + row * T6_NV_WIDTH, uv, T6_NV_WIDTH);
	if (step == 3) {
		/* A white horizontal stripe distinguishes the reused first slot. */
		memset(luma + 480 * T6_NV_WIDTH, 235, 120 * T6_NV_WIDTH);
		memset(uv + 240 * T6_NV_WIDTH, 128, 60 * T6_NV_WIDTH);
	}
}
#endif

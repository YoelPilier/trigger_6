// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "trigger6_layout.h"

static void check(unsigned int width, unsigned int height, unsigned int cpp)
{
	unsigned int pitch = width * cpp, rows = trigger6_rows(pitch);
	unsigned int total = TRIGGER6_HEADER_SIZE + pitch * height;
	unsigned char *frame = calloc(total, 1);
	unsigned int offset = 0;
	unsigned int top = rows - 1, bottom = height - 1;

	assert(frame && rows);
	for (unsigned int first = 0; first < height; first += rows) {
		unsigned int end = first + rows < height ? first + rows : height;
		unsigned int size = (end - first) * pitch + (first ? 0 : TRIGGER6_HEADER_SIZE);

		assert(size <= TRIGGER6_MAX_TRANSFER_LENGTH);
		for (unsigned int y = first; y < end; y++) {
			unsigned int start = trigger6_raw_offset(first, pitch, cpp, 1, y);

			assert(offset + start == TRIGGER6_HEADER_SIZE + y * pitch + cpp);
			assert(start + pitch - cpp <= size);
			if (y >= top && y < bottom)
				memset(frame + offset + start, 1, pitch - 2 * cpp);
		}
		offset += size;
	}
	assert(offset == total);
	for (unsigned int i = 0; i < TRIGGER6_HEADER_SIZE; i++)
		assert(!frame[i]);
	for (unsigned int y = 0; y < height; y++)
		for (unsigned int x = 0; x < pitch; x++)
			assert(frame[TRIGGER6_HEADER_SIZE + pitch * y + x] ==
			       (y >= top && y < bottom && x >= cpp && x < pitch - cpp));
	free(frame);
}

static void check_updates(unsigned int width, unsigned int height)
{
	unsigned int pitch = width * 3, rows = trigger6_rows(pitch);

	for (unsigned int top = 0; top < height; top++) {
		unsigned int bottom = top + 2 * rows + 1;
		unsigned int next = 0x60 + top * pitch;

		if (bottom > height)
			bottom = height;
		for (unsigned int y = top; y < bottom;) {
			unsigned int strip = y / rows * rows;
			unsigned int end = strip + rows;
			struct trigger6_span span;

			if (end > bottom)
				end = bottom;
			span = trigger6_row_span(strip, pitch, y, end);
			assert(span.address == next);
			assert(span.offset == (strip ? 0 : 48) + (y - strip) * pitch);
			assert(span.offset + span.length <= TRIGGER6_MAX_TRANSFER_LENGTH);
			assert(span.length == (end - y) * pitch);
			next += span.length;
			y = end;
		}
		assert(next == 0x60 + bottom * pitch);
	}
}

static void check_pointer_and_video(void)
{
	const struct trigger6_clip rects[] = {
		{32, 144, 912, 640},     /* video */
		{1760, 984, 1792, 1016}, /* old pointer */
		{1780, 992, 1812, 1024}, /* new pointer */
	};
	unsigned int rows = trigger6_rows(1920 * 3), dirty = 0, pixels = 0;

	for (unsigned int y = 0; y < 1080; y += rows) {
		struct trigger6_damage d = {0};

		for (unsigned int i = 0; i < sizeof(rects) / sizeof(rects[0]); i++)
			trigger6_add_clip(&d, 1920, y, y + rows, rects[i]);
		dirty += d.end - d.first;
		for (unsigned int i = 0; i < d.count; i++) {
			struct trigger6_clip c = d.clips[i];

			assert(c.top >= y && c.bottom <= y + rows);
			pixels += (c.right - c.left) * (c.bottom - c.top);
		}
	}
	assert(dirty == 496 + 40);
	assert(pixels == 880 * 496 + 2 * 32 * 32);
}

static void check_overflow(void)
{
	struct trigger6_damage d = {0};

	for (unsigned int i = 0; i <= TRIGGER6_MAX_CLIPS; i++)
		trigger6_add_clip(&d, 1920, 34, 51,
				  (struct trigger6_clip){i, 34 + i, i + 1, 35 + i});
	assert(d.count == 1 && d.first == 34 && d.end == 35 + TRIGGER6_MAX_CLIPS);
	assert(d.clips[0].left == 0 && d.clips[0].right == 1920);
	assert(d.clips[0].top == d.first && d.clips[0].bottom == d.end);
}

static void check_merge(void)
{
	unsigned char cached[48] = {0}, src[48] = {0};
	struct trigger6_clip clip = {1, 34, 3, 38};
	struct trigger6_damage changed = {0};

	/* Four rows, two active pixels and untouched neighbouring columns. */
	src[0] = src[9] = 9;
	trigger6_merge_rows(cached + 3, src + 3, 12, &clip, &changed);
	assert(!changed.count && !cached[0] && !cached[9]);
	src[15] = 17;
	src[44] = 23;
	trigger6_merge_rows(cached + 3, src + 3, 12, &clip, &changed);
	assert(changed.count && changed.first == 35 && changed.end == 38);
	assert(cached[15] == 17 && cached[44] == 23 && !cached[9]);
	src[3] = 1;
	trigger6_merge_rows(cached + 3, src + 3, 12, &clip, &changed);
	assert(changed.first == 34 && changed.end == 38);
	changed = (struct trigger6_damage){0};
	trigger6_merge_rows(cached + 3, src + 3, 12, &clip, &changed);
	assert(!changed.count);
}

#include "trigger6_nv12.h"

static unsigned int read_word(const unsigned char *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (unsigned int)p[3] << 24;
}

static void check_nv12(void)
{
	unsigned char *packet = malloc(T6_NV_PACKET);
	unsigned char *vram = calloc(1, T6_NV_BASE + 3 * T6_NV_SLOT);
#ifdef TRIGGER6_VK
	const unsigned int bases[] = {0x600000, 0x900000, 0xc00000, 0x600000};
	const unsigned int bgr_end = TRIGGER6_PIXEL_ADDRESS + 3 * T6_NV_Y;
#else
	const unsigned int bases[] = {0, 0x400000, 0x800000, 0};
#endif

	assert(packet && vram && T6_NV_PACKET == 3110448 && T6_NV_STEPS == 4);
	#ifdef TRIGGER6_VK
	memset(vram, 0xa5, bgr_end);
#endif
	for (unsigned int n = 0; n < T6_NV_STEPS; n++) {
		unsigned int base = bases[n], y = base + 48, uv = y + 2073600;
		unsigned int expected[] = {3, 3110400, n+2, 6, 0x07800780,
					   y, uv, y, 6, 0, 0, 0};
		assert(t6_nv_address(n) == base);
		assert(base + T6_NV_PACKET <= 16U * 1024 * 1024);
#ifdef TRIGGER6_VK
		assert(base >= bgr_end);
#endif
		t6_nv_pattern(packet, n);
		for (unsigned int j = 0; j < 12; j++)
			assert(read_word(packet + 4*j) == expected[j]);
		for (unsigned int off = 0; off < T6_NV_PACKET;) {
			unsigned int len = T6_NV_PACKET - off;
			if (len > 102400)
				len = 102400;
			assert(off + len <= T6_NV_SLOT);
			memcpy(vram + base + off, packet + off, len);
			off += len;
		}
		assert(!memcmp(vram + base, packet, T6_NV_PACKET));
		assert(vram[y] == (n == 1 || n == 2 ? 16 : 235));
		assert(vram[uv] == 128 && vram[uv+1] == 128);
		if (n == 0) {
			assert(vram[y+1200] == 81);
			assert(vram[uv+1200] == 90 && vram[uv+1201] == 240);
		}
		if (n == 3) {
			assert(vram[y+540*1920+1200] == 235);
			assert(vram[uv+270*1920+1200] == 128);
			assert(vram[y+600*1920+1200] == 81);
			assert(vram[bases[1]+48+540*1920+1200] == 171);
			assert(vram[bases[2]+48] == 16);
		}
	}
	#ifdef TRIGGER6_VK
	/* Switching back after any of the three slots must preserve NV12. */
	for (unsigned int i = 0; i < bgr_end; i++)
		assert(vram[i] == 0xa5);
	memset(vram, 0x5a, bgr_end);
	for (unsigned int n = 1; n <= 3; n++) {
		t6_nv_pattern(packet, n);
		assert(!memcmp(vram + bases[n], packet, T6_NV_PACKET));
	}
#endif
	free(packet);
	free(vram);
}

int main(void)
{
	assert(TRIGGER6_PIXEL_ADDRESS + 1920 * 1080 * 3 < 8U * 1024 * 1024);
	assert(TRIGGER6_NV12_Y == 0x900030);
	assert(TRIGGER6_NV12_UV == 0xafa430);
	assert(TRIGGER6_NV12_END <= 16U * 1024 * 1024);
	check_nv12();
	{
		unsigned char src[128] = {0}, dst[128] = {0};

		assert(!trigger6_snapshot_merge(dst, src, sizeof(src)));
		src[127] = 1;
		assert(trigger6_snapshot_merge(dst, src, sizeof(src)));
		assert(!memcmp(dst, src, sizeof(src)));
		assert(!trigger6_snapshot_merge(dst, src, sizeof(src)));
		src[0] = 255;
		assert(trigger6_snapshot_merge(dst, src, sizeof(src)));
		assert(!memcmp(dst, src, sizeof(src)));
	}
	for (unsigned int x = 0; x < 1920; x++) {
		struct trigger6_clip c = trigger6_snapshot_clip(
			(struct trigger6_clip){x, 7, x + 1, 9}, 1920);

		assert(c.left <= x && c.right > x && c.right <= 1920);
		assert(!(c.left % 16) && !(c.right % 16));
		assert(c.top == 7 && c.bottom == 9);
	}
	assert(trigger6_snapshot_clip((struct trigger6_clip){1365, 0, 1366, 1}, 1366).right == 1366);
	check_merge();
	/* Niri status bar, exact worker threshold, missing scratch, opt-out. */
	assert(trigger6_can_compare(1920 * 43, 1, 1));
	assert(trigger6_can_compare(131071, 1, 1));
	assert(!trigger6_can_compare(131072, 1, 1));
	assert(!trigger6_can_compare(1920 * 1080, 1, 1));
	assert(!trigger6_can_compare(32 * 32, 1, 0));
	assert(!trigger6_can_compare(32 * 32, 0, 1));
	assert(trigger6_worker_count(32 * 32, 4, 8) == 1);
	assert(trigger6_worker_count(1920 * 1080, 4, 8) == 4);
	assert(trigger6_worker_count(1920 * 1080, 1, 8) == 1);
	assert(trigger6_worker_count(1920 * 1080, 8, 2) == 2);
	assert(trigger6_worker_count(1920 * 1080, 0, 8) == 1);
	/* Small pointer updates versus a video, scattered damage and a modeset. */
	assert(trigger6_small_update(3, 32, 1080));
	assert(trigger6_small_update(1, 1, 1080));
	assert(!trigger6_small_update(4, 32, 1080));
	assert(!trigger6_small_update(30, 496, 1080));
	assert(!trigger6_small_update(3, 80, 480));
	assert(!trigger6_small_update(1, 32, 32));
	assert(!trigger6_small_update(0, 0, 1080));
	check_pointer_and_video();
	check_overflow();
	check_updates(1366, 768);
	check_updates(1920, 1080);
	check_updates(4096, 4096);
	check(640, 480, 3);
	check(1366, 768, 3);
	check(1920, 1080, 3);
	check(1920, 1080, 4);
	assert(trigger6_rows(1920 * 4) == 13);
	assert(TRIGGER6_PIXEL_ADDRESS + 1920 * 1080 * 4 < 8 * 1024 * 1024);
	check(1920, 34, 3);
	check(4096, 4096, 3);
	return 0;
}

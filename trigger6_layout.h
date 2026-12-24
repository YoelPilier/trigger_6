// SPDX-License-Identifier: GPL-2.0-only
#ifndef TRIGGER6_LAYOUT_H
#define TRIGGER6_LAYOUT_H

#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

#define TRIGGER6_MAX_TRANSFER_LENGTH 0x19000
#define TRIGGER6_HEADER_SIZE 48
#define TRIGGER6_COMMAND_ADDRESS 0x30
#define TRIGGER6_PIXEL_ADDRESS (TRIGGER6_COMMAND_ADDRESS + TRIGGER6_HEADER_SIZE)

struct trigger6_span {
	unsigned int address;
	unsigned int offset;
	unsigned int length;
};

static inline unsigned int trigger6_rows(unsigned int pitch)
{
	return (TRIGGER6_MAX_TRANSFER_LENGTH - TRIGGER6_HEADER_SIZE) / pitch;
}

/* Only the first strip starts with a video header. */
static inline unsigned int trigger6_raw_offset(unsigned int first_row,
					     unsigned int pitch, unsigned int cpp,
					     unsigned int x, unsigned int y)
{
	return (first_row ? 0 : TRIGGER6_HEADER_SIZE) +
	       (y - first_row) * pitch + x * cpp;
}

static inline unsigned int trigger6_pixel_offset(unsigned int first_row,
					       unsigned int pitch,
					       unsigned int x, unsigned int y)
{
	return trigger6_raw_offset(first_row, pitch, 3, x, y);
}

/* A partial write owns complete rows. Unchanged columns come from the cache. */
static inline struct trigger6_span
trigger6_row_span(unsigned int strip_y, unsigned int pitch,
		  unsigned int first, unsigned int end)
{
	return (struct trigger6_span) {
		.address = TRIGGER6_PIXEL_ADDRESS + first * pitch,
		.offset = trigger6_pixel_offset(strip_y, pitch, 0, first),
		.length = (end - first) * pitch,
	};
}

/* Bound the cost of handling fragmented compositor damage. When the list
 * fills up, convert the affected band of this strip at full width.
 */
#define TRIGGER6_MAX_CLIPS 8
struct trigger6_clip {
	unsigned int left, top, right, bottom;
};

/* Input has already been copied out of the WC mapping. Never compare
 * device memory directly or skip a changed byte, including the last pixel.
 */
static inline int trigger6_snapshot_merge(unsigned char *dst, const unsigned char *src,
					 unsigned int len)
{
	if (!memcmp(dst, src, len))
		return 0;
	memcpy(dst, src, len);
	return 1;
}

/* Expand 32-bit snapshot reads to 64-byte boundaries within the row.
 * Workers own disjoint rows, even when adjacent clips overlap.
 */
static inline struct trigger6_clip trigger6_snapshot_clip(struct trigger6_clip c,
							  unsigned int width)
{
	c.left &= ~15U;
	c.right = (c.right + 15U) & ~15U;
	if (c.right > width)
		c.right = width;
	return c;
}

struct trigger6_damage {
	unsigned int first, end, count;
	struct trigger6_clip clips[TRIGGER6_MAX_CLIPS];
};

static inline void trigger6_add_clip(struct trigger6_damage *damage,
				    unsigned int width, unsigned int strip_y,
				    unsigned int strip_end, struct trigger6_clip clip)
{
	if (clip.top < strip_y)
		clip.top = strip_y;
	if (clip.bottom > strip_end)
		clip.bottom = strip_end;
	if (clip.bottom <= clip.top || clip.right <= clip.left)
		return;

	if (!damage->count || clip.top < damage->first)
		damage->first = clip.top;
	if (clip.bottom > damage->end)
		damage->end = clip.bottom;

	if (damage->count == TRIGGER6_MAX_CLIPS) {
		damage->count = 1;
		damage->clips[0] = (struct trigger6_clip) {
			0, damage->first, width, damage->end
		};
	} else {
		damage->clips[damage->count++] = clip;
	}
}

/* Each raw row write has a device-side cost, even if it is short.
 * A 32-row pointer can straddle three 17-row strips at 1080p.
 */
#define TRIGGER6_MAX_ROW_WRITES 3

static inline int trigger6_small_update(unsigned int writes, unsigned int rows,
					 unsigned int height)
{
	return writes && writes <= TRIGGER6_MAX_ROW_WRITES &&
	       rows && rows <= height / 8;
}

/* Only worker zero owns a scratch strip. Larger updates go straight into
 * the payload buffers without a second pass over video-sized regions.
 */
#define TRIGGER6_SINGLE_WORKER_LIMIT (128U * 1024)

static inline int trigger6_can_compare(unsigned int pixels, int enabled, int scratch)
{
	return enabled && scratch && pixels < TRIGGER6_SINGLE_WORKER_LIMIT;
}

/* Compare only converted bytes. The other columns remain in the USB cache.
 * Accumulate the tightest contiguous row range across overlapping clips.
 */
static inline void trigger6_merge_rows(unsigned char *cached, const unsigned char *src,
				       unsigned int pitch, const struct trigger6_clip *clip,
				       struct trigger6_damage *changed)
{
	unsigned int len = (clip->right - clip->left) * 3;
	unsigned int y;

	for (y = clip->top; y < clip->bottom; y++) {
		if (memcmp(cached, src, len)) {
			memcpy(cached, src, len);
			if (!changed->count || y < changed->first)
				changed->first = y;
			if (y + 1 > changed->end)
				changed->end = y + 1;
			changed->count = 1;
		}
		if (y + 1 < clip->bottom) {
			cached += pitch;
			src += pitch;
		}
	}
}

/* Keep decoded 1080p NV12 separate from BGR24 and JPEG inputs.
 * Retain the low address bits of the verified single-frame destination.
 */
#define TRIGGER6_NV12_Y  (9U * 1024 * 1024 + 0x30)
#define TRIGGER6_NV12_UV (TRIGGER6_NV12_Y + 1920U * 1080)
#define TRIGGER6_NV12_END (TRIGGER6_NV12_UV + 1920U * 540)

#define TRIGGER6_MAX_WORKERS 4

static inline unsigned int trigger6_worker_count(unsigned int pixels,
						 unsigned int limit, unsigned int cpus)
{
	unsigned int count = 1 + pixels / TRIGGER6_SINGLE_WORKER_LIMIT;

	if (count > TRIGGER6_MAX_WORKERS)
		count = TRIGGER6_MAX_WORKERS;
	if (count > limit)
		count = limit;
	if (count > cpus)
		count = cpus;
	return count ? count : 1;
}

#endif

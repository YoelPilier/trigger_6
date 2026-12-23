// SPDX-License-Identifier: GPL-2.0-only
#ifndef TRIGGER6_LAYOUT_H
#define TRIGGER6_LAYOUT_H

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
static inline unsigned int trigger6_pixel_offset(unsigned int first_row,
					       unsigned int pitch,
					       unsigned int x, unsigned int y)
{
	return (first_row ? 0 : TRIGGER6_HEADER_SIZE) +
	       (y - first_row) * pitch + x * 3;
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

#define TRIGGER6_MAX_WORKERS 4

static inline unsigned int trigger6_worker_count(unsigned int pixels,
						 unsigned int limit, unsigned int cpus)
{
	unsigned int count = 1 + pixels / (128 * 1024);

	if (count > TRIGGER6_MAX_WORKERS)
		count = TRIGGER6_MAX_WORKERS;
	if (count > limit)
		count = limit;
	if (count > cpus)
		count = cpus;
	return count ? count : 1;
}

#endif

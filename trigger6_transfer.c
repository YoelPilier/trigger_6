// SPDX-License-Identifier: GPL-2.0-only

#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/workqueue.h>
#include <drm/drm_damage_helper.h>
#include <drm/drm_format_helper.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_gem_atomic_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>

#include "trigger6.h"
#include "trigger6_layout.h"

static_assert(sizeof(struct trigger6_video_header) == TRIGGER6_HEADER_SIZE);
static_assert(sizeof(struct trigger6_session) == 32);

static bool partial;
module_param(partial, bool, 0644);
MODULE_PARM_DESC(partial, "Use BGR24 row writes for small updates on primary output");

static unsigned int workers = TRIGGER6_MAX_WORKERS;
module_param(workers, uint, 0644);
MODULE_PARM_DESC(workers, "Maximum conversion workers including the caller (1-4)");

struct trigger6_worker {
	struct work_struct work;
	struct trigger6_device *dev;
	struct drm_shadow_plane_state *shadow;
	struct drm_format_conv_state format;
};

static void trigger6_convert(struct work_struct *work);

/* Each pair owns a contiguous strip of scanlines, including unchanged pixels. */
struct trigger6_chunk {
	struct urb *session;
	struct urb *payload;
	/* Non-owning view into payload. Only one URB uses this buffer at a time. */
	struct urb *rows;
	struct drm_rect strip;
	struct trigger6_damage damage;
};

static void trigger6_complete(struct urb *urb)
{
	struct trigger6_device *dev = urb->context;

	if (!urb->status && urb->actual_length == urb->transfer_buffer_length)
		return;
	atomic_set(&dev->transfer_error, 1);
	atomic64_inc(&dev->usb_errors);
	if (urb->status != -ENOENT && urb->status != -ESHUTDOWN)
		drm_err_ratelimited(&dev->drm, "USB completion: %d\n", urb->status);
}

void trigger6_free_frame(struct trigger6_device *dev)
{
	unsigned int i;

	usb_kill_anchored_urbs(&dev->pending);
	for (i = 0; i < dev->count; i++) {
		usb_free_urb(dev->chunks[i].session);
		usb_free_urb(dev->chunks[i].rows);
		usb_free_urb(dev->chunks[i].payload);
	}
	if (dev->workers) {
		for (i = 0; i < TRIGGER6_MAX_WORKERS; i++)
			drm_format_conv_state_release(&dev->workers[i].format);
		kfree(dev->workers);
		dev->workers = NULL;
	}
	usb_free_urb(dev->flip_session);
	usb_free_urb(dev->flip);
	dev->flip_session = NULL;
	dev->flip = NULL;
	kfree(dev->chunks);
	dev->chunks = NULL;
	dev->count = 0;
	dev->valid = false;
}

static struct urb *trigger6_alloc(struct trigger6_device *dev, unsigned int size)
{
	struct urb *urb = usb_alloc_urb(0, GFP_KERNEL);
	void *buf;

	if (!urb)
		return NULL;
	buf = kzalloc(size, GFP_KERNEL);
	if (!buf) {
		usb_free_urb(urb);
		return NULL;
	}
	usb_fill_bulk_urb(urb, interface_to_usbdev(dev->intf), dev->pipe, buf,
			  size, trigger6_complete, dev);
	urb->transfer_flags |= URB_FREE_BUFFER;
	return urb;
}

static void trigger6_set_session(struct urb *urb, u32 address, u32 total,
				 u32 offset, u32 length)
{
	struct trigger6_session *session = urb->transfer_buffer;

	session->payload_length = cpu_to_le32(total);
	session->dest_addr = cpu_to_le32(address);
	session->fragment_length = cpu_to_le32(length);
	session->offset = cpu_to_le32(offset);
}

static int trigger6_prepare(struct trigger6_device *dev, unsigned int width,
			    unsigned int height)
{
	struct trigger6_video_header *hdr;
	unsigned int pitch = width * 3;
	unsigned int total = sizeof(*hdr) + height * pitch;
	unsigned int rows = trigger6_rows(pitch);
	unsigned int count = DIV_ROUND_UP(height, rows);
	unsigned int i, y = 0;

	trigger6_free_frame(dev);
	dev->chunks = kcalloc(count, sizeof(*dev->chunks), GFP_KERNEL);
	if (!dev->chunks)
		return -ENOMEM;
	dev->count = count;
	dev->width = width;
	dev->height = height;
	dev->workers = kcalloc(TRIGGER6_MAX_WORKERS, sizeof(*dev->workers), GFP_KERNEL);
	if (!dev->workers)
		goto fail;
	for (i = 0; i < TRIGGER6_MAX_WORKERS; i++) {
		struct trigger6_worker *worker = &dev->workers[i];

		worker->dev = dev;
		INIT_WORK(&worker->work, trigger6_convert);
		if (!drm_format_conv_state_reserve(&worker->format, width * 8 + 128,
						   GFP_KERNEL))
			goto fail;
	}

	for (i = 0; i < count; i++) {
		struct trigger6_chunk *chunk = &dev->chunks[i];
		unsigned int lines = min(rows, height - y);
		unsigned int len = lines * pitch + (i ? 0 : sizeof(*hdr));

		chunk->strip = DRM_RECT_INIT(0, y, width, lines);
		chunk->session = trigger6_alloc(dev, sizeof(struct trigger6_session));
		chunk->payload = trigger6_alloc(dev, len);
		chunk->rows = usb_alloc_urb(0, GFP_KERNEL);
		if (!chunk->session || !chunk->payload || !chunk->rows)
			goto fail;
		y += lines;
	}

	hdr = dev->chunks[0].payload->transfer_buffer;
	hdr->type = cpu_to_le32(3);
	hdr->data_length = cpu_to_le32(total);
	hdr->sequence_counter = cpu_to_le32(1);
	hdr->unk4 = cpu_to_le32(9);
	hdr->width = cpu_to_le16(pitch);
	hdr->start_address = cpu_to_le32(TRIGGER6_PIXEL_ADDRESS);
	hdr->end_address = cpu_to_le32(TRIGGER6_PIXEL_ADDRESS);
	hdr->image_format = cpu_to_le32(TRIGGER6_BGR24_FORMAT);

	dev->flip_session = trigger6_alloc(dev, sizeof(struct trigger6_session));
	dev->flip = trigger6_alloc(dev, sizeof(*hdr));
	if (!dev->flip_session || !dev->flip)
		goto fail;
	trigger6_set_session(dev->flip_session, TRIGGER6_COMMAND_ADDRESS,
			     sizeof(*hdr), 0, sizeof(*hdr));
	memcpy(dev->flip->transfer_buffer, hdr, sizeof(*hdr));
	return 0;
fail:
	trigger6_free_frame(dev);
	return -ENOMEM;
}

static int trigger6_submit(struct trigger6_device *dev, struct urb *urb)
{
	int ret;

	usb_anchor_urb(urb, &dev->pending);
	ret = usb_submit_urb(urb, GFP_KERNEL);
	if (ret)
		usb_unanchor_urb(urb);
	return ret;
}

static int trigger6_send_pair(struct trigger6_device *dev,
			      struct urb *session, struct urb *data)
{
	int ret = trigger6_submit(dev, session);

	return ret ? ret : trigger6_submit(dev, data);
}

/* Keep distant updates separate, e.g. a pointer and a playing video. */
static bool trigger6_plan_damage(struct trigger6_device *dev,
					 const struct drm_plane_state *state,
					 const struct drm_plane_state *old_state)
{
	struct drm_atomic_helper_damage_iter iter;
	unsigned int rows = trigger6_rows(dev->width * 3);
	unsigned int i, dirty = 0, writes = 0;
	struct drm_rect rect, bounds = DRM_RECT_INIT(0, 0, dev->width, dev->height);

	for (i = 0; i < dev->count; i++)
		dev->chunks[i].damage = (struct trigger6_damage){};

	if (!dev->valid) {
		for (i = 0; i < dev->count; i++) {
			struct trigger6_chunk *chunk = &dev->chunks[i];

			trigger6_add_clip(&chunk->damage, dev->width,
					  chunk->strip.y1, chunk->strip.y2,
					  (struct trigger6_clip){0, 0, dev->width, dev->height});
		}
		return false;
	}

	drm_atomic_helper_damage_iter_init(&iter, old_state, state);
	drm_atomic_for_each_plane_damage(&iter, &rect) {
		if (!drm_rect_intersect(&rect, &bounds))
			continue;
		for (i = rect.y1 / rows; i <= (rect.y2 - 1) / rows; i++) {
			struct trigger6_chunk *chunk = &dev->chunks[i];
			struct trigger6_clip clip = {rect.x1, rect.y1, rect.x2, rect.y2};

			trigger6_add_clip(&chunk->damage, dev->width,
					  chunk->strip.y1, chunk->strip.y2, clip);
		}
	}
	for (i = 0; i < dev->count; i++) {
		const struct trigger6_damage *damage = &dev->chunks[i].damage;

		if (damage->count) {
			writes++;
			dirty += damage->end - damage->first;
		}
	}
	return trigger6_small_update(writes, dirty, dev->height);
}

/* A worker owns an entire strip, including any overlapping damage clips.
 * The dma-buf stays mapped until all workers have returned.
 */
static void trigger6_convert(struct work_struct *work)
{
	struct trigger6_worker *worker = container_of(work, struct trigger6_worker, work);
	struct trigger6_device *dev = worker->dev;
	struct drm_shadow_plane_state *shadow = worker->shadow;
	struct drm_framebuffer *fb = shadow->base.fb;
	unsigned int pitch = fb->width * 3;
	unsigned int i;

	while ((i = atomic_fetch_inc(&dev->next_strip)) < dev->count) {
		struct trigger6_chunk *chunk = &dev->chunks[i];
		const struct trigger6_damage *damage = &chunk->damage;
		unsigned int j;

		for (j = 0; j < damage->count; j++) {
			const struct trigger6_clip *box = &damage->clips[j];
			struct drm_rect clip = {
				.x1 = box->left, .y1 = box->top,
				.x2 = box->right, .y2 = box->bottom,
			};
			struct iosys_map dst = IOSYS_MAP_INIT_VADDR(chunk->payload->transfer_buffer);

			iosys_map_incr(&dst, trigger6_pixel_offset(chunk->strip.y1,
								   pitch, clip.x1, clip.y1));
			/* Single opaque output. Drop alpha and normalize to BGR bytes. */
			if (fb->format->format == DRM_FORMAT_ABGR8888 ||
			    fb->format->format == DRM_FORMAT_XBGR8888)
				drm_fb_xrgb8888_to_bgr888(&dst, &pitch, &shadow->data[0],
							  fb, &clip, &worker->format);
			else
				drm_fb_xrgb8888_to_rgb888(&dst, &pitch, &shadow->data[0],
							  fb, &clip, &worker->format);
		}
	}
}

static unsigned int trigger6_convert_frame(struct trigger6_device *dev,
					   struct drm_shadow_plane_state *shadow)
{
	unsigned int i, j, pixels = 0, count;

	for (i = 0; i < dev->count; i++) {
		const struct trigger6_damage *damage = &dev->chunks[i].damage;

		for (j = 0; j < damage->count; j++) {
			const struct trigger6_clip *c = &damage->clips[j];

			pixels += (c->right - c->left) * (c->bottom - c->top);
		}
	}
	count = trigger6_worker_count(pixels, READ_ONCE(workers), num_online_cpus());
	atomic_set(&dev->next_strip, 0);
	for (i = 0; i < count; i++) {
		dev->workers[i].shadow = shadow;
		if (i)
			queue_work(system_unbound_wq, &dev->workers[i].work);
	}
	trigger6_convert(&dev->workers[0].work);
	for (i = 1; i < count; i++)
		flush_work(&dev->workers[i].work);
	for (i = 0; i < count; i++)
		dev->workers[i].shadow = NULL;
	return pixels;
}

int trigger6_update_frame(struct trigger6_device *dev,
			  struct drm_plane_state *state,
			  const struct drm_plane_state *old_state)
{
	struct drm_shadow_plane_state *shadow = to_drm_shadow_plane_state(state);
	struct drm_framebuffer *fb = state->fb;
	unsigned int pitch = fb->width * 3;
	unsigned int total = TRIGGER6_HEADER_SIZE + pitch * fb->height;
	unsigned int i, bytes = 0, pixels = 0;
	u64 start = ktime_get_ns(), wait, convert = 0, stamp;
	bool use_rows;
	int ret;

	/* Only reuse the strips after USB has returned ownership of all buffers. */
	if (!usb_wait_anchor_empty_timeout(&dev->pending, 1000)) {
		usb_kill_anchored_urbs(&dev->pending);
		dev->valid = false;
		return -ETIMEDOUT;
	}

	wait = ktime_get_ns() - start;
	if (!dev->chunks || dev->width != fb->width || dev->height != fb->height) {
		ret = trigger6_prepare(dev, fb->width, fb->height);
		if (ret)
			return ret;
	}
	if (atomic_xchg(&dev->transfer_error, 0))
		dev->valid = false;
	use_rows = trigger6_plan_damage(dev, state, old_state);
	use_rows = use_rows && READ_ONCE(partial);
	dev->valid = false;

	ret = drm_gem_fb_begin_cpu_access(fb, DMA_FROM_DEVICE);
	if (ret)
		return ret;
	stamp = ktime_get_ns();
	pixels = trigger6_convert_frame(dev, shadow);
	convert = ktime_get_ns() - stamp;
	drm_gem_fb_end_cpu_access(fb, DMA_FROM_DEVICE);

	/* Queue the complete transfer without pausing for framebuffer reads. */
	for (i = 0; i < dev->count; i++) {
		struct trigger6_chunk *chunk = &dev->chunks[i];
		const struct trigger6_damage *damage = &chunk->damage;
		struct urb *payload = chunk->payload;

		if (use_rows && !damage->count)
			continue;
		if (use_rows) {
			struct trigger6_span span;

			span = trigger6_row_span(chunk->strip.y1, pitch,
						 damage->first, damage->end);
			payload = chunk->rows;
			usb_fill_bulk_urb(payload, interface_to_usbdev(dev->intf), dev->pipe,
					  chunk->payload->transfer_buffer + span.offset,
					  span.length, trigger6_complete, dev);
			trigger6_set_session(chunk->session, span.address, span.length,
					     0, span.length);
		} else {
			trigger6_set_session(chunk->session, TRIGGER6_COMMAND_ADDRESS,
					     total, bytes, payload->transfer_buffer_length);
		}
		ret = trigger6_send_pair(dev, chunk->session, payload);
		if (ret)
			break;
		bytes += payload->transfer_buffer_length;
	}
	/* The command follows the row writes on the same ordered bulk endpoint. */
	if (!ret && use_rows) {
		ret = trigger6_send_pair(dev, dev->flip_session, dev->flip);
		bytes += TRIGGER6_HEADER_SIZE;
	}
	if (!ret) {
		dev->valid = true;
		atomic64_add(pixels, &dev->pixels);
		atomic64_add(wait, &dev->wait_ns);
		atomic64_add(convert, &dev->convert_ns);
		atomic64_add(ktime_get_ns() - start, &dev->update_ns);
		atomic64_add(bytes, &dev->payload_bytes);
		if (use_rows)
			atomic64_inc(&dev->partial_frames);
		atomic64_inc(&dev->frames);
	}
	return ret;
}

// SPDX-License-Identifier: GPL-2.0-only

#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/workqueue.h>
#include <drm/drm_damage_helper.h>
#include <drm/drm_format_helper.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_gem_atomic_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#ifdef TRIGGER6_VK
#include <drm/drm_gem.h>
#include <drm/drm_cache.h>
#endif

#include "trigger6.h"
#include "trigger6_layout.h"

static_assert(sizeof(struct trigger6_video_header) == TRIGGER6_HEADER_SIZE);
static_assert(sizeof(struct trigger6_session) == 32);

#ifdef TRIGGER6_RGB32
static bool rgb32;
module_param(rgb32, bool, 0644);
MODULE_PARM_DESC(rgb32, "Test BGRX at 1920x1080, full frames only");
#endif

static inline unsigned int trigger6_cpp(struct trigger6_device *dev)
{
#ifdef TRIGGER6_RGB32
	return dev->cpp;
#else
	return 3;
#endif
}

#ifdef TRIGGER6_MAIN
static bool skip_unchanged = true;
module_param(skip_unchanged, bool, 0644);
MODULE_PARM_DESC(skip_unchanged, "Suppress identical small BGR24 updates even in full-frame mode");
#endif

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
	u8 *scratch;
	bool compare;
#ifdef TRIGGER6_VK
	bool different;
#endif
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

#ifdef TRIGGER6_JPEG_TRIAL
	dev->showing_bars = false;
#ifdef TRIGGER6_STREAM
	dev->streaming = false;
	wake_up_all(&dev->changed);
#endif
#endif
	usb_kill_anchored_urbs(&dev->pending);
	for (i = 0; i < dev->count; i++) {
		usb_free_urb(dev->chunks[i].session);
		usb_free_urb(dev->chunks[i].rows);
		usb_free_urb(dev->chunks[i].payload);
	}
	if (dev->workers) {
		for (i = 0; i < TRIGGER6_MAX_WORKERS; i++) {
			drm_format_conv_state_release(&dev->workers[i].format);
			kvfree(dev->workers[i].scratch);
		}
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
			    unsigned int height, unsigned int cpp)
{
	struct trigger6_video_header *hdr;
	unsigned int pitch = width * cpp;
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
#ifdef TRIGGER6_RGB32
	dev->cpp = cpp;
#endif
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

#ifdef TRIGGER6_VK
	/* A 32-bit snapshot strip covers the same rows as a 24-bit USB strip. */
	for (i = 0; i < TRIGGER6_MAX_WORKERS; i++)
		dev->workers[i].scratch = kvmalloc(2 * TRIGGER6_MAX_TRANSFER_LENGTH, GFP_KERNEL);
#else
	dev->workers[0].scratch = kvmalloc(TRIGGER6_MAX_TRANSFER_LENGTH, GFP_KERNEL);
#endif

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
#ifdef TRIGGER6_RGB32
	if (cpp == 4) {
		/* Format 8 flip: payload excludes header, no chroma plane. */
		hdr->data_length = cpu_to_le32(total - sizeof(*hdr));
		hdr->sequence_counter = 0;
		hdr->unk4 = cpu_to_le32(8);
		hdr->end_address = 0;
		hdr->image_format = cpu_to_le32(8);
	}
#endif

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
static void trigger6_plan_damage(struct trigger6_device *dev,
					 const struct drm_plane_state *state,
					 const struct drm_plane_state *old_state)
{
	struct drm_atomic_helper_damage_iter iter;
	unsigned int rows = trigger6_rows(dev->width * trigger6_cpp(dev));
	unsigned int i;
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
		return;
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
}

#ifdef TRIGGER6_VK
static void t6_copy_clip(struct trigger6_worker *worker, struct drm_shadow_plane_state *shadow,
			 struct trigger6_clip clip)
{
	struct drm_framebuffer *fb = shadow->base.fb;
	struct trigger6_device *dev = worker->dev;
	unsigned int src_pitch = fb->pitches[0], dst_pitch = fb->width * 4;
	unsigned int y, len;

	clip = trigger6_snapshot_clip(clip, fb->width);
	len = (clip.right - clip.left) * 4;
	for (y = clip.top; y < clip.bottom; y++) {
		struct iosys_map src = IOSYS_MAP_INIT_OFFSET(&shadow->data[0],
						(size_t)y * src_pitch + clip.left * 4);
		u8 *cached = dev->snapshot + y * dst_pitch + clip.left * 4;
		bool contiguous = len == dst_pitch && src_pitch == dst_pitch;
		unsigned int bytes = contiguous ? len * (clip.bottom - y) : len;
		struct iosys_map dst;

		/* After the first difference this worker can copy directly. */
		if (!worker->different && worker->scratch &&
		    bytes <= 2 * TRIGGER6_MAX_TRANSFER_LENGTH) {
			iosys_map_set_vaddr(&dst, worker->scratch);
			drm_memcpy_from_wc(&dst, &src, bytes);
			worker->different = trigger6_snapshot_merge(cached, worker->scratch, bytes);
		} else {
			iosys_map_set_vaddr(&dst, cached);
			drm_memcpy_from_wc(&dst, &src, bytes);
			worker->different = true;
		}
		if (contiguous)
			break;
	}
}
#endif

/* A worker owns an entire strip, including any overlapping damage clips.
 * The dma-buf stays mapped until all workers have returned.
 */
static void trigger6_convert(struct work_struct *work)
{
	struct trigger6_worker *worker = container_of(work, struct trigger6_worker, work);
	struct trigger6_device *dev = worker->dev;
	struct drm_shadow_plane_state *shadow = worker->shadow;
	struct drm_framebuffer *fb = shadow->base.fb;
	unsigned int cpp = trigger6_cpp(dev);
	unsigned int pitch = fb->width * cpp;
	unsigned int i;

	while ((i = atomic_fetch_inc(&dev->next_strip)) < dev->count) {
		struct trigger6_chunk *chunk = &dev->chunks[i];
		const struct trigger6_damage *damage = &chunk->damage;
		struct trigger6_damage changed = {};
		unsigned int j;

		for (j = 0; j < damage->count; j++) {
			const struct trigger6_clip *box = &damage->clips[j];
			struct drm_rect clip = {
				.x1 = box->left, .y1 = box->top,
				.x2 = box->right, .y2 = box->bottom,
			};
			u8 *cached = chunk->payload->transfer_buffer;
			struct iosys_map dst;

#ifdef TRIGGER6_VK
			if (dev->streaming) {
				t6_copy_clip(worker, shadow, *box);
				continue;
			}
#endif
			cached += trigger6_raw_offset(chunk->strip.y1, pitch, cpp, clip.x1, clip.y1);
			iosys_map_set_vaddr(&dst, worker->compare ? worker->scratch : cached);
#ifdef TRIGGER6_RGB32
			if (cpp == 4) {
				if (fb->format->format == DRM_FORMAT_ABGR8888 ||
				    fb->format->format == DRM_FORMAT_XBGR8888)
					drm_fb_xrgb8888_to_xbgr8888(&dst, &pitch, &shadow->data[0],
								    fb, &clip, &worker->format);
				else
					drm_fb_memcpy(&dst, &pitch, &shadow->data[0], fb, &clip);
				continue;
			}
#endif
			/* Single opaque output. Drop alpha and normalize to BGR bytes. */
			if (fb->format->format == DRM_FORMAT_ABGR8888 ||
			    fb->format->format == DRM_FORMAT_XBGR8888)
				drm_fb_xrgb8888_to_bgr888(&dst, &pitch, &shadow->data[0],
							  fb, &clip, &worker->format);
			else
				drm_fb_xrgb8888_to_rgb888(&dst, &pitch, &shadow->data[0],
							  fb, &clip, &worker->format);
			if (worker->compare)
				trigger6_merge_rows(cached, worker->scratch, pitch, box, &changed);
		}
		if (worker->compare)
			chunk->damage = changed;
	}
}

static unsigned int trigger6_convert_frame(struct trigger6_device *dev,
					   struct drm_shadow_plane_state *shadow,
					   bool compare)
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
	dev->workers[0].compare = trigger6_can_compare(pixels, compare,
						       !!dev->workers[0].scratch);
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

static int trigger6_send_cached(struct trigger6_device *dev, bool use_rows,
				unsigned int *bytes)
{
	unsigned int pitch = dev->width * trigger6_cpp(dev);
	unsigned int total = TRIGGER6_HEADER_SIZE + pitch * dev->height;
	unsigned int i;
	int ret = -EINVAL;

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
					     total, *bytes, payload->transfer_buffer_length);
		}
		ret = trigger6_send_pair(dev, chunk->session, payload);
		if (ret)
			break;
		*bytes += payload->transfer_buffer_length;
	}
	/* The command follows the row writes on the same ordered bulk endpoint. */
	if (!ret && use_rows) {
		ret = trigger6_send_pair(dev, dev->flip_session, dev->flip);
		*bytes += TRIGGER6_HEADER_SIZE;
	}
	return ret;
}

#ifdef TRIGGER6_JPEG_TRIAL
#include <linux/delay.h>
#ifndef TRIGGER6_SERVICE
#include "trigger6_bars.h"

static_assert(sizeof(trigger6_bars) <= TRIGGER6_MAX_TRANSFER_LENGTH);
static_assert(TRIGGER6_JPEG_ADDRESS >= TRIGGER6_PIXEL_ADDRESS + 1920 * 1080 * 3);
static_assert(TRIGGER6_JPEG_ADDRESS + sizeof(trigger6_bars) <= 16 * 1024 * 1024);

#endif

static int trigger6_drain_trial(struct trigger6_device *dev, int ret)
{
	if (!usb_wait_anchor_empty_timeout(&dev->pending, 1000)) {
		usb_kill_anchored_urbs(&dev->pending);
		ret = -ETIMEDOUT;
	}
	if (atomic_read(&dev->transfer_error) && !ret)
		ret = -EIO;
	if (ret)
		dev->valid = false;
	return ret;
}

static bool trigger6_known_device(struct trigger6_device *dev)
{
	struct usb_device *usb = interface_to_usbdev(dev->intf);
	u8 version[4], ram;

	return le16_to_cpu(usb->descriptor.bcdDevice) == 0x1010 &&
		!usb_control_msg_recv(usb, 0, 0xb0, USB_DIR_IN | USB_TYPE_VENDOR,
				       0, 2, version, sizeof(version), 1000, GFP_KERNEL) &&
		!memcmp(version, "\x01\x14\x09\x17", sizeof(version)) &&
		!usb_control_msg_recv(usb, 0, 0x88, USB_DIR_IN | USB_TYPE_VENDOR,
				       0, 0, &ram, 1, 1000, GFP_KERNEL) && ram == 0x3a &&
		trigger6_read_connector_status(dev, 0) == 1 &&
		trigger6_read_connector_status(dev, 1) == 0;
}

#if (defined(TRIGGER6_STEPS) && !defined(TRIGGER6_NV12_TRIAL)) || (defined(TRIGGER6_STREAM) && !defined(TRIGGER6_VK))
static int trigger6_step_reply(struct usb_device *usb, unsigned int sequence)
{
	unsigned long until = jiffies + msecs_to_jiffies(350);
	__le32 *msg;
	int ret = -ETIMEDOUT, actual;

	msg = kmalloc(64, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	while (time_before(jiffies, until)) {
		ret = usb_interrupt_msg(usb, usb_rcvintpipe(usb, 3), msg, 64, &actual, 100);
		if (ret && ret != -ETIMEDOUT)
			break;
		if (!ret && actual == 64 && le32_to_cpu(msg[0]) == 4 &&
		    le32_to_cpu(msg[3]) == sequence)
			break;
		ret = -ETIMEDOUT;
	}
	kfree(msg);
	return ret;
}

#endif

#ifdef TRIGGER6_STEPS
#include "trigger6_steps.h"
#endif

#ifdef TRIGGER6_STREAM
#include "trigger6_stream.h"
#endif

#ifndef TRIGGER6_SERVICE
/* Fixed patterns only. */
int trigger6_jpeg_trial(struct trigger6_device *dev)
{
	struct usb_device *usb = interface_to_usbdev(dev->intf);
	struct urb *session = NULL, *payload = NULL;
	unsigned int bytes = 0;
	int ret;

	mutex_lock(&dev->trial_lock);
	ret = -EALREADY;
#ifdef TRIGGER6_STREAM
	if (atomic_read(&dev->opened))
		goto out;
#endif
	if (dev->trial_used)
		goto out;
	ret = -EAGAIN;
	if (!dev->valid || !dev->chunks || dev->width != 1920 || dev->height != 1080 ||
	    READ_ONCE(partial) || atomic64_read(&dev->frames) < 3 ||
	    atomic64_read(&dev->usb_errors))
		goto out;

	ret = trigger6_drain_trial(dev, 0);
	if (ret)
		goto out;
	ret = -ENODEV;
	if (!trigger6_known_device(dev))
		goto out;

#ifdef TRIGGER6_STEPS
	ret = trigger6_run_steps(dev);
	goto out;
#endif
	ret = -ENOMEM;
	session = trigger6_alloc(dev, sizeof(struct trigger6_session));
	payload = trigger6_alloc(dev, sizeof(trigger6_bars));
	if (!session || !payload)
		goto out;
	memcpy(payload->transfer_buffer, trigger6_bars, sizeof(trigger6_bars));
	trigger6_set_session(session, TRIGGER6_JPEG_ADDRESS, sizeof(trigger6_bars),
			     0, sizeof(trigger6_bars));
	dev->trial_used = true;
	ret = trigger6_drain_trial(dev, trigger6_send_pair(dev, session, payload));
	if (ret)
		goto out;
	dev->showing_bars = true;
	mutex_unlock(&dev->trial_lock);
	msleep(2000);
	mutex_lock(&dev->trial_lock);

	/* A modeset or unplug may already have discarded the cached strips. */
	ret = -ECANCELED;
	if (!dev->showing_bars)
		goto out;
	dev->showing_bars = false;
	if (!dev->valid || usb->state != USB_STATE_CONFIGURED)
		goto out;
	ret = trigger6_drain_trial(dev, trigger6_send_cached(dev, false, &bytes));
	if (!ret) {
		atomic64_add(bytes, &dev->payload_bytes);
		atomic64_inc(&dev->frames);
	}
out:
	usb_free_urb(payload);
	usb_free_urb(session);
	mutex_unlock(&dev->trial_lock);
	return ret;
}
#endif
#endif

#ifdef TRIGGER6_VK
/* Copy damage while the atomic shadow mapping is still owned by DRM.
 * The first snapshot and channel order changes always replace all pixels.
 */
static bool t6_snapshot(struct trigger6_device *dev, struct drm_shadow_plane_state *shadow)
{
	struct drm_framebuffer *fb = shadow->base.fb;
	struct drm_gem_object *obj = drm_gem_fb_get_obj(fb, 0);
	bool swap = fb->format->format == DRM_FORMAT_ABGR8888 ||
		    fb->format->format == DRM_FORMAT_XBGR8888;

	bool different = !dev->valid || !dev->snapshot_valid || dev->swap_rb != swap;
	unsigned int i;

	for (i = 0; i < TRIGGER6_MAX_WORKERS; i++)
		dev->workers[i].different = different;
	trigger6_convert_frame(dev, shadow, false);
	/* All work items have completed, including workers that took no strips. */
	for (i = 0; i < TRIGGER6_MAX_WORKERS; i++)
		different |= dev->workers[i].different;
	dev->snapshot_valid = true;
	dev->swap_rb = swap;
	atomic64_inc(&dev->snapshots);
	if (obj && obj->import_attach)
		atomic64_inc(&dev->imports);
	return different;
}
#endif

int trigger6_update_frame(struct trigger6_device *dev,
			  struct drm_plane_state *state,
			  const struct drm_plane_state *old_state)
{
	struct drm_shadow_plane_state *shadow = to_drm_shadow_plane_state(state);
	struct drm_framebuffer *fb = state->fb;
	unsigned int i, bytes = 0, pixels = 0, cpp = 3;
	u64 start = ktime_get_ns(), wait, convert = 0, stamp;
	bool use_rows = false, allow_rows, compare;
	int ret;

	/* Only reuse the strips after USB has returned ownership of all buffers. */
	if (!usb_wait_anchor_empty_timeout(&dev->pending, 1000)) {
		usb_kill_anchored_urbs(&dev->pending);
		dev->valid = false;
		return -ETIMEDOUT;
	}

	wait = ktime_get_ns() - start;
#ifdef TRIGGER6_RGB32
	if (READ_ONCE(rgb32) && fb->width == 1920 && fb->height == 1080)
		cpp = 4;
#endif
	if (!dev->chunks || dev->width != fb->width || dev->height != fb->height ||
	    trigger6_cpp(dev) != cpp) {
		ret = trigger6_prepare(dev, fb->width, fb->height, cpp);
		if (ret)
			return ret;
	}
	if (atomic_xchg(&dev->transfer_error, 0))
		dev->valid = false;
#ifdef TRIGGER6_VK
	if (dev->streaming && (!dev->snapshot_valid ||
	    dev->swap_rb != (fb->format->format == DRM_FORMAT_ABGR8888 ||
			     fb->format->format == DRM_FORMAT_XBGR8888)))
		dev->valid = false;
#endif
	trigger6_plan_damage(dev, state, old_state);
#ifdef TRIGGER6_VK
	if (dev->streaming) {
		bool different;

		stamp = ktime_get_ns();
		ret = drm_gem_fb_begin_cpu_access(fb, DMA_FROM_DEVICE);
		if (ret) {
			dev->snapshot_valid = false;
			dev->valid = false;
			return ret;
		}
		different = t6_snapshot(dev, shadow);
		drm_gem_fb_end_cpu_access(fb, DMA_FROM_DEVICE);
		atomic64_add(ktime_get_ns() - stamp, &dev->snapshot_ns);
		#ifdef TRIGGER6_SERVICE
		if (!READ_ONCE(skip_unchanged))
			different = true;
#endif
		if (!different) {
			atomic64_inc(&dev->skipped);
			return 0;
		}
		dev->valid = true;
		dev->generation++;
		wake_up_all(&dev->changed);
		return 0;
	}
#endif
	allow_rows = cpp == 3 && dev->valid && READ_ONCE(partial);
#ifdef TRIGGER6_STREAM
	if (dev->streaming)
		allow_rows = false;
#endif
	compare = allow_rows;
#ifdef TRIGGER6_MAIN
	compare |= dev->valid && READ_ONCE(skip_unchanged);
#endif
	dev->valid = false;

	ret = drm_gem_fb_begin_cpu_access(fb, DMA_FROM_DEVICE);
	if (ret)
		return ret;
	stamp = ktime_get_ns();
	pixels = trigger6_convert_frame(dev, shadow, compare);
	convert = ktime_get_ns() - stamp;
	drm_gem_fb_end_cpu_access(fb, DMA_FROM_DEVICE);

	if (allow_rows || dev->workers[0].compare) {
		unsigned int writes = 0, rows = 0;

		for (i = 0; i < dev->count; i++) {
			const struct trigger6_damage *d = &dev->chunks[i].damage;

			if (d->count) {
				writes++;
				rows += d->end - d->first;
			}
		}
		if (!writes) {
			dev->valid = true;
			atomic64_inc(&dev->skipped);
			return 0;
		}
		use_rows = allow_rows && trigger6_small_update(writes, rows, dev->height);
	}

#ifdef TRIGGER6_JPEG_TRIAL
#ifdef TRIGGER6_STREAM
	if (dev->streaming) {
		dev->valid = true;
		dev->generation++;
		wake_up_all(&dev->changed);
		return 0;
	}
#endif
	/* Keep the desktop cache current while the adapter displays the pattern. */
	if (dev->showing_bars) {
		dev->valid = true;
		return 0;
	}
#endif
	ret = trigger6_send_cached(dev, use_rows, &bytes);
	if (!ret) {
		dev->valid = true;
#ifdef TRIGGER6_RGB32
		if (cpp == 4) {
			if (fb->format->format == DRM_FORMAT_ABGR8888 ||
			    fb->format->format == DRM_FORMAT_XBGR8888)
				atomic64_inc(&dev->swapped_frames);
			else
				atomic64_inc(&dev->direct_frames);
		}
#endif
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

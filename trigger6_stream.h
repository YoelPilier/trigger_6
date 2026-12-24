// SPDX-License-Identifier: GPL-2.0-only
/* Private to the experimental build of trigger6_transfer.c. */
#include <drm/drm_drv.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <linux/capability.h>

#define T6_RAW_SIZE (1920U * 1080 * 3)
#define T6_SLOT (1024U * 1024)
#ifdef TRIGGER6_VK
#define T6_XRGB (T6_NV_Y * 4)
#define T6_PARTS DIV_ROUND_UP(T6_NV_PACKET, TRIGGER6_MAX_TRANSFER_LENGTH)
static_assert(T6_NV_PACKET <= T6_RAW_SIZE);
#else
#define T6_PARTS DIV_ROUND_UP(T6_SLOT, TRIGGER6_MAX_TRANSFER_LENGTH)
#endif
#define T6_TIMEOUT msecs_to_jiffies(500)

struct t6_encoder {
	struct trigger6_device *dev;
	struct mutex io;
	u8 *buffer;
#ifdef TRIGGER6_VK
	u8 *snapshot;
#endif
	struct urb *session[T6_PARTS], *payload[T6_PARTS];
	bool awaiting;
};

#ifndef TRIGGER6_VK
static_assert(TRIGGER6_PIXEL_ADDRESS + T6_RAW_SIZE <= TRIGGER6_JPEG_ADDRESS);
static_assert(TRIGGER6_JPEG_ADDRESS + T6_SLOT <= TRIGGER6_NV12_Y);
static_assert(TRIGGER6_NV12_END <= 16 * T6_SLOT);
#endif

#ifdef TRIGGER6_VK
/* One full BGR conversion on exit, before DRM resumes incremental updates. */
static void t6_rebuild_cache(struct trigger6_device *dev)
{
	unsigned int i, j;
	const u8 *src = dev->snapshot;

	for (i = 0; i < dev->count; i++) {
		struct trigger6_chunk *chunk = &dev->chunks[i];
		u8 *dst = chunk->payload->transfer_buffer;
		unsigned int pixels = drm_rect_height(&chunk->strip) * T6_NV_WIDTH;

		if (!i)
			dst += TRIGGER6_HEADER_SIZE;
		for (j = 0; j < pixels; j++, src += 4, dst += 3) {
			dst[0] = src[dev->swap_rb ? 2 : 0];
			dst[1] = src[1];
			dst[2] = src[dev->swap_rb ? 0 : 2];
		}
	}
}
#endif

static void t6_restore(struct trigger6_device *dev)
{
	unsigned int bytes = 0;

	lockdep_assert_held(&dev->trial_lock);
	if (!dev->streaming)
		return;
	dev->streaming = false;
	wake_up_all(&dev->changed);
	if (!dev->valid || !dev->chunks)
		return;
#ifdef TRIGGER6_VK
	if (dev->snapshot_valid)
		t6_rebuild_cache(dev);
#endif
	if (trigger6_drain_trial(dev, trigger6_send_cached(dev, false, &bytes))) {
		drm_err(&dev->drm, "BGR24 restore failed\n");
		return;
	}
	atomic64_inc(&dev->jpeg_restored);
	atomic64_add(bytes, &dev->payload_bytes);
	atomic64_inc(&dev->frames);
}

static void t6_watchdog(struct work_struct *work)
{
	struct trigger6_device *dev = container_of(to_delayed_work(work),
						  struct trigger6_device, fallback);
	int idx;

	if (!drm_dev_enter(&dev->drm, &idx))
		return;
	mutex_lock(&dev->trial_lock);
	if (dev->streaming && time_after_eq(jiffies, dev->heartbeat + T6_TIMEOUT))
		t6_restore(dev);
	mutex_unlock(&dev->trial_lock);
	drm_dev_exit(idx);
}

static void t6_heartbeat(struct trigger6_device *dev)
{
	dev->heartbeat = jiffies;
	mod_delayed_work(system_wq, &dev->fallback, T6_TIMEOUT);
}

static void t6_encoder_free(struct t6_encoder *enc)
{
	unsigned int i;

	for (i = 0; i < T6_PARTS; i++) {
		usb_free_urb(enc->session[i]);
		usb_free_urb(enc->payload[i]);
	}
	vfree(enc->buffer);
#ifdef TRIGGER6_VK
	vfree(enc->snapshot);
#endif
	kfree(enc);
}

static bool t6_access_allowed(struct file *file)
{
#ifdef TRIGGER6_SERVICE
	/* The installed node is mode 0600, assigned by udev to the dedicated
	 * system service. Keep the trial devices restricted to administrators.
	 */
	return uid_eq(current_euid(), file_inode(file)->i_uid);
#else
	return capable(CAP_SYS_ADMIN);
#endif
}

static int t6_open(struct inode *inode, struct file *file)
{
	struct trigger6_device *dev = container_of(file->private_data,
						  struct trigger6_device, bridge);
	struct t6_encoder *enc;
	int idx, ret = -ENOMEM;
	unsigned int i;

	if (!t6_access_allowed(file) || (file->f_flags & O_ACCMODE) != O_RDWR)
		return -EPERM;
	if (!drm_dev_enter(&dev->drm, &idx))
		return -ENODEV;
	if (atomic_cmpxchg(&dev->opened, 0, 1)) {
		drm_dev_exit(idx);
		return -EBUSY;
	}
#ifdef TRIGGER6_SERVICE
	/* Avoid allocating a new frame pool on every poll before modeset. */
	mutex_lock(&dev->trial_lock);
	if (atomic64_read(&dev->usb_errors))
		ret = -EIO;
	else if (!dev->valid || dev->width != 1920 || dev->height != 1080 ||
		 atomic64_read(&dev->frames) < 3)
		ret = -EAGAIN;
	else
		ret = 0;
	mutex_unlock(&dev->trial_lock);
	if (ret)
		goto fail;
	ret = -ENOMEM;
#endif
	enc = kzalloc(sizeof(*enc), GFP_KERNEL);
	if (!enc)
		goto fail;
	enc->dev = dev;
	mutex_init(&enc->io);
	enc->buffer = vmalloc(T6_RAW_SIZE);
#ifdef TRIGGER6_VK
	enc->snapshot = vzalloc(T6_XRGB);
	if (!enc->snapshot)
		goto free;
#endif
	if (!enc->buffer)
		goto free;
	for (i = 0; i < T6_PARTS; i++) {
		enc->session[i] = trigger6_alloc(dev, sizeof(struct trigger6_session));
		enc->payload[i] = trigger6_alloc(dev, TRIGGER6_MAX_TRANSFER_LENGTH);
		if (!enc->session[i] || !enc->payload[i])
			goto free;
	}
	mutex_lock(&dev->trial_lock);
	ret = -EAGAIN;
	if (!dev->valid || dev->showing_bars || dev->width != 1920 ||
	    dev->height != 1080 || READ_ONCE(partial) ||
	    atomic64_read(&dev->frames) < 3 || atomic64_read(&dev->usb_errors))
		goto unlock;
	ret = trigger6_drain_trial(dev, 0);
	if (ret)
		goto unlock;
	if (!trigger6_known_device(dev) ||
	    !interface_to_usbdev(dev->intf)->ep_in[3] ||
	    !usb_endpoint_is_int_in(&interface_to_usbdev(dev->intf)->ep_in[3]->desc) ||
	    usb_endpoint_maxp(&interface_to_usbdev(dev->intf)->ep_in[3]->desc) != 64) {
		ret = -ENODEV;
		goto unlock;
	}
	drm_dev_get(&dev->drm);
	file->private_data = enc;
	dev->jpeg_cursor = 0;
	dev->streaming = true;
	dev->generation++;
#ifdef TRIGGER6_VK
	dev->snapshot = enc->snapshot;
	dev->snapshot_valid = false;
	dev->consumed = dev->generation;
#else
	dev->consumed = dev->generation - 1;
#endif
	t6_heartbeat(dev);
	mutex_unlock(&dev->trial_lock);
	drm_dev_exit(idx);
	return nonseekable_open(inode, file);
unlock:
	mutex_unlock(&dev->trial_lock);
free:
	t6_encoder_free(enc);
fail:
	atomic_set(&dev->opened, 0);
	drm_dev_exit(idx);
	return ret;
}

static ssize_t t6_read(struct file *file, char __user *buf, size_t size, loff_t *pos)
{
	struct t6_encoder *enc = file->private_data;
	struct trigger6_device *dev = enc->dev;
	int idx, ret;
#ifndef TRIGGER6_VK
	unsigned int i, offset = 0;
#endif

#ifdef TRIGGER6_VK
	if (size != T6_XRGB + 1 || !t6_access_allowed(file))
#else
	if (size != T6_RAW_SIZE || !t6_access_allowed(file))
#endif
		return -EINVAL;
	if (!drm_dev_enter(&dev->drm, &idx))
		return -ENODEV;
	mutex_lock(&enc->io);
	ret = -EPROTO;
	if (enc->awaiting)
		goto done;
	ret = wait_event_interruptible_timeout(dev->changed,
		!READ_ONCE(dev->streaming) || READ_ONCE(dev->generation) != dev->consumed,
		msecs_to_jiffies(100));
	if (ret < 0)
		goto done;
	mutex_lock(&dev->trial_lock);
	if (!dev->streaming || !dev->valid) {
		ret = -EPIPE;
		goto unlock;
	}
	t6_heartbeat(dev);
	if (dev->generation == dev->consumed) {
		ret = -EAGAIN;
		goto unlock;
	}
#ifdef TRIGGER6_VK
	ret = -EFAULT;
	if (dev->snapshot_valid && !copy_to_user(buf, enc->snapshot, T6_XRGB) &&
	    !put_user((u8)dev->swap_rb, buf + T6_XRGB)) {
		dev->consumed = dev->generation;
		enc->awaiting = true;
		ret = size;
	}
#else
	for (i = 0; i < dev->count; i++) {
		struct urb *urb = dev->chunks[i].payload;
		unsigned int skip = i ? 0 : TRIGGER6_HEADER_SIZE;
		unsigned int len = urb->transfer_buffer_length - skip;

		if (len > T6_RAW_SIZE - offset) {
			ret = -EOVERFLOW;
			goto unlock;
		}
		memcpy(enc->buffer + offset, urb->transfer_buffer + skip, len);
		offset += len;
	}
	if (offset != T6_RAW_SIZE) {
		ret = -EIO;
		goto unlock;
	}
	dev->consumed = dev->generation;
	mutex_unlock(&dev->trial_lock);
	ret = -EFAULT;
	if (!copy_to_user(buf, enc->buffer, offset)) {
		enc->awaiting = true;
		ret = offset;
	}
	goto done;
#endif
unlock:
	mutex_unlock(&dev->trial_lock);
done:
	mutex_unlock(&enc->io);
	drm_dev_exit(idx);
	return ret;
}

#ifdef TRIGGER6_VK
static int t6_encode_submit(struct t6_encoder *enc, unsigned int size)
{
	struct trigger6_device *dev = enc->dev;
	struct t6_cached_parts cached = {enc->session, enc->payload};
	unsigned int i = dev->sequence++;
	int ret;

	dev->steps_sent = 0;
	ret = t6_nv_send_wait(dev, i, enc->buffer, &cached);
	if (dev->steps_sent) {
		atomic64_inc(&dev->jpeg_sent);
		atomic64_add(T6_NV_PACKET, &dev->payload_bytes);
		atomic64_inc(&dev->frames);
	}
	if (!ret) {
		atomic64_inc(&dev->jpeg_replied);
		t6_heartbeat(dev);
	}
	return ret;
}
#else
static int t6_encode_submit(struct t6_encoder *enc, unsigned int size)
{
	struct trigger6_device *dev = enc->dev;
	unsigned int total = ALIGN(size + 80, 1024) + 1024 - 32;
	unsigned int seq = ++dev->sequence;
	unsigned int addr;
	u64 start, bulk_end, reply_end;
	struct trigger6_video_header *hdr = (void *)enc->buffer;
	unsigned int offset = 0, i = 0;
	int ret = 0;

	lockdep_assert_held(&dev->trial_lock);
	if (total > T6_SLOT)
		return -E2BIG;
	/* Reuse the 1 MiB input window only after the previous device reply. */
	if (dev->jpeg_cursor > T6_SLOT - total)
		dev->jpeg_cursor = 0;
	addr = TRIGGER6_JPEG_ADDRESS + dev->jpeg_cursor;
	memset(hdr, 0, sizeof(*hdr));
	hdr->type = cpu_to_le32(3);
	hdr->data_length = cpu_to_le32(total - sizeof(*hdr));
	hdr->sequence_counter = cpu_to_le32(seq + 1);
	hdr->unk4 = cpu_to_le32(6);
	hdr->width = hdr->height = cpu_to_le16(1920);
	hdr->start_address = cpu_to_le32(TRIGGER6_NV12_Y);
	hdr->end_address = cpu_to_le32(TRIGGER6_NV12_UV);
	hdr->image_format = cpu_to_le32(TRIGGER6_JPEG_FORMAT);
	memset(enc->buffer + sizeof(*hdr) + size, 0, total - sizeof(*hdr) - size);
	start = ktime_get_ns();
	while (offset < total) {
		unsigned int len = min_t(unsigned int, total - offset, TRIGGER6_MAX_TRANSFER_LENGTH);
		struct urb *payload = enc->payload[i], *session = enc->session[i];
		struct trigger6_session *s = session->transfer_buffer;

		trigger6_set_session(session, addr, total, offset, len);
		s->fragment_flags = cpu_to_le32(offset + len < total);
		payload->transfer_buffer_length = len;
		memcpy(payload->transfer_buffer, enc->buffer + offset, len);
		ret = trigger6_send_pair(dev, session, payload);
		if (ret)
			break;
		offset += len;
		i++;
	}
	ret = trigger6_drain_trial(dev, ret);
	if (ret)
		return ret;
	bulk_end = ktime_get_ns();
	atomic64_inc(&dev->jpeg_sent);
	/* Allow DRM to refresh the cached raw frame during the device wait.
	 * The file's io mutex keeps other submissions out until the reply.
	 */
	mutex_unlock(&dev->trial_lock);
	ret = trigger6_step_reply(interface_to_usbdev(dev->intf), seq + 1);
	reply_end = ktime_get_ns();
	mutex_lock(&dev->trial_lock);
	if (!dev->streaming || !dev->valid)
		return -ECANCELED;
	if (!ret) {
		atomic64_add(bulk_end - start, &dev->jpeg_bulk_ns);
		atomic64_add(reply_end - bulk_end, &dev->jpeg_reply_ns);
		atomic64_add(ktime_get_ns() - reply_end, &dev->jpeg_lock_ns);
		dev->jpeg_cursor += total;
		atomic64_inc(&dev->jpeg_replied);
		atomic64_add(total, &dev->payload_bytes);
		atomic64_inc(&dev->frames);
		t6_heartbeat(dev);
	}
	return ret;
}

#endif

static ssize_t t6_write(struct file *file, const char __user *buf, size_t size, loff_t *pos)
{
	struct t6_encoder *enc = file->private_data;
	struct trigger6_device *dev = enc->dev;
	u8 *jpeg = enc->buffer + TRIGGER6_HEADER_SIZE;
	int idx, ret = -EPROTO;
#ifdef TRIGGER6_VK
	u64 start, acquired;

	if (size != T6_NV_SIZE || !t6_access_allowed(file))
		return -EINVAL;
#else
	if (size < 617 || size > T6_SLOT - 2048 || !t6_access_allowed(file))
		return -EINVAL;
#endif
	if (!drm_dev_enter(&dev->drm, &idx))
		return -ENODEV;
	mutex_lock(&enc->io);
	if (!enc->awaiting)
		goto done;
	ret = -EFAULT;
	if (copy_from_user(jpeg, buf, size))
		goto done;
#ifndef TRIGGER6_VK
	/* Accept only the specific JFIF layout emitted by our TurboJPEG helper. */
	ret = -EINVAL;
	if (memcmp(jpeg, "\xff\xd8\xff\xe0", 4) ||
	    memcmp(jpeg + 609, "\xff\xdd\x00\x04\x00\x01", 6) ||
	    memcmp(jpeg + size - 2, "\xff\xd9", 2) ||
	    memcmp(jpeg + 158, "\xff\xc0\x00\x11\x08\x04\x38\x07\x80\x03\x01\x22", 12))
		goto done;
#else
	start = ktime_get_ns();
#endif
	mutex_lock(&dev->trial_lock);
#ifdef TRIGGER6_VK
	acquired = ktime_get_ns();
#endif
	ret = -EPIPE;
	if (dev->streaming && dev->valid) {
		ret = t6_encode_submit(enc, size);
		if (!ret) {
#ifdef TRIGGER6_VK
			atomic64_add(acquired - start, &dev->jpeg_lock_ns);
			atomic64_add(ktime_get_ns() - acquired, &dev->jpeg_bulk_ns);
#endif
			enc->awaiting = false;
			ret = size;
		} else {
			t6_restore(dev);
		}
	}
	mutex_unlock(&dev->trial_lock);
done:
	mutex_unlock(&enc->io);
	drm_dev_exit(idx);
	return ret;
}

static int t6_release(struct inode *inode, struct file *file)
{
	struct t6_encoder *enc = file->private_data;
	struct trigger6_device *dev = enc->dev;
	int idx;

	if (drm_dev_enter(&dev->drm, &idx)) {
		cancel_delayed_work_sync(&dev->fallback);
		mutex_lock(&dev->trial_lock);
		t6_restore(dev);
		mutex_unlock(&dev->trial_lock);
		drm_dev_exit(idx);
	}
	t6_encoder_free(enc);
	atomic_set(&dev->opened, 0);
	drm_dev_put(&dev->drm);
	return 0;
}

static const struct file_operations t6_stream_ops = {
	.owner = THIS_MODULE,
	.open = t6_open,
	.read = t6_read,
	.write = t6_write,
	.release = t6_release,
};

void trigger6_stream_init(struct trigger6_device *dev)
{
	INIT_DELAYED_WORK(&dev->fallback, t6_watchdog);
	dev->bridge.minor = MISC_DYNAMIC_MINOR;
#ifdef TRIGGER6_SERVICE
	dev->bridge.name = "trigger6nv12";
#elif defined(TRIGGER6_VK)
	dev->bridge.name = "trigger6-adaptive";
#else
	dev->bridge.name = "trigger6-plane30";
#endif
	dev->bridge.fops = &t6_stream_ops;
	dev->bridge.mode = 0600;
	dev->registered = !misc_register(&dev->bridge);
}

void trigger6_stream_stop(struct trigger6_device *dev)
{
	if (dev->registered)
		misc_deregister(&dev->bridge);
}

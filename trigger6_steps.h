// SPDX-License-Identifier: GPL-2.0-only
/* Fixed fixtures and optional 1080p NV12 stream. */
#ifdef TRIGGER6_NV12_TRIAL
#include "trigger6_nv12.h"
static_assert(T6_NV_PACKET < T6_NV_SLOT);
static_assert(T6_NV_BASE + 3 * T6_NV_SLOT <= 16 * 1024 * 1024);
#ifdef TRIGGER6_VK
static_assert(TRIGGER6_PIXEL_ADDRESS + T6_NV_Y * 3 <= T6_NV_BASE);
#endif
#define T6_STEP_COUNT T6_NV_STEPS
#define T6_STEP_MAX T6_NV_PACKET
#else
#include "trigger6_steps_data.h"
#define T6_STEP_COUNT ARRAY_SIZE(steps)
#define T6_STEP_MAX sizeof(step_4)
#endif

struct t6_cached_parts {
	struct urb **session, **payload;
};

struct trigger6_step {
	const u8 *packet;
	unsigned int length;
	struct t6_cached_parts *cached;
};

#ifndef TRIGGER6_NV12_TRIAL
static const struct trigger6_step steps[] = {
	{ trigger6_bars, sizeof(trigger6_bars) },
	{ step_3, sizeof(step_3) },
	{ step_4, sizeof(step_4) },
};

static_assert(sizeof(trigger6_bars) + sizeof(step_3) + sizeof(step_4) <= 1024 * 1024);
#endif

static int trigger6_step_send(struct trigger6_device *dev, const struct trigger6_step *step,
			      unsigned int address)
{
	enum { max_parts = DIV_ROUND_UP(T6_STEP_MAX, TRIGGER6_MAX_TRANSFER_LENGTH) };
	struct urb *sessions[max_parts] = {}, *payloads[max_parts] = {};
	unsigned int count = DIV_ROUND_UP(step->length, TRIGGER6_MAX_TRANSFER_LENGTH);
	unsigned int i, offset = 0;
	int ret = 0;

	if (count > max_parts)
		return -E2BIG;
	/* Allocate everything before submitting the first fragment. */
	for (i = 0; i < count; i++) {
		unsigned int len = min_t(unsigned int, step->length - offset,
					 TRIGGER6_MAX_TRANSFER_LENGTH);
		struct trigger6_session *s;

		if (step->cached) {
			sessions[i] = step->cached->session[i];
			payloads[i] = step->cached->payload[i];
			payloads[i]->transfer_buffer_length = len;
		} else {
			sessions[i] = trigger6_alloc(dev, sizeof(*s));
			payloads[i] = trigger6_alloc(dev, len);
		}
		if (!sessions[i] || !payloads[i]) {
			ret = -ENOMEM;
			goto free;
		}
		trigger6_set_session(sessions[i], address, step->length, offset, len);
		s = sessions[i]->transfer_buffer;
		s->fragment_flags = cpu_to_le32(i + 1 < count);
		memcpy(payloads[i]->transfer_buffer, step->packet + offset, len);
		offset += len;
	}
	for (i = 0; i < count; i++) {
		ret = trigger6_send_pair(dev, sessions[i], payloads[i]);
		if (ret)
			break;
	}
	ret = trigger6_drain_trial(dev, ret);
free:
	if (step->cached)
		return ret;
	for (i = 0; i < count; i++) {
		usb_free_urb(sessions[i]);
		usb_free_urb(payloads[i]);
	}
	return ret;
}

#ifdef TRIGGER6_NV12_TRIAL
/* In the Windows trace all five NV12 sequence events have an interrupt IN
 * pending before the first bulk payload. Keep this URB off dev->pending:
 * that anchor must drain independently of the event we are waiting for.
 */
static void t6_nv_event_done(struct urb *urb)
{
	complete(urb->context);
}

static int t6_nv_send_wait(struct trigger6_device *dev, unsigned int i,
			   u8 *frame, struct t6_cached_parts *cached)
{
	struct usb_device *usb = interface_to_usbdev(dev->intf);
	const struct usb_endpoint_descriptor *ep = &usb->ep_in[3]->desc;
	DECLARE_COMPLETION_ONSTACK(done);
	struct urb *event = usb_alloc_urb(0, GFP_KERNEL);
	__le32 *message = kmalloc(64, GFP_KERNEL);
	u8 *packet = frame ?: kvmalloc(T6_NV_PACKET, GFP_KERNEL);
	struct trigger6_step step = {packet, T6_NV_PACKET, cached};
	unsigned long deadline;
	int ret = -ENOMEM;
	unsigned int retries = 0;

	if (!event || !message || !packet)
		goto free;
	if (frame)
		t6_nv_header(packet, i);
	else
		t6_nv_pattern(packet, i);
	usb_fill_int_urb(event, usb, usb_rcvintpipe(usb, 3), message, 64,
			 t6_nv_event_done, &done, ep->bInterval);
	ret = usb_submit_urb(event, GFP_KERNEL);
	if (ret)
		goto free;

	ret = trigger6_step_send(dev, &step, t6_nv_address(i));
	if (ret)
		goto cancel;
	WRITE_ONCE(dev->steps_sent, i + 1);
	deadline = jiffies + msecs_to_jiffies(350);
	for (;;) {
		unsigned long now = jiffies;

		if (time_after_eq(now, deadline) ||
		    !wait_for_completion_timeout(&done, deadline - now)) {
			ret = -ETIMEDOUT;
			goto cancel;
		}
		usb_kill_urb(event); /* Synchronize with the completion callback. */
		ret = event->status;
		if (!ret && event->actual_length == 64 &&
		    le32_to_cpu(message[0]) == 4 && le32_to_cpu(message[3]) == i + 2)
			break;
		if (ret) {
			if (ret != -EPROTO || retries)
				break;
			retries++;
			dev_warn(&dev->intf->dev, "NV12 sequence %u: retrying interrupt IN after EPROTO\n", i + 2);
		}
		reinit_completion(&done);
		ret = usb_submit_urb(event, GFP_KERNEL);
		if (ret)
			break;
	}
cancel:
	usb_kill_urb(event);
free:
	if (ret)
		dev_warn(&dev->intf->dev, "NV12 sequence %u: sent=%u status=%d retries=%u\n",
			 i + 2, dev->steps_sent, ret, retries);
	usb_free_urb(event);
	kfree(message);
	if (!frame)
		kvfree(packet);
	return ret;
}
#endif

#ifndef TRIGGER6_SERVICE
/* Called with trial_lock held. DRM keeps the BGR cache current between steps. */
static int trigger6_run_steps(struct trigger6_device *dev)
{
	struct usb_device *usb = interface_to_usbdev(dev->intf);
#ifndef TRIGGER6_NV12_TRIAL
	unsigned int address = TRIGGER6_JPEG_ADDRESS;
#endif
	unsigned int i, bytes = 0;
	int ret = 0, restore;

	if (!usb->ep_in[3] || !usb_endpoint_is_int_in(&usb->ep_in[3]->desc) ||
	    usb_endpoint_maxp(&usb->ep_in[3]->desc) != 64)
		return -ENODEV;
	dev->trial_used = true;
	dev->showing_bars = true;
	for (i = 0; i < T6_STEP_COUNT; i++) {
#ifdef TRIGGER6_NV12_TRIAL
		ret = t6_nv_send_wait(dev, i, NULL, NULL);
#else
		ret = trigger6_step_send(dev, &steps[i], address);
		address += steps[i].length;
		if (ret)
			break;
		WRITE_ONCE(dev->steps_sent, i + 1);
		ret = trigger6_step_reply(usb, i + 2);
#endif
		if (ret) {
#ifdef TRIGGER6_NV12_TRIAL
			/* Keep the first color pattern visible on an IN failure. */
			if (dev->steps_sent == i + 1 && dev->valid)
				msleep(1200);
#endif
			break;
		}
		WRITE_ONCE(dev->steps_replied, i + 1);
		mutex_unlock(&dev->trial_lock);
		msleep(1200);
		mutex_lock(&dev->trial_lock);
		if (!dev->showing_bars || !dev->valid || usb->state != USB_STATE_CONFIGURED) {
			dev->showing_bars = false;
			return -ECANCELED;
		}
	}
	dev->showing_bars = false;
	if (!dev->valid || usb->state != USB_STATE_CONFIGURED)
		return ret ? ret : -ECANCELED;
	restore = trigger6_drain_trial(dev, trigger6_send_cached(dev, false, &bytes));
	if (restore)
		return restore;
	atomic64_add(bytes, &dev->payload_bytes);
	atomic64_inc(&dev->frames);
	WRITE_ONCE(dev->steps_restored, 1);
	return ret;
}
#endif

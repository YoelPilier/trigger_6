// SPDX-License-Identifier: GPL-2.0-only
/* Fixed fixtures only. No userspace framebuffer access or arbitrary writes. */
#include "trigger6_steps_data.h"

struct trigger6_step {
	const u8 *packet;
	unsigned int length;
};

static const struct trigger6_step steps[] = {
	{ trigger6_bars, sizeof(trigger6_bars) },
	{ step_3, sizeof(step_3) },
	{ step_4, sizeof(step_4) },
};

static_assert(sizeof(trigger6_bars) + sizeof(step_3) + sizeof(step_4) <= 1024 * 1024);

static int trigger6_step_send(struct trigger6_device *dev, const struct trigger6_step *step,
			      unsigned int address)
{
	enum { max_parts = DIV_ROUND_UP(sizeof(step_4), TRIGGER6_MAX_TRANSFER_LENGTH) };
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

		sessions[i] = trigger6_alloc(dev, sizeof(*s));
		payloads[i] = trigger6_alloc(dev, len);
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
	for (i = 0; i < count; i++) {
		usb_free_urb(sessions[i]);
		usb_free_urb(payloads[i]);
	}
	return ret;
}

/* Called with trial_lock held. DRM keeps the BGR cache current between steps. */
static int trigger6_run_steps(struct trigger6_device *dev)
{
	struct usb_device *usb = interface_to_usbdev(dev->intf);
	unsigned int address = TRIGGER6_JPEG_ADDRESS;
	unsigned int i, bytes = 0;
	int ret = 0, restore;

	if (!usb->ep_in[3] || !usb_endpoint_is_int_in(&usb->ep_in[3]->desc) ||
	    usb_endpoint_maxp(&usb->ep_in[3]->desc) != 64)
		return -ENODEV;
	dev->trial_used = true;
	dev->showing_bars = true;
	for (i = 0; i < ARRAY_SIZE(steps); i++) {
		ret = trigger6_step_send(dev, &steps[i], address);
		if (ret)
			break;
		WRITE_ONCE(dev->steps_sent, i + 1);
		ret = trigger6_step_reply(usb, i + 2);
		if (ret)
			break;
		WRITE_ONCE(dev->steps_replied, i + 1);
		address += steps[i].length;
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

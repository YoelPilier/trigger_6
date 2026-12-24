/* SPDX-License-Identifier: GPL-2.0-only */
/* Experimental output 0 overlay. Only compiled in the cursor test module. */
#include <drm/drm_atomic.h>
#include <drm/drm_modeset_helper_vtables.h>
#include <drm/drm_framebuffer.h>

#define T6_CURSOR_SLOT 5
#define T6_CURSOR_SIZE 64
#define T6_CURSOR_BYTES (8 + 64 * 64 * 4)

struct t6_cursor {
	struct drm_plane plane;
	u8 *image, *cached;
	bool valid, shown;
	atomic64_t uploads, moves, hides, errors;
};

static int t6_control(struct trigger6_device *dev, u8 op, u16 value, u16 index)
{
	struct usb_device *usb = interface_to_usbdev(dev->intf);

	return usb_control_msg(usb, usb_sndctrlpipe(usb, 0), op, USB_TYPE_VENDOR,
			       value, index, NULL, 0, 300);
}

static int t6_hide(struct trigger6_device *dev)
{
	struct t6_cursor *cur = dev->cursor;
	int ret;

	if (!cur->shown)
		return 0;
	ret = t6_control(dev, 5, T6_CURSOR_SLOT, 0);
	if (!ret) {
		cur->shown = false;
		atomic64_inc(&cur->hides);
	}
	return ret;
}

static int t6_cursor_check(struct drm_plane *plane, struct drm_atomic_state *state)
{
	struct drm_plane_state *s = drm_atomic_get_new_plane_state(state, plane);
	struct drm_crtc_state *crtc;

	if (!s->crtc || !s->fb)
		return 0;
	if (s->fb->width > T6_CURSOR_SIZE || s->fb->height > T6_CURSOR_SIZE ||
	    (s->src_x | s->src_y | s->src_w | s->src_h) & 0xffff)
		return -EINVAL;
	crtc = drm_atomic_get_new_crtc_state(state, s->crtc);
	if (!crtc)
		return -EINVAL;
	return drm_atomic_helper_check_plane_state(s, crtc, DRM_PLANE_NO_SCALING,
						  DRM_PLANE_NO_SCALING, true, true);
}

static int t6_overlay(struct trigger6_device *dev, struct drm_plane_state *s)
{
	static const u8 header[] = { 1, 0, 64, 0, 64, 0, 0, 1 };
	struct t6_cursor *cur = dev->cursor;
	struct drm_framebuffer *fb = s->fb;
	struct drm_shadow_plane_state *shadow = to_drm_shadow_plane_state(s);
	struct usb_device *usb = interface_to_usbdev(dev->intf);
	unsigned int x = s->src.x1 >> 16, y = s->src.y1 >> 16;
	unsigned int w = drm_rect_width(&s->src) >> 16;
	unsigned int h = drm_rect_height(&s->src) >> 16;
	unsigned int i;
	int ret;

	if (!fb || !s->visible)
		return t6_hide(dev);
	if (x + w > fb->width || y + h > fb->height || w > 64 || h > 64)
		return -EINVAL;
	ret = drm_gem_fb_begin_cpu_access(fb, DMA_FROM_DEVICE);
	if (ret)
		return ret;
	/* Use the clipped source for negative coordinates at the top/left. */
	memcpy(cur->image, header, sizeof(header));
	memset(cur->image + 8, 0, T6_CURSOR_BYTES - 8);
	for (i = 0; i < h; i++)
		iosys_map_memcpy_from(cur->image + 8 + 256 * i, &shadow->data[0],
				      (size_t)(y + i) * fb->pitches[0] + 4 * x, 4 * w);
	drm_gem_fb_end_cpu_access(fb, DMA_FROM_DEVICE);

#if defined(TRIGGER6_RGB32) || defined(TRIGGER6_MAIN)
	/* A hidden slot may have stale pixels on re-entry. Keep it hidden
	 * until all fragments have been accepted, including on shape changes.
	 */
	if (!cur->shown)
		cur->valid = false;
#endif
	if (!cur->valid || memcmp(cur->cached, cur->image, T6_CURSOR_BYTES)) {
#if defined(TRIGGER6_RGB32) || defined(TRIGGER6_MAIN)
		ret = t6_hide(dev);
		if (ret)
			return ret;
#endif
		cur->valid = false;
		for (i = 0; i < T6_CURSOR_BYTES; i += 512) {
			ret = usb_control_msg_send(usb, 0, 0x10, USB_TYPE_VENDOR,
						   T6_CURSOR_SLOT, i, cur->image + i,
						   min_t(int, 512, T6_CURSOR_BYTES - i),
						   300, GFP_KERNEL);
			if (ret)
				return ret;
		}
		swap(cur->image, cur->cached);
		cur->valid = true;
		atomic64_inc(&cur->uploads);
	}
	ret = t6_control(dev, 4, s->dst.x1, s->dst.y1);
	if (ret)
		return ret;
	atomic64_inc(&cur->moves);
	if (!cur->shown) {
		cur->shown = true;
		return t6_control(dev, 5, T6_CURSOR_SLOT, 1);
	}
	return 0;
}

static void t6_cursor_update(struct drm_plane *plane, struct drm_atomic_state *state)
{
	struct trigger6_device *dev = to_trigger6(plane->dev);
	struct drm_plane_state *s = drm_atomic_get_new_plane_state(state, plane);
	int idx, ret;

	if (!drm_dev_enter(plane->dev, &idx))
		return;
	ret = t6_overlay(dev, s);
	if (ret) {
		atomic64_inc(&dev->cursor->errors);
		dev->cursor->valid = false;
		t6_hide(dev);
		drm_err_ratelimited(plane->dev, "Cursor update failed: %d\n", ret);
	}
	drm_dev_exit(idx);
}

static const struct drm_plane_funcs t6_cursor_funcs = {
	.update_plane = drm_atomic_helper_update_plane,
	.disable_plane = drm_atomic_helper_disable_plane,
	.destroy = drm_plane_cleanup,
	DRM_GEM_SHADOW_PLANE_FUNCS,
};

static const struct drm_plane_helper_funcs t6_cursor_helpers = {
	.atomic_check = t6_cursor_check,
	.atomic_update = t6_cursor_update,
	.atomic_disable = t6_cursor_update,
	DRM_GEM_SHADOW_PLANE_HELPER_FUNCS,
};

static int t6_cursor_init(struct trigger6_device *dev, const u64 *modifiers)
{
	static const u32 formats[] = { DRM_FORMAT_ARGB8888 };
	struct drm_crtc *crtc = &dev->display_pipe.crtc;
	struct t6_cursor *cur;
	int ret;

	cur = drmm_kzalloc(&dev->drm, sizeof(*cur), GFP_KERNEL);
	if (!cur)
		return -ENOMEM;
	cur->image = drmm_kmalloc(&dev->drm, T6_CURSOR_BYTES, GFP_KERNEL);
	cur->cached = drmm_kmalloc(&dev->drm, T6_CURSOR_BYTES, GFP_KERNEL);
	if (!cur->image || !cur->cached)
		return -ENOMEM;
	ret = drm_universal_plane_init(&dev->drm, &cur->plane, drm_crtc_mask(crtc),
				       &t6_cursor_funcs, formats, ARRAY_SIZE(formats),
				       modifiers, DRM_PLANE_TYPE_CURSOR, NULL);
	if (ret)
		return ret;
	drm_plane_helper_add(&cur->plane, &t6_cursor_helpers);
	dev->cursor = cur;
	crtc->cursor = &cur->plane;
	dev->drm.mode_config.cursor_width = T6_CURSOR_SIZE;
	dev->drm.mode_config.cursor_height = T6_CURSOR_SIZE;
	return 0;
}

static ssize_t cursor_stats_show(struct device *device, struct device_attribute *attr, char *buf)
{
	struct trigger6_device *dev = usb_get_intfdata(to_usb_interface(device));
	struct t6_cursor *cur = dev->cursor;

	return sysfs_emit(buf, "%lld %lld %lld %lld\n", atomic64_read(&cur->uploads),
			  atomic64_read(&cur->moves), atomic64_read(&cur->hides),
			  atomic64_read(&cur->errors));
}
static DEVICE_ATTR_RO(cursor_stats);

/* The simple KMS helper adds the primary plane to cursor-only commits.
 * Remember which plane userspace actually updated before that expansion.
 */
struct t6_commit {
	struct drm_atomic_state base;
	bool cursor_only;
};

static struct drm_atomic_state *t6_state_alloc(struct drm_device *drm)
{
	struct t6_commit *commit = kzalloc(sizeof(*commit), GFP_KERNEL);

	if (!commit)
		return NULL;
	if (drm_atomic_state_init(drm, &commit->base)) {
		kfree(commit);
		return NULL;
	}
	return &commit->base;
}

static void t6_state_free(struct drm_atomic_state *state)
{
	drm_atomic_state_default_release(state);
	kfree(container_of(state, struct t6_commit, base));
}

static int t6_check(struct drm_device *drm, struct drm_atomic_state *state)
{
	struct t6_commit *commit = container_of(state, struct t6_commit, base);
	struct drm_crtc *crtc = &to_trigger6(drm)->display_pipe.crtc;
	struct drm_crtc_state *cs;
	bool only = drm_atomic_get_new_plane_state(state, crtc->cursor) &&
		    !drm_atomic_get_new_plane_state(state, crtc->primary);
	int ret = drm_atomic_helper_check(drm, state);

	if (ret)
		return ret;
	cs = drm_atomic_get_new_crtc_state(state, crtc);
	commit->cursor_only = only && cs && cs->active && !drm_atomic_crtc_needs_modeset(cs);
	return 0;
}

// SPDX-License-Identifier: GPL-2.0-only

#include <linux/module.h>

#include <drm/clients/drm_client_setup.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_crtc_helper.h>
#include <drm/drm_damage_helper.h>
#include <drm/drm_drv.h>
#include <drm/drm_fb_helper.h>
#include <drm/drm_format_helper.h>
#include <drm/drm_fbdev_shmem.h>
#include <drm/drm_file.h>
#include <drm/drm_gem_atomic_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_gem_shmem_helper.h>
#include <drm/drm_managed.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_print.h>
#include <drm/drm_simple_kms_helper.h>

#include "trigger6.h"
#ifdef TRIGGER6_CURSOR
#include "trigger6_cursor.h"
#endif

static int trigger6_usb_suspend(struct usb_interface *interface,
				pm_message_t message)
{
	struct trigger6_device *trigger6 = usb_get_intfdata(interface);

	return drm_mode_config_helper_suspend(&trigger6->drm);
}

static int trigger6_usb_resume(struct usb_interface *interface)
{
	struct trigger6_device *trigger6 = usb_get_intfdata(interface);

	return drm_mode_config_helper_resume(&trigger6->drm);
}

DEFINE_DRM_GEM_FOPS(trigger6_driver_fops);

static const struct drm_driver driver = {
	.driver_features = DRIVER_ATOMIC | DRIVER_GEM | DRIVER_MODESET,

	/* GEM hooks */
	.fops = &trigger6_driver_fops,
	/* We only CPU-map imported buffers. USB reads our own strips. */
	DRM_GEM_SHMEM_DRIVER_OPS,
	DRM_FBDEV_SHMEM_DRIVER_OPS,

	.name = DRIVER_NAME,
	.desc = DRIVER_DESC,
	.major = DRIVER_MAJOR,
	.minor = DRIVER_MINOR,
	.patchlevel = DRIVER_PATCHLEVEL,
};

static const struct drm_mode_config_funcs trigger6_mode_config_funcs = {
	.fb_create = drm_gem_fb_create_with_dirty,
#ifdef TRIGGER6_CURSOR
	.atomic_state_alloc = t6_state_alloc,
	.atomic_state_clear = drm_atomic_state_default_clear,
	.atomic_state_free = t6_state_free,
	.atomic_check = t6_check,
#else
	.atomic_check = drm_atomic_helper_check,
#endif
	.atomic_commit = drm_atomic_helper_commit,
};

static struct trigger6_mode *
trigger6_get_mode(struct drm_simple_display_pipe *pipe,
		  const struct drm_display_mode *mode)
{
	struct trigger6_device *device = to_trigger6(pipe->crtc.dev);

	int i;
	u16 width = mode->hdisplay;
	u16 height = mode->vdisplay;
	u16 hz = drm_mode_vrefresh(mode);
	for (i = 0; i < ARRAY_SIZE(device->modes); i++) {
		if (device->modes[i].line_active_pixels == width &&
		    device->modes[i].frame_active_lines == height &&
		    device->modes[i].refresh_rate_hz == hz) {
			return &device->modes[i];
		}
	}

	return ERR_PTR(-EINVAL);
}

static void trigger6_pipe_enable(struct drm_simple_display_pipe *pipe,
				 struct drm_crtc_state *crtc_state,
				 struct drm_plane_state *plane_state)
{
	struct trigger6_device *trigger6 = to_trigger6(pipe->crtc.dev);
	struct trigger6_mode *mode = trigger6_get_mode(pipe, &crtc_state->adjusted_mode);
	int ret;

	if (IS_ERR(mode))
		return;
	ret = trigger6_enable_output(trigger6);
	if (!ret)
		ret = trigger6_set_resolution(trigger6, mode);
	if (ret != sizeof(*mode))
		drm_err(&trigger6->drm, "Failed to configure output: %d\n", ret);
}

static void trigger6_pipe_disable(struct drm_simple_display_pipe *pipe)
{
	struct trigger6_device *device = to_trigger6(pipe->crtc.dev);

#ifdef TRIGGER6_JPEG_TRIAL
	mutex_lock(&device->trial_lock);
#endif
#ifdef TRIGGER6_CURSOR
	device->cursor->valid = false;
	if (!drm_dev_is_unplugged(&device->drm) && t6_hide(device))
		atomic64_inc(&device->cursor->errors);
#endif
	trigger6_free_frame(device);
	trigger6_disable_output(device);
#ifdef TRIGGER6_JPEG_TRIAL
	mutex_unlock(&device->trial_lock);
#endif
}

enum drm_mode_status
trigger6_pipe_mode_valid(struct drm_simple_display_pipe *pipe,
			 const struct drm_display_mode *mode)
{
	const struct trigger6_mode *trigger6_mode =
		trigger6_get_mode(pipe, mode);
	return IS_ERR(trigger6_mode) ? MODE_BAD : MODE_OK;
}

static void trigger6_pipe_update(struct drm_simple_display_pipe *pipe,
				 struct drm_plane_state *old_state)
{
	struct trigger6_device *dev = to_trigger6(pipe->crtc.dev);
	struct drm_plane_state *state = pipe->plane.state;
	struct drm_rect damage;
	int idx, ret;

#ifdef TRIGGER6_CURSOR
	if (dev->valid && state->state &&
	    container_of(state->state, struct t6_commit, base)->cursor_only &&
	    !atomic_read(&dev->transfer_error))
		return;
#endif
	if (!drm_atomic_helper_damage_merged(old_state, state, &damage))
		return;
	if (!drm_dev_enter(&dev->drm, &idx))
		return;

#ifdef TRIGGER6_JPEG_TRIAL
	mutex_lock(&dev->trial_lock);
#endif
	ret = trigger6_update_frame(dev, state, old_state);
#ifdef TRIGGER6_JPEG_TRIAL
	mutex_unlock(&dev->trial_lock);
#endif
	if (ret)
		drm_err_ratelimited(&dev->drm, "Frame update failed: %d\n", ret);
	drm_dev_exit(idx);
}

static const struct drm_simple_display_pipe_funcs trigger6_pipe_funcs = {
	.enable = trigger6_pipe_enable,
	.disable = trigger6_pipe_disable,
	.mode_valid = trigger6_pipe_mode_valid,
	.update = trigger6_pipe_update,
	DRM_GEM_SIMPLE_DISPLAY_PIPE_SHADOW_PLANE_FUNCS,
};

static const uint32_t trigger6_pipe_formats[] = {
	DRM_FORMAT_XRGB8888,
	DRM_FORMAT_ARGB8888,
	DRM_FORMAT_XBGR8888,
	DRM_FORMAT_ABGR8888,
};

static const uint64_t trigger6_modifiers[] = {
	DRM_FORMAT_MOD_LINEAR,
	DRM_FORMAT_MOD_INVALID,
};

static int trigger6_usb_probe(struct usb_interface *interface,
			      const struct usb_device_id *id)
{
	int ret;
	struct trigger6_device *trigger6;
	struct drm_device *dev;
	struct usb_endpoint_descriptor *out;

	ret = usb_find_bulk_out_endpoint(interface->cur_altsetting, &out);
	if (ret)
		return ret;

	trigger6 = devm_drm_dev_alloc(&interface->dev, &driver,
				      struct trigger6_device, drm);
	if (IS_ERR(trigger6))
		return PTR_ERR(trigger6);

#ifdef TRIGGER6_JPEG_TRIAL
	mutex_init(&trigger6->trial_lock);
#ifdef TRIGGER6_STREAM
	init_waitqueue_head(&trigger6->changed);
#endif
#endif
	trigger6->intf = interface;
	dev = &trigger6->drm;

	ret = drmm_mode_config_init(dev);
	if (ret)
		return ret;

	init_usb_anchor(&trigger6->pending);
	trigger6->pipe = usb_sndbulkpipe(interface_to_usbdev(interface),
					usb_endpoint_num(out));

	ret = trigger6_read_modes(trigger6, 0, 0, trigger6->modes, 512);
	if (ret < 0)
		return ret;
	if (ret == 512) {
		ret = trigger6_read_modes(trigger6, 0, 512, trigger6->modes + 16, 448);
		if (ret < 0)
			return ret;
	}

	dev->mode_config.min_width = 0;
	dev->mode_config.max_width = DRM_SHADOW_PLANE_MAX_WIDTH;
	dev->mode_config.min_height = 0;
	dev->mode_config.max_height = DRM_SHADOW_PLANE_MAX_HEIGHT;
	dev->mode_config.funcs = &trigger6_mode_config_funcs;

	ret = trigger6_connector_init(trigger6);
	if (ret)
		return ret;

	ret = drm_simple_display_pipe_init(
		&trigger6->drm, &trigger6->display_pipe, &trigger6_pipe_funcs,
		trigger6_pipe_formats, ARRAY_SIZE(trigger6_pipe_formats),
		trigger6_modifiers,
		&trigger6->connector);
	if (ret)
		return ret;

	drm_plane_enable_fb_damage_clips(&trigger6->display_pipe.plane);

#ifdef TRIGGER6_CURSOR
	ret = t6_cursor_init(trigger6, trigger6_modifiers);
	if (ret)
		return ret;
#endif
	drm_mode_config_reset(dev);

	usb_set_intfdata(interface, trigger6);

	drm_kms_helper_poll_init(dev);

	ret = drm_dev_register(dev, 0);
	if (ret) {
		drm_kms_helper_poll_fini(dev);
		return ret;
	}

	drm_client_setup(dev, NULL);
#ifdef TRIGGER6_STREAM
	trigger6_stream_init(trigger6);
#endif

	return 0;
}

static void trigger6_usb_disconnect(struct usb_interface *interface)
{
	struct trigger6_device *trigger6 = usb_get_intfdata(interface);
	struct drm_device *dev = &trigger6->drm;

	drm_kms_helper_poll_fini(dev);
#ifdef TRIGGER6_STREAM
	trigger6_stream_stop(trigger6);
#endif
	drm_dev_unplug(dev);
#ifdef TRIGGER6_STREAM
	cancel_delayed_work_sync(&trigger6->fallback);
#endif
	drm_atomic_helper_shutdown(dev);

	trigger6_free_frame(trigger6);
}

static const struct usb_device_id id_table[] = {
	{ USB_DEVICE_AND_INTERFACE_INFO(0x0711, 0x5601, 0xff, 0x00, 0x00) },
	{},
};
MODULE_DEVICE_TABLE(usb, id_table);

#ifdef TRIGGER6_RGB32
static ssize_t rgb32_stats_show(struct device *device, struct device_attribute *attr, char *buf)
{
	struct trigger6_device *dev = usb_get_intfdata(to_usb_interface(device));

	return sysfs_emit(buf, "%u %lld %lld\n", READ_ONCE(dev->cpp),
			  atomic64_read(&dev->direct_frames), atomic64_read(&dev->swapped_frames));
}
static DEVICE_ATTR_RO(rgb32_stats);
#endif

static ssize_t transfer_stats_show(struct device *device,
				   struct device_attribute *attr, char *buf)
{
	struct trigger6_device *dev = usb_get_intfdata(to_usb_interface(device));

	return sysfs_emit(buf, "%lld %lld %lld %lld\n",
			  atomic64_read(&dev->frames), atomic64_read(&dev->partial_frames),
			  atomic64_read(&dev->payload_bytes), atomic64_read(&dev->usb_errors));
}
static DEVICE_ATTR_RO(transfer_stats);

static ssize_t update_stats_show(struct device *device,
				 struct device_attribute *attr, char *buf)
{
	struct trigger6_device *dev = usb_get_intfdata(to_usb_interface(device));

	return sysfs_emit(buf, "%lld %lld %lld %lld %lld\n",
			  atomic64_read(&dev->frames), atomic64_read(&dev->pixels),
			  atomic64_read(&dev->wait_ns), atomic64_read(&dev->convert_ns),
			  atomic64_read(&dev->update_ns));
}
static DEVICE_ATTR_RO(update_stats);

static ssize_t skipped_frames_show(struct device *device,
				   struct device_attribute *attr, char *buf)
{
	struct trigger6_device *dev = usb_get_intfdata(to_usb_interface(device));

	return sysfs_emit(buf, "%lld\n", atomic64_read(&dev->skipped));
}
static DEVICE_ATTR_RO(skipped_frames);

#if defined(TRIGGER6_JPEG_TRIAL) && !defined(TRIGGER6_SERVICE)
static ssize_t jpeg_trial_store(struct device *device, struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct trigger6_device *dev = usb_get_intfdata(to_usb_interface(device));
	int idx, ret;

	if (!sysfs_streq(buf, "bars"))
		return -EINVAL;
	if (!drm_dev_enter(&dev->drm, &idx))
		return -ENODEV;
	ret = trigger6_jpeg_trial(dev);
	drm_dev_exit(idx);
	if (ret)
		return ret;
	return count;
}
static DEVICE_ATTR_WO(jpeg_trial);
#endif

#ifdef TRIGGER6_STEPS
static ssize_t jpeg_steps_show(struct device *device, struct device_attribute *attr, char *buf)
{
	struct trigger6_device *dev = usb_get_intfdata(to_usb_interface(device));

	return sysfs_emit(buf, "%u %u %u\n", READ_ONCE(dev->steps_sent),
			  READ_ONCE(dev->steps_replied), READ_ONCE(dev->steps_restored));
}
static DEVICE_ATTR_RO(jpeg_steps);
#endif

#ifdef TRIGGER6_STREAM
static ssize_t jpeg_stats_show(struct device *device, struct device_attribute *attr, char *buf)
{
	struct trigger6_device *dev = usb_get_intfdata(to_usb_interface(device));

	return sysfs_emit(buf, "%lld %lld %lld\n", atomic64_read(&dev->jpeg_sent),
			  atomic64_read(&dev->jpeg_replied), atomic64_read(&dev->jpeg_restored));
}
static DEVICE_ATTR_RO(jpeg_stats);

static ssize_t jpeg_times_show(struct device *device, struct device_attribute *attr, char *buf)
{
	struct trigger6_device *dev = usb_get_intfdata(to_usb_interface(device));

	return sysfs_emit(buf, "%lld %lld %lld\n", atomic64_read(&dev->jpeg_bulk_ns),
			  atomic64_read(&dev->jpeg_reply_ns), atomic64_read(&dev->jpeg_lock_ns));
}
static DEVICE_ATTR_RO(jpeg_times);
#endif

#ifdef TRIGGER6_VK
static ssize_t snapshot_stats_show(struct device *device, struct device_attribute *attr, char *buf)
{
	struct trigger6_device *dev = usb_get_intfdata(to_usb_interface(device));

	return sysfs_emit(buf, "%lld %lld %lld\n", atomic64_read(&dev->snapshots),
			  atomic64_read(&dev->imports), atomic64_read(&dev->snapshot_ns));
}
static DEVICE_ATTR_RO(snapshot_stats);
#endif

static struct attribute *trigger6_attrs[] = {
#ifdef TRIGGER6_VK
	&dev_attr_snapshot_stats.attr,
#endif
#ifdef TRIGGER6_STREAM
	&dev_attr_jpeg_stats.attr,
	&dev_attr_jpeg_times.attr,
#endif
#ifdef TRIGGER6_STEPS
	&dev_attr_jpeg_steps.attr,
#endif
#if defined(TRIGGER6_JPEG_TRIAL) && !defined(TRIGGER6_SERVICE)
	&dev_attr_jpeg_trial.attr,
#endif
	&dev_attr_skipped_frames.attr,
	&dev_attr_update_stats.attr,
#ifdef TRIGGER6_CURSOR
	&dev_attr_cursor_stats.attr,
#ifdef TRIGGER6_RGB32
	&dev_attr_rgb32_stats.attr,
#endif
#endif
	&dev_attr_transfer_stats.attr,
	NULL
};
ATTRIBUTE_GROUPS(trigger6);

static struct usb_driver trigger6_driver = {
	.name = DRIVER_NAME,
	.probe = trigger6_usb_probe,
	.disconnect = trigger6_usb_disconnect,
	.suspend = trigger6_usb_suspend,
	.resume = trigger6_usb_resume,
	.id_table = id_table,
	.dev_groups = trigger6_groups,
};

module_usb_driver(trigger6_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION(DRIVER_DESC);

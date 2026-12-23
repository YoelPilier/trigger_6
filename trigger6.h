// SPDX-License-Identifier: GPL-2.0-only

#ifndef TRIGGER6_H
#define TRIGGER6_H

#include <linux/mm_types.h>
#include <linux/usb.h>

#include <drm/drm_device.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem.h>
#include <drm/drm_simple_kms_helper.h>
#include <drm/drm_print.h>

#define DRIVER_NAME "trigger6"
#define DRIVER_DESC "Magic Control Technology Trigger 6"

#define DRIVER_MAJOR 0
#define DRIVER_MINOR 2
#define DRIVER_PATCHLEVEL 7


struct trigger6_mode {
	u32 pixel_clock_khz;
	u16 refresh_rate_hz;
	u16 line_total_pixels;
	u16 line_active_pixels;
	u16 line_active_plus_front_porch_pixels;
	u16 line_sync_width;
	u16 frame_total_lines;
	u16 frame_active_lines;
	u16 frame_active_plus_front_porch_lines;
	u16 frame_sync_width;
	u16 unk8;
	u16 unk9;
	u16 unk10;
	u8 sync_polarity_0;
	u8 sync_polarity_1;
	u16 unk11;
} __packed;

struct trigger6_session {
	__le32 session_number;
	__le32 payload_length;
	__le32 dest_addr;
	__le32 fragment_length;
	__le32 offset;
	__le32 output_index;
	__le32 unk7;
	__le32 unk8;
} __packed;

#define TRIGGER6_JPEG_FORMAT 0xD
#define TRIGGER6_NV12_FORMAT 0x6
#define TRIGGER6_BGR24_FORMAT 0x9

struct trigger6_video_header {
	__le32 type; // 0x3 = full, 0x4 = partial?, 0x7 = partial??
	__le32 data_length;
	__le32 sequence_counter;
	__le32 unk4;	// values seen: 6, 9
	__le16 width;	// or height
	__le16 height;	// or width
	__le32 start_address;
	__le32 end_address;
	__le32 unk9;
	__le32 image_format; // 0xD for JPEG, 0x6 for NV12, 0x9 for BGR24
	__le32 unk11;
	__le32 unk12;
	__le32 unk13;
} __packed;

struct trigger6_device {
	struct drm_device drm;
	struct usb_interface *intf;

	struct drm_connector connector;
	// TODO Handle more pipes
	struct drm_simple_display_pipe display_pipe;

	struct trigger6_mode modes[30];

	struct usb_anchor pending;
	unsigned int pipe;
	struct trigger6_chunk *chunks;
	struct trigger6_worker *workers;
	atomic_t next_strip;
	struct urb *flip_session, *flip;
	atomic_t transfer_error;
	atomic64_t frames, partial_frames, payload_bytes, usb_errors;
	atomic64_t pixels, wait_ns, convert_ns, update_ns;
	unsigned int count, width, height;
	bool valid;
};

#define to_trigger6(x) container_of(x, struct trigger6_device, drm)

int trigger6_connector_init(struct trigger6_device *trigger6);
int trigger6_set_resolution(struct trigger6_device *trigger6,
			    struct trigger6_mode *mode);

int trigger6_read_modes(struct trigger6_device *trigger6, int output_index,
			int byte_offset, void *data, int length);
int trigger6_read_connector_status(struct trigger6_device *trigger6,
				   int output_index);

void trigger6_free_frame(struct trigger6_device *dev);
int trigger6_update_frame(struct trigger6_device *dev,
			  struct drm_plane_state *state,
			  const struct drm_plane_state *old_state);

int trigger6_enable_output(struct trigger6_device *trigger6);
int trigger6_disable_output(struct trigger6_device *trigger6);

enum drm_mode_status
trigger6_pipe_mode_valid(struct drm_simple_display_pipe *pipe,
			 const struct drm_display_mode *mode);

#endif

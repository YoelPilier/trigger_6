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

#ifdef TRIGGER6_SERVICE
#include <linux/miscdevice.h>
#define DRIVER_NAME "trigger6"
#define TRIGGER6_MAIN
#ifndef TRIGGER6_SOFTWARE_CURSOR
#define TRIGGER6_CURSOR
#endif
#elif defined(TRIGGER6_VK)
#include <linux/miscdevice.h>
#define DRIVER_NAME "trigger6_adaptive"
#elif defined(TRIGGER6_NV12_TRIAL)
#define DRIVER_NAME "trigger6_nvack"
#elif defined(TRIGGER6_RGB32)
#define DRIVER_NAME "trigger6_rgb32"
#elif defined(TRIGGER6_CURSOR)
#define DRIVER_NAME "trigger6_cursor"
#elif defined(TRIGGER6_STEPS)
#define DRIVER_NAME "trigger6_steps"
#elif defined(TRIGGER6_STREAM)
#include <linux/miscdevice.h>
#define DRIVER_NAME "trigger6_plane30"
#elif defined(TRIGGER6_JPEG_TRIAL)
#define DRIVER_NAME "trigger6_jpeg"
#else
#define DRIVER_NAME "trigger6"
#define TRIGGER6_MAIN
#endif
#define DRIVER_DESC "Magic Control Technology Trigger 6"

#define DRIVER_MAJOR 0
#define DRIVER_MINOR 2
#ifdef TRIGGER6_SERVICE
#define DRIVER_PATCHLEVEL 23
#elif defined(TRIGGER6_VK)
#define DRIVER_PATCHLEVEL 22
#elif defined(TRIGGER6_NV12_TRIAL)
#define DRIVER_PATCHLEVEL 17
#elif defined(TRIGGER6_RGB32)
#define DRIVER_PATCHLEVEL 14
#elif defined(TRIGGER6_CURSOR)
#define DRIVER_PATCHLEVEL 13
#elif defined(TRIGGER6_STEPS)
#define DRIVER_PATCHLEVEL 10
#elif defined(TRIGGER6_STREAM)
#define DRIVER_PATCHLEVEL 12
#elif defined(TRIGGER6_JPEG_TRIAL)
#define DRIVER_PATCHLEVEL 8
#else
#define DRIVER_PATCHLEVEL 15
#ifndef TRIGGER6_SOFTWARE_CURSOR
#define TRIGGER6_CURSOR
#endif
#endif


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
	__le32 fragment_flags; /* JPEG trace: bit 0 set before final fragment. */
	__le32 unk7;
	__le32 unk8;
} __packed;

#define TRIGGER6_JPEG_FORMAT 0xD
#define TRIGGER6_NV12_FORMAT 0x6
#define TRIGGER6_BGR24_FORMAT 0x9

struct trigger6_video_header {
	__le32 type; // 0x3 = primary frame, 0x4 = secondary frame, 0x7 = region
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
#ifdef TRIGGER6_CURSOR
	struct t6_cursor *cursor;
#endif

	struct trigger6_mode modes[30];

	struct usb_anchor pending;
	unsigned int pipe;
	struct trigger6_chunk *chunks;
	struct trigger6_worker *workers;
	atomic_t next_strip;
	struct urb *flip_session, *flip;
	atomic_t transfer_error;
	atomic64_t skipped;
	atomic64_t frames, partial_frames, payload_bytes, usb_errors;
	atomic64_t pixels, wait_ns, convert_ns, update_ns;
	unsigned int count, width, height;
#ifdef TRIGGER6_RGB32
	unsigned int cpp;
	atomic64_t direct_frames, swapped_frames;
#endif
	bool valid;
#ifdef TRIGGER6_JPEG_TRIAL
	struct mutex trial_lock;
	bool trial_used, showing_bars;
#ifdef TRIGGER6_STEPS
	unsigned int steps_sent, steps_replied, steps_restored;
#endif
#ifdef TRIGGER6_STREAM
	struct miscdevice bridge;
#ifdef TRIGGER6_VK
	u8 *snapshot;
	bool snapshot_valid, swap_rb;
	atomic64_t snapshots, imports, snapshot_ns;
#endif
	struct delayed_work fallback;
	wait_queue_head_t changed;
	atomic_t opened;
	unsigned long heartbeat;
	unsigned int generation, consumed, sequence, jpeg_cursor;
	atomic64_t jpeg_sent, jpeg_replied, jpeg_restored;
	atomic64_t jpeg_bulk_ns, jpeg_reply_ns, jpeg_lock_ns;
	bool streaming, registered;
#endif
#endif
};

#define to_trigger6(x) container_of(x, struct trigger6_device, drm)

int trigger6_connector_init(struct trigger6_device *trigger6);
int trigger6_set_resolution(struct trigger6_device *trigger6,
			    struct trigger6_mode *mode);

int trigger6_read_modes(struct trigger6_device *trigger6, int output_index,
			int byte_offset, void *data, int length);
int trigger6_read_connector_status(struct trigger6_device *trigger6,
				   int output_index);

#ifdef TRIGGER6_JPEG_TRIAL
int trigger6_jpeg_trial(struct trigger6_device *dev);
#ifdef TRIGGER6_STREAM
void trigger6_stream_init(struct trigger6_device *dev);
void trigger6_stream_stop(struct trigger6_device *dev);
#endif
#endif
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

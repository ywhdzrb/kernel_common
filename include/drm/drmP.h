/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * 5.10 兼容垫片：4.14 展讯 DRM 驱动使用的 drmP.h 在 5.10 已被拆分。
 * 只聚合 5.10 的新头文件，供 drivers/gpu/drm/sprd 的老代码编译用。
 */
#ifndef _DRM_P_H_
#define _DRM_P_H_

#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/idr.h>
#include <linux/fs.h>
#include <linux/file.h>
#include <linux/dma-mapping.h>
#include <linux/uaccess.h>
#include <linux/io.h>
#include <linux/platform_device.h>

#include <drm/drm.h>
#include <drm/drm_print.h>
#include <drm/drm_drv.h>
#include <drm/drm_device.h>
#include <drm/drm_file.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_gem.h>
#include <drm/drm_crtc.h>
#include <drm/drm_crtc_helper.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_vblank.h>
#include <drm/drm_encoder.h>
#include <drm/drm_connector.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_modes.h>
#include <drm/drm_property.h>
#include <drm/drm_blend.h>
#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_plane.h>
#include <drm/drm_plane_helper.h>
#include <drm/drm_fb_helper.h>
#include <drm/drm_gem_cma_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_of.h>
#include <drm/drm_bridge.h>
#include <drm/drm_panel.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_color_mgmt.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_edid.h>

/* 5.10 兼容：4.14 的 drm_format_plane_cpp */
static inline int drm_format_plane_cpp(uint32_t format, int plane)
{
	const struct drm_format_info *info = drm_format_info(format);

	if (!info || plane < 0 || plane >= info->num_planes)
		return 0;
	return info->cpp[plane];
}

#endif /* _DRM_P_H_ */

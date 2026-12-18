/* SPDX-License-Identifier: GPL-2.0-only */
/* 5.10 兼容：5.10 的 ion 头在 include/linux/ion.h，此处只声明展讯 sprd_gem 用到的 API */
#ifndef _SPRD_DRM_ION_COMPAT_H
#define _SPRD_DRM_ION_COMPAT_H

#include <linux/types.h>
#include <uapi/linux/sprd_ion.h>

struct dma_buf;

#ifndef ION_HEAP_ID_MASK_FB
#define ION_HEAP_ID_MASK_FB (1 << 1)
#endif

struct dma_buf *ion_new_alloc(size_t len, unsigned int heap_id_mask,
			      unsigned int flags);
void *sprd_ion_map_kernel(struct dma_buf *dmabuf, unsigned long offset);
int sprd_ion_unmap_kernel(struct dma_buf *dmabuf, unsigned long offset);
int sprd_ion_get_phys_addr_by_db(struct dma_buf *dmabuf,
				 unsigned long *phys_addr, size_t *size);
int sprd_ion_is_reserved(int fd, struct dma_buf *dmabuf, bool *reserved);

#endif

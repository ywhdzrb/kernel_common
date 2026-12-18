# SPDX-License-Identifier: GPL-2.0
# Spreadtrum multimedia DVFS driver (port of 4.14 mmdvfs.ko, sharkl5)

ccflags-y += -I$(src)/r1p0/mm_dvfs_devfreq \
	     -I$(src)/r1p0/mmsys_comm \
	     -I$(src)/r1p0/dvfs_driver/dvfs_driver_common \
	     -I$(src)/r1p0/dvfs_driver/dvfs_reg_param/sharkl5 \
	     -I$(srctree)/drivers/misc/sprd_camera/common \
	     -I$(srctree)/drivers/devfreq \
	     -I$(srctree)/drivers/staging/android/ion

obj-$(CONFIG_SPRD_MMDVFS) += mmdvfs.o

mmdvfs-y := \
	r1p0/mm_dvfs_devfreq/cpp_dvfs_governor.o \
	r1p0/mm_dvfs_devfreq/dcam_axi_dvfs_governor.o \
	r1p0/mm_dvfs_devfreq/dcam_if_dvfs_governor.o \
	r1p0/mm_dvfs_devfreq/fd_dvfs_governor.o \
	r1p0/mm_dvfs_devfreq/isp_dvfs_governor.o \
	r1p0/mm_dvfs_devfreq/jpg_dvfs_governor.o \
	r1p0/mm_dvfs_devfreq/mmsys_dvfs_devfreq.o \
	r1p0/mm_dvfs_devfreq/mmsys_dvfs_governor.o \
	r1p0/mm_dvfs_devfreq/mtx_dvfs_governor.o \
	r1p0/mmsys_comm/mm_devfreq_common.o \
	r1p0/mmsys_comm/mm_dvfs_queue.o \
	r1p0/mmsys_comm/mmsys_dvfs_comm.o \
	r1p0/dvfs_driver/dvfs_driver_common/cpp_dvfs.o \
	r1p0/dvfs_driver/dvfs_driver_common/dcam_axi_dvfs.o \
	r1p0/dvfs_driver/dvfs_driver_common/dcam_if_dvfs.o \
	r1p0/dvfs_driver/dvfs_driver_common/fd_dvfs.o \
	r1p0/dvfs_driver/dvfs_driver_common/isp_dvfs.o \
	r1p0/dvfs_driver/dvfs_driver_common/jpg_dvfs.o \
	r1p0/dvfs_driver/dvfs_driver_common/mmsys_dvfs.o \
	r1p0/dvfs_driver/dvfs_driver_common/mtx_dvfs.o \
	r1p0/dvfs_driver/dvfs_reg_param/sharkl5/mm_dvfs_table.o

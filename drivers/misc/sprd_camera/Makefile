ccflags-y += -DPROJ_SHARKL5 -include $(src)/cam_compat.h -Wno-error=strict-prototypes \
             -I$(src)/common \
             -I$(src)/interface \
             -I$(src)/isp2.6/inc \
             -I$(src)/isp2.6/adpt/sharkl5/inc \
             -I$(src)/isp2.6/test \
             -I$(src)/sensor \
             -I$(src)/csi2/receiver_r2p1 \
             -I$(src)/cpp \
             -I$(src)/fd \
             -I$(src)/flash \
             -I$(src)/flash/ocp8137 \
             -I$(src)/flash/sc2703s \
             -I$(srctree)/drivers/staging/android/ion

sprd_camera-y := $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/isp2.6/src/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/isp2.6/adpt/sharkl5/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/isp2.6/adpt/sharkl5/block/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/isp2.6/test/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/isp2.6/compat/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/sensor/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/csi2/receiver_r2p1/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/cpp/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/fd/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/flash/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/flash/ocp8137/*.c))
sprd_camera-y += $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/flash/sc2703s/*.c))

obj-$(CONFIG_SPRD_CAMERA) := sprd_camera.o

# drivers/wcn/fm/driver/fm_sdio/Makefile
ccflags-y += -DDEBUG

obj-$(CONFIG_WCN_FM) += sprd_fm.o
sprd_fm-y := $(patsubst $(src)/%.c,%.o,$(wildcard $(src)/*.c))

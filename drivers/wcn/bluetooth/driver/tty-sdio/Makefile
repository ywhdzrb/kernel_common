# drivers/wcn/bluetooth/driver/tty-sdio/Makefile
ccflags-y += -DDEBUG

obj-$(CONFIG_WCN_BT) += sprdbt_tty.o
sprdbt_tty-y := $(patsubst $(src)/%.c,%.o,$(filter-out %.mod.c,$(wildcard $(src)/*.c $(src)/alignment/*.c)))

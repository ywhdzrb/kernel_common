// SPDX-License-Identifier: GPL-2.0-only
/*
 * DW 触摸定制节点（/sys/devices/virtual/dw-tp/device/）
 *
 * 原厂 dw_hyn_dev_init 反汇编：
 *   class "dw-tp"，device "device"，三个属性：
 *     hyn_gesture_mode   （rw，写 '1'/'0' 或 1/0，操作 hyn_ts_data->gesture_mode）
 *     hyn_gesture_2click （rw，同上，操作 gesture_2click）
 *     tpname             （ro，显示 "hyn_ts"）
 *
 * 原厂直接写 hyn 触摸驱动私有结构字段；这里用本模块全局变量保存，
 * 触摸驱动（hyn 新架构）可读取使用。
 */

#include <linux/module.h>
#include <linux/device.h>
#include <linux/slab.h>

static int dw_gesture_mode;
static int dw_gesture_2click;

static ssize_t dw_show_hyn_gesture_mode(struct device *dev,
                                        struct device_attribute *attr, char *buf)
{
    return sprintf(buf, "%d\n", dw_gesture_mode);
}

static ssize_t dw_store_hyn_gesture_mode(struct device *dev,
                                         struct device_attribute *attr,
                                         const char *buf, size_t count)
{
    if (buf[0] == '1' || buf[0] == 1)
        dw_gesture_mode = 1;
    else if (buf[0] == '0' || buf[0] == 0)
        dw_gesture_mode = 0;
    else
        return count;

    dev_info(dev, "gesture_mode = %d\n", dw_gesture_mode);
    return count;
}
static DEVICE_ATTR(hyn_gesture_mode, 0664,
                   dw_show_hyn_gesture_mode, dw_store_hyn_gesture_mode);

static ssize_t dw_show_hyn_gesture_2click(struct device *dev,
                                          struct device_attribute *attr, char *buf)
{
    return sprintf(buf, "%d\n", dw_gesture_2click);
}

static ssize_t dw_store_hyn_gesture_2click(struct device *dev,
                                           struct device_attribute *attr,
                                           const char *buf, size_t count)
{
    if (buf[0] == '1' || buf[0] == 1)
        dw_gesture_2click = 1;
    else if (buf[0] == '0' || buf[0] == 0)
        dw_gesture_2click = 0;
    else
        return count;

    dev_info(dev, "gesture_2click = %d\n", dw_gesture_2click);
    return count;
}
static DEVICE_ATTR(hyn_gesture_2click, 0664,
                   dw_show_hyn_gesture_2click, dw_store_hyn_gesture_2click);

static ssize_t tpname_show(struct device *dev, struct device_attribute *attr,
                           char *buf)
{
    return sprintf(buf, "hyn_ts\n");
}
static DEVICE_ATTR_RO(tpname);

static struct attribute *dw_tp_attrs[] = {
    &dev_attr_hyn_gesture_mode.attr,
    &dev_attr_hyn_gesture_2click.attr,
    &dev_attr_tpname.attr,
    NULL,
};

static const struct attribute_group dw_tp_attr_group = {
    .attrs = dw_tp_attrs,
};

static struct class *dw_tp_class;
static struct device *dw_tp_dev;

static int __init dw_hyn_dev_init(void)
{
    int ret;

    dw_tp_class = class_create(THIS_MODULE, "dw-tp");
    if (IS_ERR(dw_tp_class)) {
        pr_err("Failed to create class(dw-tp)!\n");
        return PTR_ERR(dw_tp_class);
    }

    dw_tp_dev = device_create(dw_tp_class, NULL, 0, NULL, "device");
    if (IS_ERR(dw_tp_dev)) {
        pr_err("Failed to create device(tp_cmd_dev)!\n");
        class_destroy(dw_tp_class);
        return PTR_ERR(dw_tp_dev);
    }

    ret = sysfs_create_group(&dw_tp_dev->kobj, &dw_tp_attr_group);
    if (ret)
        pr_err("Failed to create sysfs group(dw-tp): %d\n", ret);

    pr_info("dw-tp device init done\n");
    return 0;
}

static void __exit dw_hyn_dev_exit(void)
{
    sysfs_remove_group(&dw_tp_dev->kobj, &dw_tp_attr_group);
    device_destroy(dw_tp_class, 0);
    class_destroy(dw_tp_class);
}

module_init(dw_hyn_dev_init);
module_exit(dw_hyn_dev_exit);

MODULE_AUTHOR("tikva");
MODULE_DESCRIPTION("DW touch customized sysfs nodes");
MODULE_LICENSE("GPL v2");

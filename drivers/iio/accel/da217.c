// SPDX-License-Identifier: GPL-2.0-only
/*
 * DA217/MIR3DA 3-Axis Accelerometer + Step Counter Driver
 *
 * 对接 W527 手表传感器 HAL（sensors.ums312.so）：
 *   - input "accelerometer"：EV_ABS ABS_X/Y/Z，±2g 量程（-2048..2047 mg）
 *   - input "step_counter"：EV_ABS ABS_X，0..65535
 *   - class "xr-gsensor"/"device"：HAL 从 /sys/class/xr-gsensor/device/ 读计步与开关
 *
 * 寄存器协议来自原厂镜像 mir3da 驱动反汇编（DA217，I2C 0x26，CHIP_ID=0x13）：
 *   0x00 SPI/复位控制，0x01 CHIP_ID，0x02..0x07 XYZ LSB/MSB
 *   0x0D..0x12 计步数据块（前两字节为步数，高字节在前）
 *   0x11 MODE_BW（0x1E 普通模式 500Hz，0x9E 挂起）
 *
 * 轮询用 delayed work：i2c 读必须能睡眠，中断上下文不适合。
 */

#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/workqueue.h>
#include <linux/jiffies.h>
#include <linux/pm.h>
#include <linux/device.h>
#include <linux/slab.h>

#define DA217_REG_SPI_CFG      0x00
#define DA217_REG_CHIP_ID      0x01
#define DA217_REG_ACC_X_LSB    0x02
#define DA217_REG_ACC_X_MSB    0x03
#define DA217_REG_ACC_Y_LSB    0x04
#define DA217_REG_ACC_Y_MSB    0x05
#define DA217_REG_ACC_Z_LSB    0x06
#define DA217_REG_ACC_Z_MSB    0x07
#define DA217_REG_STEP_BLOCK   0x0D
#define DA217_REG_MODE_BW      0x11

#define DA217_CHIP_ID          0x13
#define DA217_MODE_ENABLE      0x1E   /* 普通模式，BW=500Hz */
#define DA217_MODE_DISABLE     0x9E   /* 挂起模式 */
#define DA217_SOFT_RESET_BITS  ((1 << 2) | (1 << 5))

#define DA217_POLL_INTERVAL    10     /* ms */
#define DA217_STEP_INTERVAL    100    /* ms，步数寄存器更新慢 */

struct da217_data {
    struct i2c_client *client;
    struct input_dev *input;
    struct input_dev *step_input;
    struct delayed_work work;
    struct class *cls;
    struct device *dev;
    bool enable;
    int delay_ms;
    u16 last_steps;
};

static int da217_soft_reset(struct i2c_client *client)
{
    u8 val;
    int ret;

    ret = i2c_smbus_read_byte_data(client, DA217_REG_SPI_CFG);
    if (ret < 0)
        return ret;
    val = (u8)ret | DA217_SOFT_RESET_BITS;
    ret = i2c_smbus_write_byte_data(client, DA217_REG_SPI_CFG, val);
    if (ret < 0)
        return ret;
    msleep(20);
    return 0;
}

static int da217_enable(struct i2c_client *client, bool on)
{
    return i2c_smbus_write_byte_data(client, DA217_REG_MODE_BW,
                                     on ? DA217_MODE_ENABLE : DA217_MODE_DISABLE);
}

/* 读 XYZ：12 位右对齐，每轴 LSB 低 4 位有效，MSB 8 位。
 * 返回 mg（±2g 量程 1LSB ≈ 1mg），与 HAL 期望的 ±2048 匹配。 */
static int da217_read_accel(struct da217_data *data, s16 *x, s16 *y, s16 *z)
{
    struct i2c_client *client = data->client;
    u8 buf[6];
    int ret;

    ret = i2c_smbus_read_i2c_block_data(client, DA217_REG_ACC_X_LSB, 6, buf);
    if (ret < 0)
        return ret;

#define DA217_AXIS(lo, hi) ((s16)(((u16)(hi) << 8) | ((lo) & 0xF0)) >> 4)
    *x = DA217_AXIS(buf[0], buf[1]);
    *y = DA217_AXIS(buf[2], buf[3]);
    *z = DA217_AXIS(buf[4], buf[5]);
#undef DA217_AXIS
    return 0;
}

static int da217_read_steps(struct da217_data *data, u16 *steps)
{
    u8 buf[6];
    int ret;

    ret = i2c_smbus_read_i2c_block_data(data->client, DA217_REG_STEP_BLOCK, 6, buf);
    if (ret < 0)
        return ret;
    /* 原厂 mir3da_read_step 逻辑：首字节为高字节 */
    *steps = (u16)((buf[0] << 8) | buf[1]);
    return 0;
}

static void da217_work_handler(struct work_struct *work)
{
    struct da217_data *data = container_of(to_delayed_work(work),
                                           struct da217_data, work);
    s16 x, y, z;
    static unsigned int step_div;

    if (!data->enable)
        return;

    if (da217_read_accel(data, &x, &y, &z) == 0) {
        input_report_abs(data->input, ABS_X, x);
        input_report_abs(data->input, ABS_Y, y);
        input_report_abs(data->input, ABS_Z, z);
        input_sync(data->input);
    }

    if (++step_div >= DA217_STEP_INTERVAL / DA217_POLL_INTERVAL) {
        u16 steps;
        step_div = 0;
        if (da217_read_steps(data, &steps) == 0 && steps != data->last_steps) {
            data->last_steps = steps;
            input_report_abs(data->step_input, ABS_X, steps);
            input_sync(data->step_input);
        }
    }

    if (data->enable)
        schedule_delayed_work(&data->work, msecs_to_jiffies(data->delay_ms));
}

static ssize_t gsensor_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct da217_data *data = dev_get_drvdata(dev);
    return sprintf(buf, "%d\n", data->enable ? 1 : 0);
}

static ssize_t gsensor_store(struct device *dev, struct device_attribute *attr,
                             const char *buf, size_t count)
{
    struct da217_data *data = dev_get_drvdata(dev);
    int val;

    if (kstrtoint(buf, 10, &val))
        return -EINVAL;

    data->enable = val != 0;
    if (data->enable) {
        da217_enable(data->client, true);
        schedule_delayed_work(&data->work, msecs_to_jiffies(data->delay_ms));
    } else {
        cancel_delayed_work_sync(&data->work);
        da217_enable(data->client, false);
    }
    return count;
}
static DEVICE_ATTR_RW(gsensor);

static ssize_t scsensor_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct da217_data *data = dev_get_drvdata(dev);
    u16 steps;

    if (da217_read_steps(data, &steps))
        return -EIO;
    return sprintf(buf, "%u\n", steps);
}
static DEVICE_ATTR_RO(scsensor);

static ssize_t delay_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct da217_data *data = dev_get_drvdata(dev);
    return sprintf(buf, "%d\n", data->delay_ms);
}

static ssize_t delay_store(struct device *dev, struct device_attribute *attr,
                           const char *buf, size_t count)
{
    struct da217_data *data = dev_get_drvdata(dev);
    int val;

    if (kstrtoint(buf, 10, &val) || val <= 0)
        return -EINVAL;
    data->delay_ms = val;
    return count;
}
static DEVICE_ATTR_RW(delay);

static ssize_t gsensorname_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    return sprintf(buf, "da217\n");
}
static DEVICE_ATTR_RO(gsensorname);

static ssize_t enable_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    return gsensor_show(dev, attr, buf);
}
static ssize_t enable_store(struct device *dev, struct device_attribute *attr,
                            const char *buf, size_t count)
{
    return gsensor_store(dev, attr, buf, count);
}
static DEVICE_ATTR_RW(enable);

static struct attribute *da217_attrs[] = {
    &dev_attr_gsensor.attr,
    &dev_attr_enable.attr,
    &dev_attr_scsensor.attr,
    &dev_attr_delay.attr,
    &dev_attr_gsensorname.attr,
    NULL,
};

static const struct attribute_group da217_attr_group = {
    .attrs = da217_attrs,
};

static int da217_probe(struct i2c_client *client,
                       const struct i2c_device_id *id)
{
    struct da217_data *data;
    struct input_dev *input;
    int ret;

    ret = i2c_smbus_read_byte_data(client, DA217_REG_CHIP_ID);
    if (ret != DA217_CHIP_ID) {
        dev_err(&client->dev, "Invalid chip ID: 0x%02x\n", ret);
        return (ret < 0) ? ret : -ENODEV;
    }

    data = devm_kzalloc(&client->dev, sizeof(*data), GFP_KERNEL);
    if (!data)
        return -ENOMEM;

    data->client = client;
    data->enable = true;
    data->delay_ms = DA217_POLL_INTERVAL;
    data->last_steps = 0xFFFF;

    ret = da217_soft_reset(client);
    if (ret)
        return ret;

    ret = da217_enable(client, true);
    if (ret)
        return ret;

    input = devm_input_allocate_device(&client->dev);
    if (!input)
        return -ENOMEM;

    data->input = input;
    input->name = "accelerometer";
    input->id.bustype = BUS_I2C;
    input->dev.parent = &client->dev;
    __set_bit(EV_ABS, input->evbit);
    input_set_abs_params(input, ABS_X, -2048, 2047, 0, 0);
    input_set_abs_params(input, ABS_Y, -2048, 2047, 0, 0);
    input_set_abs_params(input, ABS_Z, -2048, 2047, 0, 0);

    ret = input_register_device(input);
    if (ret) {
        da217_enable(client, false);
        return ret;
    }

    data->step_input = devm_input_allocate_device(&client->dev);
    if (!data->step_input)
        return -ENOMEM;
    data->step_input->name = "step_counter";
    data->step_input->id.bustype = BUS_I2C;
    data->step_input->dev.parent = &client->dev;
    __set_bit(EV_ABS, data->step_input->evbit);
    input_set_abs_params(data->step_input, ABS_X, 0, 65535, 0, 0);

    ret = input_register_device(data->step_input);
    if (ret)
        return ret;

    data->cls = class_create(THIS_MODULE, "xr-gsensor");
    if (IS_ERR(data->cls)) {
        dev_err(&client->dev, "class_create failed\n");
        return PTR_ERR(data->cls);
    }

    data->dev = device_create(data->cls, &client->dev, 0, data, "device");
    if (IS_ERR(data->dev)) {
        dev_err(&client->dev, "device_create failed\n");
        return PTR_ERR(data->dev);
    }

    ret = sysfs_create_group(&data->dev->kobj, &da217_attr_group);
    if (ret)
        dev_err(&client->dev, "sysfs group failed: %d\n", ret);

    INIT_DELAYED_WORK(&data->work, da217_work_handler);
    schedule_delayed_work(&data->work, msecs_to_jiffies(data->delay_ms));

    i2c_set_clientdata(client, data);
    dev_info(&client->dev, "DA217 accelerometer probed\n");
    return 0;
}

static int da217_remove(struct i2c_client *client)
{
    struct da217_data *data = i2c_get_clientdata(client);

    cancel_delayed_work_sync(&data->work);
    da217_enable(client, false);
    if (!IS_ERR_OR_NULL(data->dev)) {
        sysfs_remove_group(&data->dev->kobj, &da217_attr_group);
        device_destroy(data->cls, 0);
    }
    if (!IS_ERR_OR_NULL(data->cls))
        class_destroy(data->cls);
    return 0;
}

static int da217_suspend(struct device *dev)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct da217_data *data = i2c_get_clientdata(client);

    cancel_delayed_work_sync(&data->work);
    da217_enable(client, false);
    return 0;
}

static int da217_resume(struct device *dev)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct da217_data *data = i2c_get_clientdata(client);
    int ret;

    ret = da217_enable(client, true);
    if (ret)
        return ret;

    if (data->enable)
        schedule_delayed_work(&data->work, msecs_to_jiffies(data->delay_ms));
    return 0;
}

static SIMPLE_DEV_PM_OPS(da217_pm_ops, da217_suspend, da217_resume);

static const struct of_device_id da217_of_match[] = {
    { .compatible = "da,da217" },
    { }
};
MODULE_DEVICE_TABLE(of, da217_of_match);

static struct i2c_driver da217_driver = {
    .driver = {
        .name           = "da217",
        .of_match_table = da217_of_match,
        .pm             = &da217_pm_ops,
    },
    .probe      = da217_probe,
    .remove     = da217_remove,
    .id_table   = NULL,
};
module_i2c_driver(da217_driver);

MODULE_AUTHOR("ZeroDreamCat <neko@0w0.cafe>");
MODULE_DESCRIPTION("DA217 3-Axis Accelerometer + Step Counter Driver");
MODULE_LICENSE("GPL v2");

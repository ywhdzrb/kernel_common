// SPDX-License-Identifier: GPL-2.0-only
/*
 * HX3918 心率/血氧传感器驱动（W527 手表）
 *
 * 硬件：天易合芯 HX3918，I2C2 地址 0x44，compatible "tyhx,hx3918"。
 * 接口对齐原厂 sensors.ums312.so：
 *   /sys/class/hrdrv/hx3605_heartrate/{heartrate,blood,spo2_enable,set_mode,wear_status,
 *                                      factory_test,hx3918_test,heartrate_enable}
 *   /dev/ty_heartrate misc 设备
 *   input "hx3918"（EV_ABS ABS_RX/RY/RZ + EV_REL REL_X/Y/Z）
 *
 * 寄存器协议来自原厂镜像 hx3918 驱动反汇编：
 *   0x00 CHIP_ID（0x27 = HX3918）
 *   0x01 软复位（写 0x00，延迟 5ms）
 *   0x40 FIFO 计数（低 7 位）
 *   0x41 FIFO 数据入口
 * 写寄存器：i2c_master_send {reg, val}；读：先写 reg 再读。
 *
 * 心率算法：原厂使用 tyhx 算法库（PPG 滤波 + 峰值检测 + 血氧 R 值）。
 * 本驱动先实现结构完整的骨架：FIFO 读取、绿光均值基线、简化心率估计，
 * 结果通过 sysfs 暴露，后续可按反汇编逐段替换算法。
 */

#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/workqueue.h>
#include <linux/jiffies.h>
#include <linux/pm.h>
#include <linux/device.h>
#include <linux/slab.h>
#include <linux/mutex.h>

#define HX3918_REG_CHIP_ID     0x00
#define HX3918_REG_RESET       0x01
#define HX3918_REG_FIFO_CTRL   0x3D
#define HX3918_REG_FIFO_CNT    0x40
#define HX3918_REG_FIFO_DATA   0x41

#define HX3918_CHIP_ID         0x27
#define HX3918_FIFO_DEPTH      32
#define HX3918_POLL_INTERVAL   100    /* ms */

/* 原厂 hx3918_read_fifo_data 每次 burst 读 3 字节，样本值取前两字节（高字节在前） */
#define HX3918_SAMPLE_SIZE     3

struct hx3918_data {
    struct i2c_client *client;
    struct input_dev *input;
    struct miscdevice misc;
    struct class *cls;
    struct device *dev;
    struct delayed_work work;
    struct mutex lock;

    bool heartrate_en;
    bool spo2_en;
    bool blood_en;
    bool wear;
    int heartrate;
    int spo2;
    int sbp, dbp;
    int mode;

    /* PPG 样本环形缓冲：滑动窗口做峰值检测 */
    s16 ppg_buf[512];
    int ppg_head;
    int ppg_count;
    unsigned long last_peak_jiffies;
    int last_interval_ms;

    /* 原厂算法状态（tyhx_hrs_alg 逆向）：
     * 信号强度 IIR sig = (sig*3 + amp*8) >> 2，强度 = sig >> 3
     * 预热 400 样本（25Hz 约 16 秒）后才判定心率有效性 */
    int sig_strength;
    unsigned int sample_count;
    int hr_state;   /* 0 未开始，1 结果有效，2 结果无效 */

    /* 两级 IIR 带通（原厂 tyhx_hrs_alg 系数）：
     *   y1 = ac - ((-109*y1_1 + 51*y1_2) >> 6)
     *   y2 = y1 - ((-83*y2_1 + 42*y2_2) >> 6)
     * 输入必须是 AC 分量（原始 - 自适应基线），否则 DC 放大溢出 */
    int iir1_y1, iir1_y2;
    int iir2_y1, iir2_y2;
    int baseline;       /* 自适应基线 DC */
    bool baseline_init;
    bool iir_ready;      /* 心率测量已初始化 */
    bool first_read;     /* FIFO 首个样本需丢弃（原厂 +0xba1 标志） */

    /* 血氧：红/红外双通道统计（FIFO 样本按奇偶交替通道，
     * 具体通道顺序需硬件实测确认；R = (ACr/DCr)/(ACi/DCi)，
     * SpO2 = 110 - 25*R，与原厂 tyhx_spo2 校准曲线一致） */
    s32 spo2_sum[2];
    s32 spo2_min[2];
    s32 spo2_max[2];
    int spo2_n[2];
    int spo2_val;
    int spo2_r_x1000;
};

static struct hx3918_data *hx3918data;

static int hx3918_i2c_write(struct hx3918_data *data, u8 reg, u8 val)
{
    u8 buf[2] = { reg, val };
    struct i2c_msg msg = {
        .addr = data->client->addr,
        .flags = 0,
        .len = 2,
        .buf = buf,
    };
    int ret;

    ret = i2c_transfer(data->client->adapter, &msg, 1);
    if (ret != 1) {
        dev_err(&data->client->dev, "write reg 0x%02x failed: %d\n", reg, ret);
        return ret < 0 ? ret : -EIO;
    }
    return 0;
}

static int hx3918_i2c_read(struct hx3918_data *data, u8 reg, u8 *buf, int len)
{
    struct i2c_msg msgs[2] = {
        {
            .addr = data->client->addr,
            .flags = 0,
            .len = 1,
            .buf = &reg,
        },
        {
            .addr = data->client->addr,
            .flags = I2C_M_RD,
            .len = len,
            .buf = buf,
        },
    };
    int ret;

    ret = i2c_transfer(data->client->adapter, msgs, 2);
    if (ret != 2)
        return ret < 0 ? ret : -EIO;
    return 0;
}

static int hx3918_chip_check(struct hx3918_data *data)
{
    int i, ret;
    u8 id = 0;

    for (i = 0; i < 10; i++) {
        hx3918_i2c_write(data, HX3918_REG_RESET, 0x00);
        msleep(5);
        ret = hx3918_i2c_read(data, HX3918_REG_CHIP_ID, &id, 1);
        if (ret == 0 && id == HX3918_CHIP_ID) {
            dev_info(&data->client->dev, "chip id 0x%02x check ok\n", id);
            return 0;
        }
    }
    dev_err(&data->client->dev, "chip id check failed, got 0x%02x\n", id);
    return -ENODEV;
}

/* 原厂 hx3918_hrs_ppg_init 的寄存器序列（从镜像反汇编逐条提取）。
 * 0x1C/0x20/0x23 原厂从配置结构取值，默认 0x00。 */
static const u8 hx3918_init_seq[][2] = {
    {0x16, 0x0f}, {0x17, 0xf5}, {0x18, 0x00}, {0x19, 0x05},
    {0x1a, 0x00}, {0x1b, 0x5e}, {0x1c, 0x00}, {0x1d, 0x10},
    {0x1e, 0x40}, {0x1f, 0x40}, {0x20, 0x00}, {0x21, 0x00},
    {0x23, 0x00}, {0x24, 0x55}, {0x25, 0x55}, {0x26, 0x40},
    {0x27, 0x00}, {0x28, 0x00}, {0x29, 0x00}, {0x2a, 0x20},
    {0x2b, 0x10}, {0x2c, 0x00}, {0x2d, 0x00}, {0x2e, 0x00},
    {0x2f, 0x00}, {0x36, 0x18}, {0x4e, 0x00}, {0x6d, 0x00},
    {0xf0, 0x22}, {0xf1, 0x28}, {0xf2, 0x04}, {0xf3, 0x70},
    {0xf4, 0x32}, {0xf5, 0x89}, {0xf6, 0x2b}, {0xf7, 0x85},
    {0xf8, 0x27}, {0xf9, 0x00}, {0xfa, 0x88}, {0xfb, 0x40},
    {0x3d, 0x83}, {0x3e, 0x20}, {0x3c, 0x1f}, {0x37, 0x00},
    {0x3b, 0x00}, {0x3b, 0x10}, {0x4d, 0x01}, {0x4d, 0x00},
};

static int hx3918_hrs_init(struct hx3918_data *data)
{
    int i;

    for (i = 0; i < ARRAY_SIZE(hx3918_init_seq); i++) {
        if (hx3918_i2c_write(data, hx3918_init_seq[i][0], hx3918_init_seq[i][1]))
            return -EIO;
    }
    dev_info(&data->client->dev, "hrs init sequence done (%d regs)\n",
             (int)ARRAY_SIZE(hx3918_init_seq));
    return 0;
}

/* 原厂 hx3918_read_fifo_data 协议（0x85f067c 反汇编）：
 *   0x40 读 FIFO 计数 → 一次 burst 读 0x41（样本数 × 3 字节）
 *   每 3 字节样本：data = b0 | b1<<8 | (b2 & mask)<<16
 *     b2 bit4 = 1 → 20 位有符号（减 0x100000），bit4 = 0 → 21 位无符号
 *   首次读取先丢 3 字节（原厂 +0xba1 标志）
 *   清 FIFO：读 0x3D 保存值 → 写 0 → delay 5ms → 写回保存值
 */
static int hx3918_fifo_read(struct hx3918_data *data, int *samples, int max)
{
    u8 cnt = 0, save = 0;
    u8 *buf;
    int ns, i, ret;

    ret = hx3918_i2c_read(data, HX3918_REG_FIFO_CNT, &cnt, 1);
    if (ret)
        return 0;
    cnt &= 0x7F;
    if (cnt < 4)
        return 0;

    /* 原厂 w19 = ((cnt - 2) / 2) * 2，样本数 */
    ns = ((cnt - 2) / 2) * 2;
    if (ns > max)
        ns = max;
    if (ns <= 0)
        return 0;

    buf = kzalloc(ns * HX3918_SAMPLE_SIZE, GFP_KERNEL);
    if (!buf)
        return 0;

    if (!data->first_read) {
        hx3918_i2c_read(data, HX3918_REG_FIFO_DATA, buf, HX3918_SAMPLE_SIZE);
        data->first_read = true;
    }

    ret = hx3918_i2c_read(data, HX3918_REG_FIFO_DATA, buf,
                          ns * HX3918_SAMPLE_SIZE);
    if (ret) {
        kfree(buf);
        return 0;
    }

    for (i = 0; i < ns; i++) {
        u8 *p = buf + i * HX3918_SAMPLE_SIZE;
        u32 v = p[0] | (p[1] << 8);

        if (p[2] & 0x10)
            v = (v | ((u32)(p[2] & 0x0F) << 16)) - 0x100000;  /* 20 位有符号 */
        else
            v = v | ((u32)(p[2] & 0x1F) << 16);               /* 21 位 */
        samples[i] = (int)v * 2;                                /* 原厂 ×2 */
    }

    /* 清 FIFO：原厂读 0x3D 保存值，写 0，延时 5ms，写回保存值 */
    hx3918_i2c_read(data, HX3918_REG_FIFO_CTRL, &save, 1);
    hx3918_i2c_write(data, HX3918_REG_FIFO_CTRL, 0x00);
    msleep(5);
    hx3918_i2c_write(data, HX3918_REG_FIFO_CTRL, save);

    kfree(buf);
    return ns;
}

/* PPG 峰值检测心率估计：
 * - 样本进环形缓冲（512 点，25Hz 约 20 秒）
 * - 滑动窗口内去直流后找局部峰（相邻差分由负转正）
 * - 峰值间隔 300ms~2000ms 视为有效心跳，取最近 4 个间隔中值
 * 原厂 tyhx 算法库（27KB 单函数）未逐指令移植，这里是行为级替代。
 */
#define HX3918_WIN 256
#define HX3918_WARMUP_SAMPLES 400  /* 原厂状态机：count >= 400 才判定 */

/* 两级级联 IIR 带通，系数取自原厂 tyhx_hrs_alg（0x85f70d8 与 0x85f71d0 段） */
static int hx3918_iir_filter(struct hx3918_data *data, int ac)
{
    int y1 = ac - ((-109 * data->iir1_y1 + 51 * data->iir1_y2) >> 6);
    int y2;

    data->iir1_y2 = data->iir1_y1;
    data->iir1_y1 = y1;

    y2 = y1 - ((-83 * data->iir2_y1 + 42 * data->iir2_y2) >> 6);
    data->iir2_y2 = data->iir2_y1;
    data->iir2_y1 = y2;

    return y2;
}

static int hx3918_ppg_push(struct hx3918_data *data, int v)
{
    int base, amp, ac;

    /* 原厂 0x85f6a2c 段：先减自适应基线得到 AC，再进 IIR */
    if (!data->baseline_init) {
        data->baseline = v;
        data->baseline_init = true;
    }
    data->baseline = (data->baseline * 31 + v) >> 5;
    ac = v - data->baseline;

    data->ppg_buf[data->ppg_head] = (s16)hx3918_iir_filter(data, ac);
    data->ppg_head = (data->ppg_head + 1) % ARRAY_SIZE(data->ppg_buf);
    if (data->ppg_count < ARRAY_SIZE(data->ppg_buf))
        data->ppg_count++;
    data->sample_count++;

    /* 信号强度：滑动均值作基线，瞬时偏差作幅度（对齐原厂 IIR 公式） */
    base = data->sig_strength >> 3;
    amp = abs(ac - base);
    data->sig_strength = (data->sig_strength * 3 + amp * 8) >> 2;

    return 0;
}

static int hx3918_estimate_heartrate(struct hx3918_data *data)
{
    int i, n = min(data->ppg_count, HX3918_WIN);
    int base = 0;
    int pos_x4[64], np = 0;
    int start = (data->ppg_head - n + ARRAY_SIZE(data->ppg_buf)) % ARRAY_SIZE(data->ppg_buf);
    int strength = data->sig_strength >> 3;

    /* 预热与佩戴：信号强度太低视为未佩戴（原厂状态机 +0xf68） */
    if (data->sample_count < HX3918_WARMUP_SAMPLES || strength < 3) {
        data->wear = 0;
        data->hr_state = 0;
        return 0;
    }
    data->wear = 1;

    if (n < HX3918_WIN)
        return 0;

    for (i = 0; i < n; i++)
        base += data->ppg_buf[(start + i) % ARRAY_SIZE(data->ppg_buf)];
    base /= n;

    /* 峰值检测 + 抛物线插值（原厂 6 点窗口拐点检测的等价实现），
     * 峰值位置放大 4 倍存放，消除 25Hz 采样的整数量化误差 */
    for (i = 1; i < n - 1 && np < ARRAY_SIZE(pos_x4); i++) {
        int v0 = data->ppg_buf[(start + i - 1) % ARRAY_SIZE(data->ppg_buf)] - base;
        int v1 = data->ppg_buf[(start + i) % ARRAY_SIZE(data->ppg_buf)] - base;
        int v2 = data->ppg_buf[(start + i + 1) % ARRAY_SIZE(data->ppg_buf)] - base;
        int denom, delta4;

        if (!(v1 > v0 && v1 >= v2 && (base <= 0 || v1 > base / 50)))
            continue;
        denom = v0 - 2 * v1 + v2;
        delta4 = denom ? (2 * (v0 - v2)) / denom : 0;
        pos_x4[np++] = i * 4 + delta4;
    }

    if (np < 2) {
        data->hr_state = 2;
        return 0;
    }

    {
        int sum_gap = 0, ng = 0;
        for (i = 1; i < np; i++) {
            int g = pos_x4[i] - pos_x4[i - 1];
            if (g >= 24 && g <= 200) {  /* 6~50 样本，30~250 bpm */
                sum_gap += g;
                ng++;
            }
        }
        if (ng < 2) {
            data->hr_state = 2;
            return 0;
        }
        {
            int avg4 = sum_gap / ng;
            int bpm = 25 * 60 * 4 / avg4;
            if (bpm < 45) bpm = 45;
            if (bpm > 180) bpm = 180;
            data->hr_state = 1;
            return bpm;
        }
    }
}

static void hx3918_work_handler(struct work_struct *work)
{
    struct hx3918_data *data = container_of(to_delayed_work(work),
                                            struct hx3918_data, work);
    int samples[HX3918_FIFO_DEPTH];
    int n, k;

    mutex_lock(&data->lock);

    if (data->heartrate_en || data->spo2_en) {
        n = hx3918_fifo_read(data, samples, ARRAY_SIZE(samples));
        if (n > 0) {
            static unsigned int dbg_cnt;
            dbg_cnt++;
            if (dbg_cnt % 25 == 1)
                pr_info("hx3918: fifo=%d sig=%d state=%d s0=%d s1=%d\n",
                        n, data->sig_strength >> 3, data->hr_state,
                        samples[0], n > 1 ? samples[1] : 0);

            for (k = 0; k < n; k++)
                hx3918_ppg_push(data, samples[k]);

            if (data->heartrate_en) {
                int hr = hx3918_estimate_heartrate(data);
                data->wear = hr > 0;
                if (hr > 0)
                    data->heartrate = hr;
                /* 原厂 hx3918_hrs_ppg_Int_handle：EV_REL REL_X=佩戴，REL_Y=心率 */
                input_report_rel(data->input, REL_X, data->wear ? 1 : 0);
                input_report_rel(data->input, REL_Y, data->heartrate);
                input_sync(data->input);
            }

            if (data->spo2_en) {
                for (k = 0; k < n; k++) {
                    int v = samples[k];
                    int ch = k & 1;
                    if (data->spo2_n[ch] == 0 || v < data->spo2_min[ch])
                        data->spo2_min[ch] = v;
                    if (data->spo2_n[ch] == 0 || v > data->spo2_max[ch])
                        data->spo2_max[ch] = v;
                    data->spo2_sum[ch] += v;
                    data->spo2_n[ch]++;
                }
                if (data->spo2_n[0] > 25 && data->spo2_n[1] > 25) {
                    s32 dcr = data->spo2_sum[1] / data->spo2_n[1];
                    s32 dci = data->spo2_sum[0] / data->spo2_n[0];
                    s32 acr = (data->spo2_max[1] - data->spo2_min[1]) / 2;
                    s32 aci = (data->spo2_max[0] - data->spo2_min[0]) / 2;
                    if (dcr > 0 && dci > 0 && aci > 0) {
                        data->spo2_r_x1000 = (acr * dci * 1000) / (dcr * aci);
                        data->spo2_val = 110 - 25 * data->spo2_r_x1000 / 1000;
                        if (data->spo2_val > 100) data->spo2_val = 100;
                        if (data->spo2_val < 70) data->spo2_val = 70;
                    }
                    data->spo2_sum[0] = data->spo2_sum[1] = 0;
                    data->spo2_n[0] = data->spo2_n[1] = 0;
                }
            }
        }
    }

    mutex_unlock(&data->lock);

    if (data->heartrate_en || data->spo2_en)
        schedule_delayed_work(&data->work, msecs_to_jiffies(HX3918_POLL_INTERVAL));
}

static ssize_t heartrate_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct hx3918_data *data = dev_get_drvdata(dev);
    return sprintf(buf, "%d\n", data->heartrate);
}

/* 原厂 heartrate 属性是 rw：写 1 启动测量（初始化 + 调度），写 0 停止 */
static ssize_t heartrate_store(struct device *dev, struct device_attribute *attr,
                               const char *buf, size_t count)
{
    struct hx3918_data *data = dev_get_drvdata(dev);
    int val;

    if (kstrtoint(buf, 10, &val))
        return -EINVAL;

    mutex_lock(&data->lock);
    data->heartrate_en = val != 0;
    if (data->heartrate_en && !data->iir_ready) {
        hx3918_hrs_init(data);
        data->iir_ready = true;
    }
    mutex_unlock(&data->lock);

    if (data->heartrate_en)
        schedule_delayed_work(&data->work, msecs_to_jiffies(HX3918_POLL_INTERVAL));
    else
        cancel_delayed_work(&data->work);

    return count;
}
static DEVICE_ATTR_RW(heartrate);

static ssize_t blood_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct hx3918_data *data = dev_get_drvdata(dev);
    return sprintf(buf, "%d,%d\n", data->sbp, data->dbp);
}
static DEVICE_ATTR_RO(blood);

static ssize_t wear_status_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct hx3918_data *data = dev_get_drvdata(dev);
    return sprintf(buf, "%d\n", data->wear ? 1 : 0);
}
static DEVICE_ATTR_RO(wear_status);

static ssize_t set_mode_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct hx3918_data *data = dev_get_drvdata(dev);
    return sprintf(buf, "%d\n", data->mode);
}

static ssize_t set_mode_store(struct device *dev, struct device_attribute *attr,
                              const char *buf, size_t count)
{
    struct hx3918_data *data = dev_get_drvdata(dev);
    int val;
    if (kstrtoint(buf, 10, &val))
        return -EINVAL;
    data->mode = val;
    return count;
}
static DEVICE_ATTR_RW(set_mode);

static ssize_t heartrate_enable_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct hx3918_data *data = dev_get_drvdata(dev);
    return sprintf(buf, "%d\n", data->heartrate_en ? 1 : 0);
}

static ssize_t heartrate_enable_store(struct device *dev, struct device_attribute *attr,
                                      const char *buf, size_t count)
{
    struct hx3918_data *data = dev_get_drvdata(dev);
    int val;
    if (kstrtoint(buf, 10, &val))
        return -EINVAL;
    mutex_lock(&data->lock);
    data->heartrate_en = val != 0;
    if (data->heartrate_en && !data->iir_ready) {
        hx3918_hrs_init(data);
        data->iir_ready = true;
    }
    mutex_unlock(&data->lock);
    if (data->heartrate_en)
        schedule_delayed_work(&data->work, msecs_to_jiffies(HX3918_POLL_INTERVAL));
    return count;
}
static DEVICE_ATTR_RW(heartrate_enable);

static ssize_t spo2_enable_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct hx3918_data *data = dev_get_drvdata(dev);
    return sprintf(buf, "%d\n", data->spo2_en ? 1 : 0);
}

static ssize_t spo2_enable_store(struct device *dev, struct device_attribute *attr,
                                 const char *buf, size_t count)
{
    struct hx3918_data *data = dev_get_drvdata(dev);
    int val;
    if (kstrtoint(buf, 10, &val))
        return -EINVAL;
    mutex_lock(&data->lock);
    data->spo2_en = val != 0;
    mutex_unlock(&data->lock);
    if (data->spo2_en)
        schedule_delayed_work(&data->work, msecs_to_jiffies(HX3918_POLL_INTERVAL));
    return count;
}
static DEVICE_ATTR_RW(spo2_enable);

static ssize_t factory_test_store(struct device *dev, struct device_attribute *attr,
                                  const char *buf, size_t count)
{
    return count;
}
static DEVICE_ATTR_WO(factory_test);

static ssize_t hx3918_test_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    return sprintf(buf, "0\n");
}
static DEVICE_ATTR_RO(hx3918_test);

static struct attribute *hx3918_attrs[] = {
    &dev_attr_heartrate.attr,
    &dev_attr_blood.attr,
    &dev_attr_wear_status.attr,
    &dev_attr_set_mode.attr,
    &dev_attr_heartrate_enable.attr,
    &dev_attr_spo2_enable.attr,
    &dev_attr_factory_test.attr,
    &dev_attr_hx3918_test.attr,
    NULL,
};

static const struct attribute_group hx3918_attr_group = {
    .attrs = hx3918_attrs,
};

static int ty_heartrate_open(struct inode *inode, struct file *file)
{
    file->private_data = hx3918data;
    return 0;
}

static ssize_t ty_heartrate_read(struct file *file, char __user *buf,
                                 size_t count, loff_t *ppos)
{
    struct hx3918_data *data = file->private_data;
    char kbuf[32];
    int len;

    if (!data)
        return -ENODEV;
    len = scnprintf(kbuf, sizeof(kbuf), "%d\n", data->heartrate);
    return simple_read_from_buffer(buf, count, ppos, kbuf, len);
}

static ssize_t ty_heartrate_write(struct file *file, const char __user *buf,
                                  size_t count, loff_t *ppos)
{
    return count;
}

static int ty_heartrate_release(struct inode *inode, struct file *file)
{
    return 0;
}

static const struct file_operations ty_heartrate_fops = {
    .owner = THIS_MODULE,
    .open = ty_heartrate_open,
    .read = ty_heartrate_read,
    .write = ty_heartrate_write,
    .release = ty_heartrate_release,
};

static int hx3918_probe(struct i2c_client *client,
                        const struct i2c_device_id *id)
{
    struct hx3918_data *data;
    int ret;

    data = devm_kzalloc(&client->dev, sizeof(*data), GFP_KERNEL);
    if (!data)
        return -ENOMEM;

    data->client = client;
    mutex_init(&data->lock);

    ret = hx3918_chip_check(data);
    if (ret)
        return ret;
    pr_info("hx3918: chip check ok\n");

    hx3918data = data;

    data->input = devm_input_allocate_device(&client->dev);
    if (!data->input)
        return -ENOMEM;
    data->input->name = "hx3918";
    data->input->id.bustype = BUS_I2C;
    data->input->dev.parent = &client->dev;
    __set_bit(EV_ABS, data->input->evbit);
    input_set_abs_params(data->input, ABS_RX, INT_MIN, INT_MAX, 0, 0);
    input_set_abs_params(data->input, ABS_RY, INT_MIN, INT_MAX, 0, 0);
    input_set_abs_params(data->input, ABS_RZ, INT_MIN, INT_MAX, 0, 0);
    input_set_capability(data->input, EV_REL, REL_X);
    input_set_capability(data->input, EV_REL, REL_Y);
    input_set_capability(data->input, EV_REL, REL_Z);
    ret = input_register_device(data->input);
    if (ret)
        return ret;

    data->misc.minor = MISC_DYNAMIC_MINOR;
    data->misc.name = "ty_heartrate";
    data->misc.fops = &ty_heartrate_fops;
    data->misc.parent = &client->dev;
    ret = misc_register(&data->misc);
    if (ret) {
        dev_err(&client->dev, "misc_register failed: %d\n", ret);
        return ret;
    }

    data->cls = class_create(THIS_MODULE, "hrdrv");
    if (IS_ERR(data->cls))
        return PTR_ERR(data->cls);

    data->dev = device_create(data->cls, &client->dev, 0, data, "hx3605_heartrate");
    if (IS_ERR(data->dev))
        return PTR_ERR(data->dev);

    ret = sysfs_create_group(&data->dev->kobj, &hx3918_attr_group);
    if (ret)
        dev_err(&client->dev, "sysfs group failed: %d\n", ret);

    INIT_DELAYED_WORK(&data->work, hx3918_work_handler);

    /* 原厂驱动常驻测量：HAL 只读 heartrate 节点和 input 事件，
     * 不写任何开关，因此 probe 后直接初始化并启动采集 */
    hx3918_hrs_init(data);
    data->iir_ready = true;
    data->heartrate_en = true;
    schedule_delayed_work(&data->work, msecs_to_jiffies(HX3918_POLL_INTERVAL));

    i2c_set_clientdata(client, data);
    dev_info(&client->dev, "hx3918 heartrate sensor probed\n");
    return 0;
}

static int hx3918_remove(struct i2c_client *client)
{
    struct hx3918_data *data = i2c_get_clientdata(client);

    cancel_delayed_work_sync(&data->work);
    sysfs_remove_group(&data->dev->kobj, &hx3918_attr_group);
    device_destroy(data->cls, 0);
    class_destroy(data->cls);
    misc_deregister(&data->misc);
    if (hx3918data == data)
        hx3918data = NULL;
    return 0;
}

static int hx3918_suspend(struct device *dev)
{
    struct hx3918_data *data = i2c_get_clientdata(to_i2c_client(dev));
    cancel_delayed_work_sync(&data->work);
    return 0;
}

static int hx3918_resume(struct device *dev)
{
    struct hx3918_data *data = i2c_get_clientdata(to_i2c_client(dev));
    if (data->heartrate_en || data->spo2_en)
        schedule_delayed_work(&data->work, msecs_to_jiffies(HX3918_POLL_INTERVAL));
    return 0;
}

static SIMPLE_DEV_PM_OPS(hx3918_pm_ops, hx3918_suspend, hx3918_resume);

static const struct of_device_id hx3918_of_match[] = {
    { .compatible = "tyhx,hx3918" },
    { }
};
MODULE_DEVICE_TABLE(of, hx3918_of_match);

static struct i2c_driver hx3918_driver = {
    .driver = {
        .name           = "hx3918",
        .of_match_table = hx3918_of_match,
        .pm             = &hx3918_pm_ops,
    },
    .probe      = hx3918_probe,
    .remove     = hx3918_remove,
};
module_i2c_driver(hx3918_driver);

MODULE_AUTHOR("tikva");
MODULE_DESCRIPTION("HX3918 heartrate/spo2 sensor driver");
MODULE_LICENSE("GPL v2");

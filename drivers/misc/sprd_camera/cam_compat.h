/* 5.10 内核兼容层：timeval/timespec 与 ktime_get_ts（驱动来自 4.14） */
#ifndef _CAM_COMPAT_H
#define _CAM_COMPAT_H
#include <linux/types.h>
#include <linux/time64.h>
#include <linux/ktime.h>
#include <linux/timekeeping.h>
#include <linux/printk.h>
#include <linux/seq_file.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/kernel.h>

#ifndef _STRUCT_TIMESPEC
#define _STRUCT_TIMESPEC
struct timespec {
	long tv_sec;
	long tv_nsec;
};
#endif
struct timeval {
	long tv_sec;
	long tv_usec;
};

static inline void ktime_get_ts(struct timespec *ts)
{
	struct timespec64 t64;

	ktime_get_ts64(&t64);
	ts->tv_sec = t64.tv_sec;
	ts->tv_nsec = t64.tv_nsec;
}

static inline struct timespec timespec_sub(const struct timespec a,
					   const struct timespec b)
{
	struct timespec r;

	r.tv_sec = a.tv_sec - b.tv_sec;
	r.tv_nsec = a.tv_nsec - b.tv_nsec;
	if (r.tv_nsec < 0) {
		r.tv_nsec += NSEC_PER_SEC;
		r.tv_sec--;
	}
	return r;
}

static inline struct timeval ktime_to_timeval(const ktime_t kt)
{
	struct timespec64 ts = ktime_to_timespec64(kt);
	struct timeval tv;

	tv.tv_sec = ts.tv_sec;
	tv.tv_usec = ts.tv_nsec / NSEC_PER_USEC;
	return tv;
}

static inline void do_gettimeofday(struct timeval *tv)
{
	struct timespec64 ts;

	ktime_get_real_ts64(&ts);
	tv->tv_sec = ts.tv_sec;
	tv->tv_usec = ts.tv_nsec / NSEC_PER_USEC;
}
#endif

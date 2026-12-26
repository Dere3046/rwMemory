// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#ifndef RWMEM_STEALTH_H
#define RWMEM_STEALTH_H

#include <linux/errno.h>

#include "rwmem_proto.h"

typedef void (*rwmem_stealth_notify_fn)(const struct rwmem_stealth_event *ev);

#ifdef CONFIG_RWMEM_STEALTH
int rwmem_stealth_init(void);
void rwmem_stealth_exit(void);
int rwmem_uxn_arm(struct rwmem_uxn_arg __user *arg);
int rwmem_uxn_disarm(int id);
int rwmem_hwbp_arm(struct rwmem_hwbp_arg __user *arg);
int rwmem_hwbp_disarm(int id);
int rwmem_stealth_stat(struct rwmem_stealth_stat __user *arg);
int rwmem_stealth_poll(struct rwmem_stealth_poll_arg __user *arg);
void rwmem_stealth_set_notify(rwmem_stealth_notify_fn fn);
#else
static inline int rwmem_stealth_init(void) { return 0; }
static inline void rwmem_stealth_exit(void) { }
static inline int rwmem_uxn_arm(struct rwmem_uxn_arg __user *arg)
{
	(void)arg;
	return -EOPNOTSUPP;
}
static inline int rwmem_uxn_disarm(int id)
{
	(void)id;
	return -EOPNOTSUPP;
}
static inline int rwmem_hwbp_arm(struct rwmem_hwbp_arg __user *arg)
{
	(void)arg;
	return -EOPNOTSUPP;
}
static inline int rwmem_hwbp_disarm(int id)
{
	(void)id;
	return -EOPNOTSUPP;
}
static inline int rwmem_stealth_stat(struct rwmem_stealth_stat __user *arg)
{
	(void)arg;
	return -EOPNOTSUPP;
}
static inline int rwmem_stealth_poll(struct rwmem_stealth_poll_arg __user *arg)
{
	(void)arg;
	return -EOPNOTSUPP;
}
static inline void rwmem_stealth_set_notify(rwmem_stealth_notify_fn fn)
{
	(void)fn;
}
#endif

#endif

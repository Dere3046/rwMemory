// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#ifndef RWMEM_HIDE_H
#define RWMEM_HIDE_H

#include <linux/errno.h>

#include "rwmem_proto.h"

#ifdef CONFIG_RWMEM_HIDEDIR
int rwmem_hide_init(void);
void rwmem_hide_exit(void);
int rwmem_hide_dir(const struct rwmem_hide_dir_arg __user *arg);
int rwmem_hide_proc(const struct rwmem_hide_proc_arg __user *arg);
#else
static inline int rwmem_hide_init(void) { return 0; }
static inline void rwmem_hide_exit(void) { }
static inline int rwmem_hide_dir(const struct rwmem_hide_dir_arg __user *arg)
{
	(void)arg;
	return -EOPNOTSUPP;
}
static inline int rwmem_hide_proc(const struct rwmem_hide_proc_arg __user *arg)
{
	(void)arg;
	return -EOPNOTSUPP;
}
#endif

#endif

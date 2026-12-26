// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#include <linux/errno.h>
#include <linux/printk.h>
#include <linux/uaccess.h>

#include "hidedir.h"
#include "hide.h"
#include "hk.h"
#include "rwmem.h"

static bool g_hide_ready;
static bool g_hide_owns_hk;

static unsigned long hide_hk_resolve(const char *name)
{
	return rwmem_name_to_addr(name);
}

int rwmem_hide_init(void)
{
	struct hk_env env = HK_ENV_INIT;
	int ret;

	env.resolve = hide_hk_resolve;
	ret = hk_env_init(&env);
	if (ret == 0) {
		g_hide_owns_hk = true;
	} else if (ret != -EALREADY) {
		pr_warn("[rwmem] hide hk_env_init failed: %d\n", ret);
		return 0;
	}

	ret = hidedir_init();
	if (ret) {
		pr_warn("[rwmem] hidedir_init failed: %d\n", ret);
		goto fail_hk;
	}
	ret = hidedir_start();
	if (ret) {
		pr_warn("[rwmem] hidedir_start failed: %d\n", ret);
		hidedir_exit();
		goto fail_hk;
	}
	g_hide_ready = true;
	return 0;

fail_hk:
	if (g_hide_owns_hk) {
		hk_env_exit();
		hk_env_wait_exit();
		g_hide_owns_hk = false;
	}
	return 0;
}

void rwmem_hide_exit(void)
{
	if (!g_hide_ready) {
		return;
	}
	hidedir_stop();
	hidedir_exit();
	g_hide_ready = false;
	if (g_hide_owns_hk) {
		hk_env_exit();
		hk_env_wait_exit();
		g_hide_owns_hk = false;
	}
}

int rwmem_hide_dir(const struct rwmem_hide_dir_arg __user *arg)
{
	struct rwmem_hide_dir_arg karg;

	if (!g_hide_ready) {
		return -ENODATA;
	}
	if (!arg) {
		return -EINVAL;
	}
	if (copy_from_user(&karg, arg, sizeof(karg))) {
		return -EFAULT;
	}
	karg.name[sizeof(karg.name) - 1] = '\0';
	if (!karg.name[0]) {
		return -EINVAL;
	}
	if (karg.hide) {
		return hidedir_add(karg.name);
	}
	return hidedir_remove(karg.name);
}

int rwmem_hide_proc(const struct rwmem_hide_proc_arg __user *arg)
{
	struct rwmem_hide_proc_arg karg;

	if (!g_hide_ready) {
		return -ENODATA;
	}
	if (!arg) {
		return -EINVAL;
	}
	if (copy_from_user(&karg, arg, sizeof(karg))) {
		return -EFAULT;
	}
	if (karg.pid <= 0) {
		return -EINVAL;
	}
	if (karg.hide) {
		return hidedir_add_pid(karg.pid);
	}
	return hidedir_remove_pid(karg.pid);
}

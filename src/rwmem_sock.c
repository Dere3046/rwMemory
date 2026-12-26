// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#include <linux/cred.h>
#include <linux/errno.h>
#include <linux/printk.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "sc_sock.h"
#include "rwmem_proto.h"
#include "rwmem.h"
#include "rwmem_sock.h"
#include "stealth.h"

#define RWMEM_SC_CMD_HELLO 0x1000
#define RWMEM_SC_MAGIC     0x53434831

_Static_assert(sizeof(struct rwmem_sock_req) == 112,
	       "rwmem_sock_req size mismatch");

static char g_key[RWMEM_KEY_MAX];

static int rwmem_sock_ioctl(struct socket *sock, unsigned int cmd,
			    unsigned long arg)
{
	struct rwmem_sock_req req;
	struct rwmem_sock_req __user *uarg;

	(void)sock;
	if (cmd != RWMEM_SOCK_IOC_CALL) {
		return -ENOTTY;
	}
	if (!uid_eq(current_euid(), GLOBAL_ROOT_UID)) {
		return -EPERM;
	}
	if (!arg) {
		return -EINVAL;
	}

	uarg = (struct rwmem_sock_req __user *)arg;
	if (copy_from_user(&req, uarg, sizeof(req))) {
		return -EFAULT;
	}
	req.key[sizeof(req.key) - 1] = '\0';
	if (strncmp(req.key, g_key, sizeof(g_key))) {
		return -EPERM;
	}

	if (req.cmd == RWMEM_SC_CMD_HELLO) {
		req.ret = RWMEM_SC_MAGIC;
	} else {
		req.ret = rwmem_dispatch(req.cmd, req.a0, req.a1, req.a2,
					 req.a3);
	}

	if (copy_to_user(uarg, &req, sizeof(req))) {
		return -EFAULT;
	}
	return 0;
}

static const struct sc_sock_consumer_ops rwmem_sock_ops = {
	.ioctl = rwmem_sock_ioctl,
};

static void rwmem_sock_stealth_notify(const struct rwmem_stealth_event *ev)
{
	if (ev) {
		sc_sock_send_event(ev, sizeof(*ev));
	}
}

int rwmem_sock_init(const char *key)
{
	int ret;

	if (!key || !key[0]) {
		return -EINVAL;
	}
	strscpy(g_key, key, sizeof(g_key));

	ret = sc_sock_init(&rwmem_sock_ops);
	if (ret) {
		return ret;
	}
	rwmem_stealth_set_notify(rwmem_sock_stealth_notify);
	pr_info("[rwmem] sock family=%d key=%s\n", sc_sock_family(), g_key);
	return 0;
}

void rwmem_sock_exit(void)
{
	rwmem_stealth_set_notify(NULL);
	sc_sock_exit();
}

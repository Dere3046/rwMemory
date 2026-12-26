// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#include <linux/bits.h>
#include <linux/cred.h>
#include <linux/mm.h>
#include <linux/pid.h>
#include <linux/rcupdate.h>
#include <linux/sched.h>
#include <linux/sched/mm.h>
#include <linux/sched/signal.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <asm/memory.h>

#include "btf.h"
#include "type_info.h"
#include "rwmem.h"
#include "rwmem_int.h"

#define RWMEM_STRUCT BIT(BTF_KIND_STRUCT)
#define RWMEM_PID_SCAN_MAX 4096
#define RWMEM_COMM_LEN 16

static int rwmem_off(const char *type, const char *member, long *out)
{
	u32 id;
	u32 bit_off;
	u32 bit_sz;

	if (!ti_base())
		return -ENODATA;
	if (ti_type_by_name(ti_base(), type, RWMEM_STRUCT, &id))
		return -ENOENT;
	if (ti_member_off(ti_base(), id, member, &bit_off, &bit_sz))
		return -ENOENT;
	*out = bit_off / 8;
	return 0;
}

/*
 * one pid snapshot, then every lookup takes its own reference. the task
 * list walk is under rcu and the cmdline read is not, because get_cmdline
 * can sleep
 */
static pid_t *rwmem_pid_snapshot(size_t *count)
{
	struct task_struct *init_task_ptr;
	struct task_struct *task;
	pid_t *list;
	size_t cnt = 0;

	init_task_ptr = (struct task_struct *)rw_resolve("init_task");
	if (!init_task_ptr)
		return NULL;
	list = kmalloc_array(RWMEM_PID_SCAN_MAX, sizeof(pid_t), GFP_KERNEL);
	if (!list)
		return NULL;
	rcu_read_lock();
	list_for_each_entry_rcu(task, &init_task_ptr->tasks, tasks) {
		if (cnt >= RWMEM_PID_SCAN_MAX)
			break;
		list[cnt++] = task->pid;
	}
	rcu_read_unlock();
	*count = cnt;
	return list;
}

typedef int (*rwmem_cmdline_fn)(struct task_struct *task, char *buffer,
				int buflen);

static int __nocfi noinline rwmem_task_cmdline(struct task_struct *task,
					       char *buf, int len)
{
	static rwmem_cmdline_fn fn;

	if (!fn) {
		fn = (rwmem_cmdline_fn)rw_resolve("get_cmdline");
		if (!fn)
			return -ENODATA;
	}
	return fn(task, buf, len);
}

static int rwmem_task_comm(struct task_struct *task, char *buf, size_t len)
{
	long off;

	if (len > RWMEM_COMM_LEN)
		len = RWMEM_COMM_LEN;
	if (rwmem_off("task_struct", "comm", &off)) {
		memcpy(buf, task->comm, len);
		return 0;
	}
	if (rw_safe_read(buf, (char *)task + off, len))
		return -EFAULT;
	return 0;
}

static bool rwmem_name_match(const char *cmdline, const char *name)
{
	char buf[256];
	char *prog;
	char *space;
	char *slash;
	size_t len;

	len = strnlen(cmdline, sizeof(buf) - 1);
	memcpy(buf, cmdline, len);
	buf[len] = 0;
	prog = buf;
	space = strchr(prog, ' ');
	if (space)
		*space = 0;
	slash = strrchr(prog, '/');
	if (slash)
		prog = slash + 1;
	return !strcmp(prog, name);
}

static bool rwmem_comm_match(struct task_struct *task, const char *name)
{
	char comm[RWMEM_COMM_LEN];
	size_t len;

	if (rwmem_task_comm(task, comm, sizeof(comm)))
		return false;
	len = strlen(comm);
	return len == strlen(name) && !strncmp(comm, name, len);
}

int rwmem_find_pid(const struct rwmem_find_pid_arg __user *arg)
{
	struct rwmem_find_pid_arg karg;
	pid_t *list;
	size_t count = 0;
	size_t i;
	bool found = false;
	int ret;

	if (!arg)
		return -EINVAL;
	if (copy_from_user(&karg, arg, sizeof(karg)))
		return -EFAULT;
	karg.name[sizeof(karg.name) - 1] = 0;
	if (!karg.name[0])
		return -EINVAL;

	list = rwmem_pid_snapshot(&count);
	if (!list)
		return -ENODATA;

	for (i = 0; i < count; i++) {
		struct task_struct *task;
		struct pid *pid;
		char cmdline[256];
		int n;

		if (list[i] <= karg.start)
			continue;
		pid = find_get_pid(list[i]);
		if (!pid)
			continue;
		task = get_pid_task(pid, PIDTYPE_PID);
		if (!task) {
			put_pid(pid);
			continue;
		}
		n = rwmem_task_cmdline(task, cmdline, sizeof(cmdline) - 1);
		if (n >= 0) {
			if (n > (int)sizeof(cmdline) - 1)
				n = sizeof(cmdline) - 1;
			cmdline[n] = 0;
			found = rwmem_name_match(cmdline, karg.name);
		}
		if (!found)
			found = rwmem_comm_match(task, karg.name);
		put_task_struct(task);
		put_pid(pid);
		if (found) {
			karg.pid = list[i];
			break;
		}
	}
	kfree(list);
	if (!found)
		return -ENOENT;
	if (copy_to_user((void __user *)arg, &karg, sizeof(karg)))
		return -EFAULT;
	return 0;
}

static struct {
	long size;
	long flags;
	long refcount;
	long mapcount;
	long compound;
	bool ready;
} g_page_layout = {
	.size = -1,
	.flags = -1,
	.refcount = -1,
	.mapcount = -1,
	.compound = -1,
};

/*
 * no BTF (the 5.10 GKI image ships none) leaves the page layout to the
 * build headers, which are the target's own. pfn_to_page is the arm64
 * macro over VMEMMAP_START and the exported memstart_addr.
 */
static void rwmem_page_fill_compile(struct rwmem_page *info,
				    unsigned long pfn)
{
	struct page *page = pfn_to_page(pfn);

	info->page = (unsigned long)page;
	memcpy(&info->flags, &page->flags, sizeof(info->flags));
	info->refcount = atomic_read(&page->_refcount);
	info->mapcount = atomic_read(&page->_mapcount);
	info->page_type = (unsigned int)info->mapcount;
	info->compound_head = (unsigned long)page->compound_head;
}

static int rwmem_page_layout(void)
{
	u32 id;

	if (g_page_layout.ready)
		return 0;
	if (!ti_base())
		return -ENODATA;
	if (ti_type_by_name(ti_base(), "page", RWMEM_STRUCT, &id))
		return -ENOENT;
	g_page_layout.size = ti_type_size(ti_base(), id);
	if (g_page_layout.size <= 0)
		return -ENOENT;
	if (rwmem_off("page", "flags", &g_page_layout.flags) ||
	    rwmem_off("page", "_refcount", &g_page_layout.refcount) ||
	    rwmem_off("page", "_mapcount", &g_page_layout.mapcount))
		return -EOPNOTSUPP;
	rwmem_off("page", "compound_head", &g_page_layout.compound);
	g_page_layout.ready = true;
	return 0;
}

/*
 * arm64 spells vmemmap as a macro over VMEMMAP_START and memstart_addr, it
 * is not a symbol. the page stride is the BTF one, not the build header's
 */
static char *rwmem_page_base(unsigned long pfn)
{
	unsigned long start = (unsigned long)memstart_addr >> PAGE_SHIFT;

	if (pfn < start)
		return NULL;
	return (char *)VMEMMAP_START +
	       (pfn - start) * (unsigned long)g_page_layout.size;
}

int rwmem_page_info(const struct rwmem_page_arg __user *arg)
{
	struct rwmem_page_arg karg;
	struct rwmem_page info = { };
	struct task_struct *task;
	struct mm_struct *mm;
	struct pid *pid;
	char *page;
	size_t pa;
	bool compile;
	int ret;

	if (!arg)
		return -EINVAL;
	if (copy_from_user(&karg, arg, sizeof(karg)))
		return -EFAULT;

	ret = rwmem_page_layout();
	compile = ret != 0;
	pid = rwmem_handle_get(karg.handle);
	if (!pid)
		return -EBADF;
	task = pid_task(pid, PIDTYPE_PID);
	if (!task) {
		ret = -ESRCH;
		goto out_pid;
	}
	mm = get_task_mm(task);
	if (!mm) {
		ret = -ESRCH;
		goto out_pid;
	}

	mmap_read_lock(mm);
	pa = rwmem_phy_addr(mm, karg.vaddr, NULL, NULL);
	if (!pa) {
		mmap_read_unlock(mm);
		ret = -EFAULT;
		goto out_mm;
	}
	info.pa = pa;
	info.pfn = pa >> PAGE_SHIFT;
	if (compile) {
		rwmem_page_fill_compile(&info, info.pfn);
	} else {
		page = rwmem_page_base(info.pfn);
		if (!page) {
			mmap_read_unlock(mm);
			ret = -EFAULT;
			goto out_mm;
		}
		info.page = (unsigned long)page;
		if (rw_safe_read(&info.flags, page + g_page_layout.flags,
				 sizeof(info.flags)) ||
		    rw_safe_read(&info.refcount,
				 page + g_page_layout.refcount,
				 sizeof(info.refcount)) ||
		    rw_safe_read(&info.mapcount,
				 page + g_page_layout.mapcount,
				 sizeof(info.mapcount))) {
			mmap_read_unlock(mm);
			ret = -EFAULT;
			goto out_mm;
		}
		info.page_type = (unsigned int)info.mapcount;
		if (g_page_layout.compound >= 0)
			rw_safe_read(&info.compound_head,
				     page + g_page_layout.compound,
				     sizeof(info.compound_head));
	}
	mmap_read_unlock(mm);

	karg.info = info;
	ret = copy_to_user((void __user *)arg, &karg, sizeof(karg)) ?
		-EFAULT : 0;
out_mm:
	mmput(mm);
out_pid:
	put_pid(pid);
	return ret;
}

int rwmem_proc_info(struct rwmem_proc_info_arg __user *arg)
{
	struct rwmem_proc_info_arg karg;
	struct rwmem_proc_info info;
	struct pid *pid;
	struct task_struct *task;
	struct task_struct *parent;
	struct mm_struct *mm;
	const struct cred *cred;

	if (!arg) {
		return -EINVAL;
	}
	if (copy_from_user(&karg, arg, sizeof(karg))) {
		return -EFAULT;
	}

	pid = rwmem_handle_get(karg.handle);
	if (!pid) {
		return -EBADF;
	}
	task = get_pid_task(pid, PIDTYPE_PID);
	put_pid(pid);
	if (!task) {
		return -ESRCH;
	}

	memset(&info, 0, sizeof(info));
	info.pid = task->pid;
	info.tgid = task->tgid;
	info.prio = task->prio;
	info.alive = pid_alive(task) ? 1 : 0;

	rcu_read_lock();
	parent = rcu_dereference(task->real_parent);
	info.ppid = parent ? parent->tgid : 0;
	cred = __task_cred(task);
	if (cred) {
		info.uid = from_kuid(&init_user_ns, cred->uid);
		info.euid = from_kuid(&init_user_ns, cred->euid);
	}
	rcu_read_unlock();

	mm = get_task_mm(task);
	if (mm) {
		info.has_mm = 1;
		mmput(mm);
	}
	get_task_comm(info.comm, task);
	put_task_struct(task);

	karg.info = info;
	if (copy_to_user(&arg->info, &karg.info, sizeof(karg.info))) {
		return -EFAULT;
	}
	return 0;
}

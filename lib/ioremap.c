// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#include <linux/mm.h>
#include <linux/pid.h>
#include <linux/sched.h>
#include <linux/sched/mm.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <asm/io.h>
#include <asm/pgtable.h>
#include <asm/pgtable-prot.h>

#include "rwmem.h"
#include "rwmem_int.h"

struct rwmem_iomap {
	void *area;
	void __iomem *va;
};

typedef struct vm_struct *(*rwmem_get_vm_area_fn)(unsigned long size,
						   unsigned long flags);
typedef int (*rwmem_ioremap_page_range_fn)(unsigned long addr,
					   unsigned long end,
					   phys_addr_t phys_addr,
					   pgprot_t prot);
typedef void (*rwmem_free_vm_area_fn)(struct vm_struct *area);
typedef void (*rwmem_iounmap_fn)(volatile void __iomem *addr);

static struct vm_struct *__nocfi noinline rwmem_get_vm_area(unsigned long size,
							    unsigned long flags)
{
	static rwmem_get_vm_area_fn fn;

	if (!fn) {
		fn = (rwmem_get_vm_area_fn)rw_resolve("get_vm_area");
		if (!fn)
			return NULL;
	}
	return fn(size, flags);
}

static int __nocfi noinline rwmem_ioremap_page_range(unsigned long addr,
						     unsigned long end,
						     phys_addr_t phys_addr,
						     pgprot_t prot)
{
	static rwmem_ioremap_page_range_fn fn;

	if (!fn) {
		fn = (rwmem_ioremap_page_range_fn)
			rw_resolve("ioremap_page_range");
		if (!fn)
			return -ENODATA;
	}
	return fn(addr, end, phys_addr, prot);
}

static void __nocfi noinline rwmem_free_vm_area(struct vm_struct *area)
{
	static rwmem_free_vm_area_fn fn;

	if (!fn) {
		fn = (rwmem_free_vm_area_fn)rw_resolve("free_vm_area");
		if (!fn)
			return;
	}
	fn(area);
}

static void __nocfi noinline rwmem_do_iounmap(volatile void __iomem *addr)
{
	static rwmem_iounmap_fn fn;

	if (!fn) {
		fn = (rwmem_iounmap_fn)rw_resolve("iounmap");
		if (!fn)
			return;
	}
	fn(addr);
}

/*
 * device memory is copied a byte at a time, a wide access can fault on a
 * register that only takes 8 bit lanes. normal memory uses the plain
 * memcpy, the mapping is an ordinary kernel va.
 */
static bool rwmem_is_device(int type)
{
	return type >= RWMEM_MEM_DEVICE_NGNRNE && type <= RWMEM_MEM_DEVICE_GRE;
}

static void rwmem_io_read(void *dst, const void __iomem *src, size_t len)
{
	u8 *d = dst;
	const u8 __iomem *s = src;
	size_t i;

	for (i = 0; i < len; i++)
		d[i] = readb(s + i);
}

static void rwmem_io_write(void __iomem *dst, const void *src, size_t len)
{
	const u8 *s = src;
	u8 __iomem *d = dst;
	size_t i;

	for (i = 0; i < len; i++)
		writeb(s[i], d + i);
}

static int rwmem_prot(int type, pgprot_t *prot)
{
	switch (type) {
	case RWMEM_MEM_NORMAL:
		*prot = __pgprot(PROT_NORMAL);
		return 0;
	case RWMEM_MEM_NORMAL_TAGGED:
#ifdef PROT_NORMAL_TAGGED
		*prot = __pgprot(PROT_NORMAL_TAGGED);
		return 0;
#else
		return -EOPNOTSUPP;
#endif
	case RWMEM_MEM_NORMAL_NC:
		*prot = __pgprot(PROT_NORMAL_NC);
		return 0;
	case RWMEM_MEM_NORMAL_WT:
#ifdef PROT_NORMAL_WT
		*prot = __pgprot(PROT_NORMAL_WT);
		return 0;
#else
		return -EOPNOTSUPP;
#endif
	case RWMEM_MEM_DEVICE_NGNRNE:
		*prot = __pgprot(PROT_DEVICE_nGnRnE);
		return 0;
	case RWMEM_MEM_DEVICE_NGNRE:
		*prot = __pgprot(PROT_DEVICE_nGnRE);
		return 0;
	case RWMEM_MEM_DEVICE_GRE:
#ifdef PROT_DEVICE_GRE
		*prot = __pgprot(PROT_DEVICE_GRE);
		return 0;
#else
		return -EOPNOTSUPP;
#endif
	case RWMEM_MEM_NORMAL_INC_OWB:
#ifdef PROT_NORMAL_iNC_oWB
		*prot = __pgprot(PROT_NORMAL_iNC_oWB);
		return 0;
#else
		return -EOPNOTSUPP;
#endif
	default:
		return -EINVAL;
	}
}

static int rwmem_iomap(phys_addr_t pa, size_t len, int type,
		       struct rwmem_iomap *map)
{
	unsigned long offset;
	unsigned long start;
	unsigned long map_len;
	struct vm_struct *area;
	pgprot_t prot;
	int ret;

	if (!pa || !len || len > RWMEM_IOMAP_MAX)
		return -EINVAL;
	ret = rwmem_prot(type, &prot);
	if (ret)
		return ret;

	offset = pa & ~PAGE_MASK;
	start = pa & PAGE_MASK;
	map_len = PAGE_ALIGN(len + offset);
	area = rwmem_get_vm_area(map_len, VM_IOREMAP);
	if (!area)
		return -ENOMEM;
	ret = rwmem_ioremap_page_range((unsigned long)area->addr,
				       (unsigned long)area->addr + map_len,
				       start, prot);
	if (ret) {
		rwmem_free_vm_area(area);
		return ret;
	}
	map->area = area->addr;
	map->va = (void __iomem *)area->addr + offset;
	return 0;
}

static void rwmem_iounmap(struct rwmem_iomap *map)
{
	rwmem_do_iounmap(map->area);
	map->area = NULL;
	map->va = NULL;
}

static int rwmem_iomap_pa(struct rwmem_iomap_arg *karg)
{
	struct task_struct *task;
	struct mm_struct *mm;
	struct pid *pid;
	size_t pa = 0;

	if (karg->pa)
		return 0;
	if (karg->handle <= 0)
		return -EINVAL;
	pid = rwmem_handle_get(karg->handle);
	if (!pid)
		return -EBADF;
	task = pid_task(pid, PIDTYPE_PID);
	if (task) {
		mm = get_task_mm(task);
		if (mm) {
			mmap_read_lock(mm);
			pa = rwmem_phy_addr(mm, karg->vaddr, NULL, NULL);
			mmap_read_unlock(mm);
			mmput(mm);
		}
	}
	put_pid(pid);
	if (!pa)
		return -EFAULT;
	karg->pa = pa;
	return 0;
}

static int rwmem_iomap_read(const struct rwmem_iomap_arg __user *arg)
{
	struct rwmem_iomap_arg karg;
	struct rwmem_iomap map;
	void *tmp;
	int ret;

	if (copy_from_user(&karg, arg, sizeof(karg)))
		return -EFAULT;
	if (!karg.buf || !karg.size)
		return -EINVAL;
	ret = rwmem_iomap_pa(&karg);
	if (ret)
		return ret;
	tmp = kmalloc(karg.size, GFP_KERNEL);
	if (!tmp)
		return -ENOMEM;
	ret = rwmem_iomap(karg.pa, karg.size, karg.type, &map);
	if (ret) {
		kfree(tmp);
		return ret;
	}
	if (rwmem_is_device(karg.type))
		rwmem_io_read(tmp, map.va, karg.size);
	else
		memcpy(tmp, (const void *)map.va, karg.size);
	rwmem_iounmap(&map);
	if (copy_to_user((void __user *)karg.buf, tmp, karg.size))
		ret = -EFAULT;
	kfree(tmp);
	if (ret)
		return ret;
	if (copy_to_user((void __user *)arg, &karg, sizeof(karg)))
		return -EFAULT;
	return 0;
}

static int rwmem_iomap_write(const struct rwmem_iomap_arg __user *arg)
{
	struct rwmem_iomap_arg karg;
	struct rwmem_iomap map;
	void *tmp;
	int ret;

	if (copy_from_user(&karg, arg, sizeof(karg)))
		return -EFAULT;
	if (!karg.buf || !karg.size)
		return -EINVAL;
	ret = rwmem_iomap_pa(&karg);
	if (ret)
		return ret;
	tmp = memdup_user((const void __user *)karg.buf, karg.size);
	if (IS_ERR(tmp))
		return PTR_ERR(tmp);
	ret = rwmem_iomap(karg.pa, karg.size, karg.type, &map);
	if (ret) {
		kfree(tmp);
		return ret;
	}
	if (rwmem_is_device(karg.type))
		rwmem_io_write(map.va, tmp, karg.size);
	else
		memcpy((void *)map.va, tmp, karg.size);
	rwmem_iounmap(&map);
	kfree(tmp);
	if (copy_to_user((void __user *)arg, &karg, sizeof(karg)))
		return -EFAULT;
	return 0;
}

int rwmem_ioremap_read(const struct rwmem_iomap_arg __user *arg)
{
	if (!arg)
		return -EINVAL;
	return rwmem_iomap_read(arg);
}

int rwmem_ioremap_write(const struct rwmem_iomap_arg __user *arg)
{
	if (!arg)
		return -EINVAL;
	return rwmem_iomap_write(arg);
}

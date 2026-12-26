// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#include <linux/errno.h>
#include <linux/mm.h>
#include <linux/mutex.h>
#include <linux/pid.h>
#include <linux/sched.h>
#include <linux/sched/mm.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <asm/cacheflush.h>
#include <asm/memory.h>
#include <asm/pgtable.h>

#include "ghost.h"
#include "rwmem.h"
#include "rwmem_int.h"

#define RWMEM_GHOST_SLOTS     16
#define RWMEM_GHOST_SCAN_BASE 0x5000000000UL
#define RWMEM_GHOST_SCAN_END  0x7000000000UL

typedef int (*rwmem_apply_range_fn)(struct mm_struct *mm, unsigned long addr,
				    unsigned long size, pte_fn_t fn,
				    void *data);

struct ghost_slot {
	bool active;
	bool mapped;
	struct mm_struct *mm;
	void *kaddr;
	unsigned long va;
	size_t size;
};

static DEFINE_MUTEX(g_ghost_lock);
static struct ghost_slot g_ghost_slots[RWMEM_GHOST_SLOTS];
static rwmem_apply_range_fn g_apply_range;
static rwmem_apply_range_fn g_apply_exist;

static __nocfi int ghost_apply_range(struct mm_struct *mm, unsigned long addr,
				     unsigned long size, pte_fn_t fn,
				     void *data)
{
	if (!g_apply_range) {
		g_apply_range = (rwmem_apply_range_fn)
			rw_resolve("apply_to_page_range");
		if (!g_apply_range) {
			return -ENODATA;
		}
	}
	return g_apply_range(mm, addr, size, fn, data);
}

static __nocfi int ghost_apply_exist(struct mm_struct *mm, unsigned long addr,
				     unsigned long size, pte_fn_t fn,
				     void *data)
{
	if (!g_apply_exist) {
		g_apply_exist = (rwmem_apply_range_fn)
			rw_resolve("apply_to_existing_page_range");
		if (!g_apply_exist) {
			return -ENODATA;
		}
	}
	return g_apply_exist(mm, addr, size, fn, data);
}

static void ghost_flush_tlb(void)
{
	asm volatile(
		"dsb ishst\n"
		"tlbi vmalle1is\n"
		"dsb ish\n"
		"isb\n"
		: : : "memory"
	);
}

static void ghost_flush_icache(void)
{
	asm volatile(
		"dsb ish\n"
		"ic ialluis\n"
		"dsb ish\n"
		"isb\n"
		: : : "memory"
	);
}

static int ghost_inject_pte_cb(pte_t *ptep, unsigned long addr, void *data)
{
	struct ghost_slot *gs = data;
	unsigned long off;
	unsigned long kva;
	unsigned long pfn;
	u64 val;

	off = addr - gs->va;
	kva = (unsigned long)gs->kaddr + off;
	pfn = vmalloc_to_pfn((void *)kva);
	if (!pfn) {
		return -EFAULT;
	}
	val = ((u64)pfn << PAGE_SHIFT) |
	      PTE_VALID |
	      PTE_TYPE_PAGE |
	      PTE_ATTRINDX(MT_NORMAL) |
	      PTE_USER |
	      PTE_RDONLY |
	      PTE_SHARED |
	      PTE_AF |
	      PTE_NG;
	set_pte(ptep, __pte(val));
	return 0;
}

static int ghost_clear_pte_cb(pte_t *ptep, unsigned long addr, void *data)
{
	(void)addr;
	(void)data;
	set_pte(ptep, __pte(0));
	return 0;
}

static bool ghost_va_conflicts(struct mm_struct *mm, unsigned long addr,
			       size_t size)
{
	int i;

	for (i = 0; i < RWMEM_GHOST_SLOTS; i++) {
		if (!g_ghost_slots[i].active || g_ghost_slots[i].mm != mm) {
			continue;
		}
		if (addr < g_ghost_slots[i].va + g_ghost_slots[i].size &&
		    g_ghost_slots[i].va < addr + size) {
			return true;
		}
	}
	return false;
}

static unsigned long ghost_find_va(struct mm_struct *mm, size_t size)
{
	unsigned long addr;
	struct vm_area_struct *vma;

	for (addr = RWMEM_GHOST_SCAN_BASE;
	     addr + size <= RWMEM_GHOST_SCAN_END;
	     addr += 0x100000UL) {
		if (ghost_va_conflicts(mm, addr, size)) {
			continue;
		}
		vma = find_vma(mm, addr);
		if (!vma || vma->vm_start >= addr + size) {
			return addr;
		}
	}
	return 0;
}

static void ghost_release_slot(struct ghost_slot *gs)
{
	if (!gs->active) {
		return;
	}
	if (gs->mm) {
		if (gs->mapped) {
			mmap_read_lock(gs->mm);
			ghost_apply_exist(gs->mm, gs->va, gs->size,
					  ghost_clear_pte_cb, NULL);
			ghost_flush_tlb();
			mmap_read_unlock(gs->mm);
			gs->mapped = false;
		}
		mmput(gs->mm);
		gs->mm = NULL;
	}
	if (gs->kaddr) {
		vfree(gs->kaddr);
		gs->kaddr = NULL;
	}
	gs->va = 0;
	gs->size = 0;
	gs->active = false;
}

int rwmem_ghost_alloc(struct rwmem_ghost_arg __user *arg)
{
	struct rwmem_ghost_arg karg;
	struct pid *pid;
	struct task_struct *tsk;
	struct mm_struct *mm;
	struct ghost_slot *gs;
	unsigned long va;
	size_t size;
	int id;
	int i;

	if (!arg) {
		return -EINVAL;
	}
	if (copy_from_user(&karg, arg, sizeof(karg))) {
		return -EFAULT;
	}
	size = PAGE_ALIGN(karg.size);
	if (!size || size > RWMEM_GHOST_MAX) {
		return -EINVAL;
	}

	pid = rwmem_handle_get(karg.handle);
	if (!pid) {
		return -EBADF;
	}
	tsk = get_pid_task(pid, PIDTYPE_PID);
	put_pid(pid);
	if (!tsk) {
		return -ESRCH;
	}
	mm = get_task_mm(tsk);
	put_task_struct(tsk);
	if (!mm) {
		return -ESRCH;
	}

	mutex_lock(&g_ghost_lock);
	id = -1;
	for (i = 0; i < RWMEM_GHOST_SLOTS; i++) {
		if (!g_ghost_slots[i].active) {
			id = i;
			break;
		}
	}
	if (id < 0) {
		mutex_unlock(&g_ghost_lock);
		mmput(mm);
		return -ENOSPC;
	}

	mmap_read_lock(mm);
	va = ghost_find_va(mm, size);
	mmap_read_unlock(mm);
	if (!va) {
		mutex_unlock(&g_ghost_lock);
		mmput(mm);
		return -ENOMEM;
	}

	gs = &g_ghost_slots[id];
	gs->kaddr = vzalloc(size);
	if (!gs->kaddr) {
		mutex_unlock(&g_ghost_lock);
		mmput(mm);
		return -ENOMEM;
	}
	gs->mm = mm;
	gs->va = va;
	gs->size = size;
	gs->mapped = false;
	gs->active = true;
	mutex_unlock(&g_ghost_lock);

	karg.id = id;
	karg.va = va;
	if (copy_to_user(arg, &karg, sizeof(karg))) {
		rwmem_ghost_free(id);
		return -EFAULT;
	}
	return 0;
}

int rwmem_ghost_write(const struct rwmem_ghost_arg __user *arg)
{
	struct rwmem_ghost_arg karg;
	struct ghost_slot *gs;
	unsigned long off;
	struct page *pg;
	int ret;

	if (!arg) {
		return -EINVAL;
	}
	if (copy_from_user(&karg, arg, sizeof(karg))) {
		return -EFAULT;
	}
	if (karg.id < 0 || karg.id >= RWMEM_GHOST_SLOTS || !karg.buf) {
		return -EINVAL;
	}

	mutex_lock(&g_ghost_lock);
	gs = &g_ghost_slots[karg.id];
	if (!gs->active) {
		mutex_unlock(&g_ghost_lock);
		return -EBADF;
	}
	if (!karg.size || karg.size > gs->size) {
		mutex_unlock(&g_ghost_lock);
		return -EINVAL;
	}
	if (copy_from_user(gs->kaddr, (void __user *)karg.buf, karg.size)) {
		mutex_unlock(&g_ghost_lock);
		return -EFAULT;
	}
	for (off = 0; off < gs->size; off += PAGE_SIZE) {
		pg = vmalloc_to_page((char *)gs->kaddr + off);
		if (pg) {
			flush_dcache_page(pg);
		}
	}
	mmap_read_lock(gs->mm);
	ret = ghost_apply_range(gs->mm, gs->va, gs->size,
				ghost_inject_pte_cb, gs);
	ghost_flush_tlb();
	ghost_flush_icache();
	mmap_read_unlock(gs->mm);
	if (!ret) {
		gs->mapped = true;
	}
	mutex_unlock(&g_ghost_lock);
	return ret;
}

int rwmem_ghost_free(int id)
{
	if (id < 0 || id >= RWMEM_GHOST_SLOTS) {
		return -EINVAL;
	}
	mutex_lock(&g_ghost_lock);
	ghost_release_slot(&g_ghost_slots[id]);
	mutex_unlock(&g_ghost_lock);
	return 0;
}

void rwmem_ghost_exit(void)
{
	int i;

	mutex_lock(&g_ghost_lock);
	for (i = 0; i < RWMEM_GHOST_SLOTS; i++) {
		ghost_release_slot(&g_ghost_slots[i]);
	}
	mutex_unlock(&g_ghost_lock);
}

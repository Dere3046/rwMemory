// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#include <linux/atomic.h>
#include <linux/errno.h>
#include <linux/hw_breakpoint.h>
#include <linux/irq_work.h>
#include <linux/ktime.h>
#include <linux/mm.h>
#include <linux/mutex.h>
#include <linux/perf_event.h>
#include <linux/pid.h>
#include <linux/printk.h>
#include <linux/sched.h>
#include <linux/sched/mm.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>
#include <asm/esr.h>
#include <asm/hw_breakpoint.h>
#include <asm/memory.h>
#include <asm/pgtable.h>
#include <asm/ptrace.h>
#include <asm/sysreg.h>

#include "hk.h"
#include "hk_inline.h"
#include "rwmem.h"
#include "rwmem_int.h"
#include "stealth.h"

#define RWMEM_PTRACE_GETREGSET 0x4204UL
#define RWMEM_PTRACE_SETREGSET 0x4205UL
#define RWMEM_NT_ARM_HW_BREAK  0x402UL
#define RWMEM_NT_ARM_HW_WATCH  0x403UL
#define RWMEM_MAX_HW_SLOTS     6
#define RWMEM_STEALTH_EV_CAP   64U
#define RWMEM_STEALTH_EV_BATCH 16U

typedef int (*stealth_do_fault_fn)(unsigned long far, unsigned long esr,
				   struct pt_regs *regs);
typedef long (*stealth_ptrace_fn)(struct task_struct *child, long request,
				  unsigned long addr, unsigned long data);
typedef struct perf_event *(*stealth_reg_hwbp_fn)(
	struct perf_event_attr *attr, perf_overflow_handler_t triggered,
	void *context, struct task_struct *tsk);
typedef void (*stealth_unreg_hwbp_fn)(struct perf_event *bp);
typedef int (*stealth_apply_fn)(struct mm_struct *mm, unsigned long addr,
				unsigned long size, pte_fn_t fn, void *data);

struct uxn_state {
	bool active;
	struct mm_struct *mm;
	unsigned long orig_page;
	unsigned long recomp_page;
	u64 saved_pte;
	u32 offset_map[RWMEM_PAGE_INSNS];
};

struct hwbp_state {
	bool active;
	bool tramp_mode;
	struct perf_event *bp;
	unsigned long orig_addr;
	unsigned long tramp_addr;
	unsigned long resume_addr;
	unsigned long saved_lr;
	int ret_delta;
	bool waiting_ret;
};

struct shadow_state {
	bool active;
	pid_t tgid;
	struct user_hwdebug_state brp;
	struct user_hwdebug_state wrp;
};

static DEFINE_MUTEX(g_stealth_lock);
static bool g_stealth_ready;
static bool g_fault_hooked;
static bool g_ptrace_hooked;

static struct hk_inline g_hk_fault;
static struct hk_inline g_hk_ptrace;
static stealth_do_fault_fn g_orig_fault;
static stealth_ptrace_fn g_orig_ptrace;
static stealth_reg_hwbp_fn g_reg_hwbp;
static stealth_unreg_hwbp_fn g_unreg_hwbp;
static stealth_apply_fn g_apply_exist;

static struct uxn_state g_uxn;
static struct hwbp_state g_hwbp;
static struct shadow_state g_shadow;

static atomic64_t g_uxn_hits = ATOMIC64_INIT(0);
static atomic64_t g_hwbp_entry_hits = ATOMIC64_INIT(0);
static atomic64_t g_hwbp_ret_hits = ATOMIC64_INIT(0);
static atomic64_t g_ptrace_spoof_hits = ATOMIC64_INIT(0);

static DEFINE_RAW_SPINLOCK(g_ev_lock);
static struct rwmem_stealth_event g_ev_ring[RWMEM_STEALTH_EV_CAP];
static unsigned int g_ev_head;
static unsigned int g_ev_tail;
static unsigned int g_push_tail;
static unsigned int g_ev_dropped;
static struct irq_work g_ev_irq_work;
static bool g_ev_work_ready;
static rwmem_stealth_notify_fn g_notify;

static void stealth_emit_event(unsigned int type, unsigned long pc,
			       unsigned long lr, unsigned long x0)
{
	struct rwmem_stealth_event ev;
	unsigned long flags;
	bool do_push;

	ev.ts_ns = (unsigned long long)ktime_get_ns();
	ev.pc = (unsigned long long)pc;
	ev.lr = (unsigned long long)lr;
	ev.x0 = (unsigned long long)x0;
	ev.type = type;
	ev.pid = (unsigned int)current->pid;

	raw_spin_lock_irqsave(&g_ev_lock, flags);
	if (g_ev_head - g_ev_tail >= RWMEM_STEALTH_EV_CAP) {
		g_ev_tail = g_ev_head - RWMEM_STEALTH_EV_CAP + 1U;
		g_ev_dropped++;
	}
	if (g_ev_head - g_push_tail >= RWMEM_STEALTH_EV_CAP) {
		g_push_tail = g_ev_head - RWMEM_STEALTH_EV_CAP + 1U;
	}
	g_ev_ring[g_ev_head & (RWMEM_STEALTH_EV_CAP - 1U)] = ev;
	g_ev_head++;
	do_push = (READ_ONCE(g_notify) != NULL &&
		   READ_ONCE(g_ev_work_ready));
	raw_spin_unlock_irqrestore(&g_ev_lock, flags);

	if (do_push) {
		irq_work_queue(&g_ev_irq_work);
	}
}

static void ev_irq_work_cb(struct irq_work *work)
{
	struct rwmem_stealth_event batch[RWMEM_STEALTH_EV_BATCH];
	rwmem_stealth_notify_fn fn;
	unsigned long flags;
	unsigned int n;
	unsigned int i;

	(void)work;
	fn = READ_ONCE(g_notify);
	if (!fn) {
		return;
	}
	for (;;) {
		n = 0;
		raw_spin_lock_irqsave(&g_ev_lock, flags);
		while (g_push_tail != g_ev_head &&
		       n < RWMEM_STEALTH_EV_BATCH) {
			batch[n++] =
				g_ev_ring[g_push_tail &
					  (RWMEM_STEALTH_EV_CAP - 1U)];
			g_push_tail++;
		}
		raw_spin_unlock_irqrestore(&g_ev_lock, flags);
		if (!n) {
			break;
		}
		for (i = 0; i < n; i++) {
			fn(&batch[i]);
		}
	}
}

static unsigned long stealth_hk_resolve(const char *name)
{
	return rwmem_name_to_addr(name);
}

static __nocfi int stealth_apply_exist(struct mm_struct *mm, unsigned long addr,
				       unsigned long size, pte_fn_t fn,
				       void *data)
{
	if (!g_apply_exist) {
		return -ENODATA;
	}
	return g_apply_exist(mm, addr, size, fn, data);
}

static void stealth_flush_tlb(void)
{
	asm volatile(
		"dsb ishst\n"
		"tlbi vmalle1is\n"
		"dsb ish\n"
		"isb\n"
		: : : "memory"
	);
}

static int uxn_set_cb(pte_t *ptep, unsigned long addr, void *data)
{
	u64 *saved = data;
	u64 val;

	(void)addr;
	val = pte_val(*ptep);
	if (!(val & PTE_VALID)) {
		return -EFAULT;
	}
	*saved = val;
	val |= PTE_UXN;
	set_pte(ptep, __pte(val));
	return 0;
}

static int uxn_restore_cb(pte_t *ptep, unsigned long addr, void *data)
{
	u64 *saved = data;

	(void)addr;
	set_pte(ptep, __pte(*saved));
	return 0;
}

static int __nocfi my_do_page_fault(unsigned long far, unsigned long esr,
				    struct pt_regs *regs)
{
	unsigned long addr;
	unsigned long idx;

	if (READ_ONCE(g_uxn.active) && user_mode(regs) &&
	    ESR_ELx_EC(esr) == ESR_ELx_EC_IABT_LOW &&
	    current->mm == READ_ONCE(g_uxn.mm)) {
		addr = untagged_addr(far);
		if ((addr & PAGE_MASK) == READ_ONCE(g_uxn.orig_page)) {
			idx = (addr & ~PAGE_MASK) >> 2;
			regs->pc = g_uxn.recomp_page +
				   (unsigned long)g_uxn.offset_map[idx] * 4UL;
			atomic64_inc(&g_uxn_hits);
			stealth_emit_event(RWMEM_STEALTH_EV_UXN, addr,
					   hk_pac_strip(regs->regs[30]),
					   regs->regs[0]);
			return 0;
		}
	}
	return g_orig_fault(far, esr, regs);
}

static void hwbp_write_bvr(int slot, u64 val)
{
	switch (slot) {
	case 0:
		write_sysreg(val, dbgbvr0_el1);
		break;
	case 1:
		write_sysreg(val, dbgbvr1_el1);
		break;
	case 2:
		write_sysreg(val, dbgbvr2_el1);
		break;
	case 3:
		write_sysreg(val, dbgbvr3_el1);
		break;
	case 4:
		write_sysreg(val, dbgbvr4_el1);
		break;
	case 5:
		write_sysreg(val, dbgbvr5_el1);
		break;
	default:
		break;
	}
}

static u64 hwbp_read_bvr(int slot)
{
	switch (slot) {
	case 0:
		return read_sysreg(dbgbvr0_el1);
	case 1:
		return read_sysreg(dbgbvr1_el1);
	case 2:
		return read_sysreg(dbgbvr2_el1);
	case 3:
		return read_sysreg(dbgbvr3_el1);
	case 4:
		return read_sysreg(dbgbvr4_el1);
	case 5:
		return read_sysreg(dbgbvr5_el1);
	default:
		return 0;
	}
}

static void hwbp_retarget_local(struct perf_event *bp,
				unsigned long old_addr,
				unsigned long new_addr)
{
	struct arch_hw_breakpoint *info;
	int i;

	info = counter_arch_bp(bp);
	info->address = new_addr;
	info->trigger = new_addr;
	for (i = 0; i < RWMEM_MAX_HW_SLOTS; i++) {
		if ((hwbp_read_bvr(i) & ~0x3ULL) == (old_addr & ~0x3ULL)) {
			hwbp_write_bvr(i, new_addr & ~0x3ULL);
			isb();
			break;
		}
	}
}

static void hwbp_overflow_cb(struct perf_event *bp,
			     struct perf_sample_data *data,
			     struct pt_regs *regs)
{
	unsigned long pc;
	unsigned long lr;

	(void)data;
	pc = regs->pc;
	if (READ_ONCE(g_hwbp.tramp_mode)) {
		if (READ_ONCE(g_hwbp.waiting_ret) &&
		    pc == READ_ONCE(g_hwbp.resume_addr)) {
			atomic64_inc(&g_hwbp_ret_hits);
			stealth_emit_event(RWMEM_STEALTH_EV_HWBP_RET, pc,
					   hk_pac_strip(regs->regs[30]),
					   regs->regs[0]);
			WRITE_ONCE(g_hwbp.waiting_ret, false);
			hwbp_retarget_local(bp, pc, g_hwbp.orig_addr);
			return;
		}
		if (!READ_ONCE(g_hwbp.waiting_ret) &&
		    pc == READ_ONCE(g_hwbp.orig_addr)) {
			atomic64_inc(&g_hwbp_entry_hits);
			lr = hk_pac_strip(regs->regs[30]);
			stealth_emit_event(RWMEM_STEALTH_EV_HWBP_ENTRY, pc,
					   lr, regs->regs[0]);
			regs->pc = READ_ONCE(g_hwbp.tramp_addr);
			WRITE_ONCE(g_hwbp.waiting_ret, true);
			hwbp_retarget_local(bp, pc,
					    READ_ONCE(g_hwbp.resume_addr));
		}
		return;
	}
	if (READ_ONCE(g_hwbp.waiting_ret) &&
	    pc == READ_ONCE(g_hwbp.saved_lr)) {
		atomic64_inc(&g_hwbp_ret_hits);
		regs->regs[0] += (u64)(long)g_hwbp.ret_delta;
		stealth_emit_event(RWMEM_STEALTH_EV_HWBP_RET, pc,
				   hk_pac_strip(regs->regs[30]),
				   regs->regs[0]);
		WRITE_ONCE(g_hwbp.waiting_ret, false);
		hwbp_retarget_local(bp, pc, g_hwbp.orig_addr);
		return;
	}
	if (!READ_ONCE(g_hwbp.waiting_ret) &&
	    pc == READ_ONCE(g_hwbp.orig_addr)) {
		atomic64_inc(&g_hwbp_entry_hits);
		lr = hk_pac_strip(regs->regs[30]);
		stealth_emit_event(RWMEM_STEALTH_EV_HWBP_ENTRY, pc, lr,
				   regs->regs[0]);
		WRITE_ONCE(g_hwbp.saved_lr, lr);
		WRITE_ONCE(g_hwbp.waiting_ret, true);
		hwbp_retarget_local(bp, pc, lr);
	}
}

static long __nocfi my_arch_ptrace(struct task_struct *child, long request,
				   unsigned long addr, unsigned long data)
{
	struct iovec iov;
	struct user_hwdebug_state state;
	struct user_hwdebug_state *cur;
	int is_break;
	int count;
	int i;
	size_t sz;

	if (!READ_ONCE(g_shadow.active) || !child ||
	    child->tgid != READ_ONCE(g_shadow.tgid)) {
		return g_orig_ptrace(child, request, addr, data);
	}
	if ((unsigned long)request != RWMEM_PTRACE_GETREGSET &&
	    (unsigned long)request != RWMEM_PTRACE_SETREGSET) {
		return g_orig_ptrace(child, request, addr, data);
	}
	if (addr != RWMEM_NT_ARM_HW_BREAK && addr != RWMEM_NT_ARM_HW_WATCH) {
		return g_orig_ptrace(child, request, addr, data);
	}
	if (!data || copy_from_user(&iov, (void __user *)data, sizeof(iov))) {
		return -EFAULT;
	}
	if (!iov.iov_base || !iov.iov_len) {
		return -EINVAL;
	}

	is_break = (addr == RWMEM_NT_ARM_HW_BREAK);
	cur = is_break ? &g_shadow.brp : &g_shadow.wrp;
	sz = min_t(size_t, iov.iov_len, sizeof(state));

	if ((unsigned long)request == RWMEM_PTRACE_SETREGSET) {
		memset(&state, 0, sizeof(state));
		if (copy_from_user(&state, (void __user *)iov.iov_base, sz)) {
			return -EFAULT;
		}
		count = 0;
		for (i = 0; i < 16; i++) {
			if (offsetof(struct user_hwdebug_state,
				     dbg_regs[i + 1]) > sz) {
				break;
			}
			if (state.dbg_regs[i].addr) {
				count++;
			}
		}
		atomic64_inc(&g_ptrace_spoof_hits);
		stealth_emit_event(RWMEM_STEALTH_EV_PTRACE,
				   (unsigned long)request, addr,
				   (unsigned long)count);
		if (count > RWMEM_MAX_HW_SLOTS) {
			return -ENOSPC;
		}
		memcpy(cur, &state, sz);
		return 0;
	}

	memset(&state, 0, sizeof(state));
	memcpy(&state, cur, sz);
	state.dbg_info = (u32)RWMEM_MAX_HW_SLOTS;
	if (copy_to_user((void __user *)iov.iov_base, &state, sz)) {
		return -EFAULT;
	}
	atomic64_inc(&g_ptrace_spoof_hits);
	stealth_emit_event(RWMEM_STEALTH_EV_PTRACE, (unsigned long)request,
			   addr, 0UL);
	return 0;
}

static void uxn_disarm_locked(void)
{
	if (!g_uxn.active || !g_uxn.mm) {
		return;
	}
	mmap_read_lock(g_uxn.mm);
	stealth_apply_exist(g_uxn.mm, g_uxn.orig_page, PAGE_SIZE,
			    uxn_restore_cb, &g_uxn.saved_pte);
	stealth_flush_tlb();
	mmap_read_unlock(g_uxn.mm);
	WRITE_ONCE(g_uxn.active, false);
	mmput(g_uxn.mm);
	g_uxn.mm = NULL;
}

static void hwbp_disarm_locked(void)
{
	if (g_hwbp.bp && g_unreg_hwbp) {
		g_unreg_hwbp(g_hwbp.bp);
		g_hwbp.bp = NULL;
	}
	memset(&g_hwbp, 0, sizeof(g_hwbp));
	WRITE_ONCE(g_shadow.active, false);
	memset(&g_shadow, 0, sizeof(g_shadow));
}

static __nocfi struct perf_event *stealth_reg_hwbp(struct perf_event_attr *attr,
						   struct task_struct *tsk)
{
	return g_reg_hwbp(attr, hwbp_overflow_cb, NULL, tsk);
}

int rwmem_uxn_arm(struct rwmem_uxn_arg __user *arg)
{
	struct rwmem_uxn_arg karg;
	struct pid *pid;
	struct task_struct *tsk;
	struct mm_struct *mm;
	int ret;

	if (!arg) {
		return -EINVAL;
	}
	if (!g_fault_hooked || !g_apply_exist) {
		return -ENODATA;
	}
	if (copy_from_user(&karg, arg, sizeof(karg))) {
		return -EFAULT;
	}
	if ((karg.orig_page & ~PAGE_MASK) || !karg.recomp_page ||
	    !karg.offset_map_ptr) {
		return -EINVAL;
	}

	mutex_lock(&g_stealth_lock);
	if (g_uxn.active) {
		mutex_unlock(&g_stealth_lock);
		return -EBUSY;
	}
	if (copy_from_user(g_uxn.offset_map,
			   (void __user *)karg.offset_map_ptr,
			   sizeof(g_uxn.offset_map))) {
		mutex_unlock(&g_stealth_lock);
		return -EFAULT;
	}
	pid = rwmem_handle_get(karg.handle);
	if (!pid) {
		mutex_unlock(&g_stealth_lock);
		return -EBADF;
	}
	tsk = get_pid_task(pid, PIDTYPE_PID);
	put_pid(pid);
	if (!tsk) {
		mutex_unlock(&g_stealth_lock);
		return -ESRCH;
	}
	mm = get_task_mm(tsk);
	put_task_struct(tsk);
	if (!mm) {
		mutex_unlock(&g_stealth_lock);
		return -ESRCH;
	}

	g_uxn.mm = mm;
	g_uxn.orig_page = karg.orig_page;
	g_uxn.recomp_page = karg.recomp_page;
	mmap_read_lock(mm);
	ret = stealth_apply_exist(mm, g_uxn.orig_page, PAGE_SIZE,
				  uxn_set_cb, &g_uxn.saved_pte);
	stealth_flush_tlb();
	mmap_read_unlock(mm);
	if (ret) {
		mmput(mm);
		g_uxn.mm = NULL;
		mutex_unlock(&g_stealth_lock);
		return ret;
	}
	WRITE_ONCE(g_uxn.active, true);
	karg.id = 0;
	mutex_unlock(&g_stealth_lock);

	if (copy_to_user(&arg->id, &karg.id, sizeof(karg.id))) {
		rwmem_uxn_disarm(0);
		return -EFAULT;
	}
	return 0;
}

int rwmem_uxn_disarm(int id)
{
	if (id != 0) {
		return -EINVAL;
	}
	mutex_lock(&g_stealth_lock);
	uxn_disarm_locked();
	mutex_unlock(&g_stealth_lock);
	return 0;
}

int rwmem_hwbp_arm(struct rwmem_hwbp_arg __user *arg)
{
	struct rwmem_hwbp_arg karg;
	struct perf_event_attr attr;
	struct pid *pid;
	struct task_struct *tsk;
	struct perf_event *bp;

	if (!arg) {
		return -EINVAL;
	}
	if (!g_reg_hwbp || !g_unreg_hwbp) {
		return -ENODATA;
	}
	if (copy_from_user(&karg, arg, sizeof(karg))) {
		return -EFAULT;
	}
	if (!karg.target_addr) {
		return -EINVAL;
	}
	if ((karg.flags & RWMEM_HWBP_F_TRAMP) &&
	    (!karg.tramp_addr || !karg.resume_addr)) {
		return -EINVAL;
	}

	mutex_lock(&g_stealth_lock);
	if (g_hwbp.active) {
		mutex_unlock(&g_stealth_lock);
		return -EBUSY;
	}
	pid = rwmem_handle_get(karg.handle);
	if (!pid) {
		mutex_unlock(&g_stealth_lock);
		return -EBADF;
	}
	tsk = get_pid_task(pid, PIDTYPE_PID);
	put_pid(pid);
	if (!tsk) {
		mutex_unlock(&g_stealth_lock);
		return -ESRCH;
	}

	memset(&attr, 0, sizeof(attr));
	hw_breakpoint_init(&attr);
	attr.bp_addr = karg.target_addr;
	attr.bp_len = HW_BREAKPOINT_LEN_4;
	attr.bp_type = HW_BREAKPOINT_X;

	g_hwbp.orig_addr = karg.target_addr;
	g_hwbp.tramp_addr = karg.tramp_addr;
	g_hwbp.resume_addr = karg.resume_addr;
	g_hwbp.tramp_mode = !!(karg.flags & RWMEM_HWBP_F_TRAMP);
	g_hwbp.ret_delta = karg.ret_delta;
	g_hwbp.waiting_ret = false;
	g_hwbp.saved_lr = 0;

	bp = stealth_reg_hwbp(&attr, tsk);
	if (IS_ERR(bp)) {
		put_task_struct(tsk);
		mutex_unlock(&g_stealth_lock);
		return (int)PTR_ERR(bp);
	}
	g_hwbp.bp = bp;
	g_hwbp.active = true;

	if ((karg.flags & RWMEM_HWBP_F_SPOOF_PTRACE) && g_ptrace_hooked) {
		memset(&g_shadow, 0, sizeof(g_shadow));
		g_shadow.tgid = tsk->tgid;
		WRITE_ONCE(g_shadow.active, true);
	}
	put_task_struct(tsk);
	karg.id = 0;
	mutex_unlock(&g_stealth_lock);

	if (copy_to_user(&arg->id, &karg.id, sizeof(karg.id))) {
		rwmem_hwbp_disarm(0);
		return -EFAULT;
	}
	return 0;
}

int rwmem_hwbp_disarm(int id)
{
	if (id != 0) {
		return -EINVAL;
	}
	mutex_lock(&g_stealth_lock);
	hwbp_disarm_locked();
	mutex_unlock(&g_stealth_lock);
	return 0;
}

int rwmem_stealth_stat(struct rwmem_stealth_stat __user *arg)
{
	struct rwmem_stealth_stat st;

	if (!arg) {
		return -EINVAL;
	}
	st.uxn_hits = (unsigned long long)atomic64_read(&g_uxn_hits);
	st.hwbp_entry_hits =
		(unsigned long long)atomic64_read(&g_hwbp_entry_hits);
	st.hwbp_ret_hits = (unsigned long long)atomic64_read(&g_hwbp_ret_hits);
	st.ptrace_spoof_hits =
		(unsigned long long)atomic64_read(&g_ptrace_spoof_hits);
	if (copy_to_user(arg, &st, sizeof(st))) {
		return -EFAULT;
	}
	return 0;
}

int rwmem_stealth_poll(struct rwmem_stealth_poll_arg __user *arg)
{
	struct rwmem_stealth_poll_arg karg;
	struct rwmem_stealth_event batch[RWMEM_STEALTH_EV_BATCH];
	struct rwmem_stealth_event __user *ubuf;
	unsigned long flags;
	unsigned int want;
	unsigned int done;
	unsigned int dropped;
	unsigned int n;

	if (!arg) {
		return -EINVAL;
	}
	if (copy_from_user(&karg, arg, sizeof(karg))) {
		return -EFAULT;
	}
	if (!karg.buf || !karg.max) {
		return -EINVAL;
	}
	ubuf = (struct rwmem_stealth_event __user *)karg.buf;
	want = min_t(unsigned int, karg.max, RWMEM_STEALTH_EV_CAP);
	done = 0;

	raw_spin_lock_irqsave(&g_ev_lock, flags);
	dropped = g_ev_dropped;
	g_ev_dropped = 0;
	raw_spin_unlock_irqrestore(&g_ev_lock, flags);

	while (done < want) {
		n = 0;
		raw_spin_lock_irqsave(&g_ev_lock, flags);
		while (g_ev_tail != g_ev_head &&
		       n < RWMEM_STEALTH_EV_BATCH &&
		       done + n < want) {
			batch[n++] =
				g_ev_ring[g_ev_tail &
					  (RWMEM_STEALTH_EV_CAP - 1U)];
			g_ev_tail++;
		}
		raw_spin_unlock_irqrestore(&g_ev_lock, flags);
		if (!n) {
			break;
		}
		if (copy_to_user(&ubuf[done], batch,
				 (size_t)n * sizeof(batch[0]))) {
			return -EFAULT;
		}
		done += n;
	}

	karg.count = done;
	karg.dropped = dropped;
	if (copy_to_user(arg, &karg, sizeof(karg))) {
		return -EFAULT;
	}
	return 0;
}

void rwmem_stealth_set_notify(rwmem_stealth_notify_fn fn)
{
	WRITE_ONCE(g_notify, fn);
	if (!fn && READ_ONCE(g_ev_work_ready)) {
		irq_work_sync(&g_ev_irq_work);
	}
}

int rwmem_stealth_init(void)
{
	struct hk_env env = HK_ENV_INIT;
	struct hk_inline_cfg fault_cfg = HK_INLINE_CFG_INIT;
	struct hk_inline_cfg ptrace_cfg = HK_INLINE_CFG_INIT;
	unsigned long flags;
	int ret;

	raw_spin_lock_irqsave(&g_ev_lock, flags);
	g_ev_head = 0;
	g_ev_tail = 0;
	g_push_tail = 0;
	g_ev_dropped = 0;
	raw_spin_unlock_irqrestore(&g_ev_lock, flags);
	init_irq_work(&g_ev_irq_work, ev_irq_work_cb);
	WRITE_ONCE(g_ev_work_ready, true);

	env.resolve = stealth_hk_resolve;
	ret = hk_env_init(&env);
	if (ret && ret != -EALREADY) {
		pr_warn("[rwmem] stealth hk_env_init failed: %d\n", ret);
		return 0;
	}

	g_reg_hwbp = (stealth_reg_hwbp_fn)
		rw_resolve("register_user_hw_breakpoint");
	g_unreg_hwbp = (stealth_unreg_hwbp_fn)
		rw_resolve("unregister_hw_breakpoint");
	g_apply_exist = (stealth_apply_fn)
		rw_resolve("apply_to_existing_page_range");

	fault_cfg.sym = "do_page_fault";
	fault_cfg.wrapper_addr = (unsigned long)my_do_page_fault;
	fault_cfg.orig_out = (void **)&g_orig_fault;
	if (!hk_inline_install(&g_hk_fault, &fault_cfg)) {
		g_fault_hooked = true;
	} else {
		pr_warn("[rwmem] stealth do_page_fault hook unavailable\n");
	}

	ptrace_cfg.sym = "arch_ptrace";
	ptrace_cfg.wrapper_addr = (unsigned long)my_arch_ptrace;
	ptrace_cfg.orig_out = (void **)&g_orig_ptrace;
	if (!hk_inline_install(&g_hk_ptrace, &ptrace_cfg)) {
		g_ptrace_hooked = true;
	} else {
		pr_warn("[rwmem] stealth arch_ptrace hook unavailable\n");
	}

	g_stealth_ready = true;
	return 0;
}

void rwmem_stealth_exit(void)
{
	if (!g_stealth_ready) {
		return;
	}
	WRITE_ONCE(g_notify, NULL);
	if (READ_ONCE(g_ev_work_ready)) {
		irq_work_sync(&g_ev_irq_work);
		WRITE_ONCE(g_ev_work_ready, false);
	}
	mutex_lock(&g_stealth_lock);
	hwbp_disarm_locked();
	uxn_disarm_locked();
	mutex_unlock(&g_stealth_lock);

	if (g_ptrace_hooked) {
		hk_inline_remove(&g_hk_ptrace);
		g_ptrace_hooked = false;
	}
	if (g_fault_hooked) {
		hk_inline_remove(&g_hk_fault);
		g_fault_hooked = false;
	}
	hk_env_exit();
	hk_env_wait_exit();
	g_stealth_ready = false;
}

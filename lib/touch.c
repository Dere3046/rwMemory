// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#include <linux/atomic.h>
#include <linux/bitops.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/input-event-codes.h>
#include <linux/kernel.h>
#include <linux/kprobes.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>

#include "rwmem_proto.h"
#include "rwmem_int.h"
#include "touch.h"

#define RWMEM_TOUCH_MAX_EVENTS 64

struct rwmem_touch_event {
	unsigned int type;
	unsigned int code;
	int value;
};

struct rwmem_event_pool {
	struct rwmem_touch_event events[RWMEM_TOUCH_MAX_EVENTS];
	unsigned int size;
	spinlock_t event_lock;
};

typedef void (*hm_input_handle_event)(struct input_dev *dev,
				      unsigned int type, unsigned int code,
				      int value);
typedef int (*hm_register_kprobe)(struct kprobe *p);
typedef void (*hm_unregister_kprobe)(struct kprobe *p);

static hm_input_handle_event g_input_handle_event;
static hm_register_kprobe g_register_kprobe;
static hm_unregister_kprobe g_unregister_kprobe;
static struct rwmem_event_pool *g_pool;
static struct input_dev *g_touch_dev;
static unsigned long g_sim_slots;
static int g_last_sim_slot = -1;
static atomic_t g_block_user = ATOMIC_INIT(0);

static void touch_skip_call(struct pt_regs *regs)
{
#ifdef __aarch64__
	register unsigned long lr asm("x30") = regs->regs[30];

	asm("hint #7" : "+r"(lr));
	regs->regs[30] = lr;
	regs->pstate &= ~(3UL << 10);
	regs->pc = regs->regs[30];
#else
	(void)regs;
#endif
}

static void touch_queue_frame(const struct rwmem_touch_event *evs,
			      unsigned int count)
{
	unsigned long flags;
	unsigned int i;

	if (!g_pool || !count) {
		return;
	}
	spin_lock_irqsave(&g_pool->event_lock, flags);
	if (g_pool->size + count > RWMEM_TOUCH_MAX_EVENTS) {
		spin_unlock_irqrestore(&g_pool->event_lock, flags);
		return;
	}
	for (i = 0; i < count; i++) {
		g_pool->events[g_pool->size++] = evs[i];
	}
	spin_unlock_irqrestore(&g_pool->event_lock, flags);
}

static void __nocfi handle_cache_events(struct input_dev *dev)
{
	struct rwmem_touch_event event;
	unsigned long flags;
	unsigned long flags2;
	unsigned int i;

	if (!g_pool || !dev) {
		return;
	}
	spin_lock_irqsave(&g_pool->event_lock, flags);
	if (g_pool->size == 0) {
		spin_unlock_irqrestore(&g_pool->event_lock, flags);
		return;
	}
	spin_lock_irqsave(&dev->event_lock, flags2);
	for (i = 0; i < g_pool->size; i++) {
		event = g_pool->events[i];
		g_input_handle_event(dev, event.type, event.code, event.value);
	}
	spin_unlock_irqrestore(&dev->event_lock, flags2);
	g_pool->size = 0;
	spin_unlock_irqrestore(&g_pool->event_lock, flags);
}

static int input_event_pre(struct kprobe *p, struct pt_regs *regs)
{
	struct input_dev *dev;
	struct input_dev *touch;

	(void)p;
	dev = (struct input_dev *)regs->regs[0];
	touch = READ_ONCE(g_touch_dev);
	if (!touch || dev != touch) {
		return 0;
	}
	/* drop incoming user touch while block is active */
	if (atomic_read(&g_block_user)) {
		touch_skip_call(regs);
		return 1;
	}
	if (regs->regs[1] != EV_SYN) {
		return 0;
	}
	handle_cache_events(dev);
	return 0;
}

static struct kprobe g_input_event_kp = {
	.symbol_name = "input_event",
	.pre_handler = input_event_pre,
};

static int input_inject_event_pre(struct kprobe *p, struct pt_regs *regs)
{
	struct input_handle *handle;
	struct input_dev *touch;

	(void)p;
	if (regs->regs[1] != EV_SYN) {
		return 0;
	}
	handle = (struct input_handle *)regs->regs[0];
	touch = READ_ONCE(g_touch_dev);
	if (!touch || !handle || handle->dev != touch) {
		return 0;
	}
	handle_cache_events(handle->dev);
	return 0;
}

static struct kprobe g_input_inject_event_kp = {
	.symbol_name = "input_inject_event",
	.pre_handler = input_inject_event_pre,
};

static struct input_dev *find_touch_device(void)
{
	struct list_head *input_dev_list;
	struct mutex *input_mutex;
	struct input_dev *dev;

	dev = READ_ONCE(g_touch_dev);
	if (dev) {
		return dev;
	}
	input_dev_list = (struct list_head *)rw_resolve("input_dev_list");
	input_mutex = (struct mutex *)rw_resolve("input_mutex");
	if (!input_dev_list || !input_mutex) {
		return NULL;
	}

	mutex_lock(input_mutex);
	list_for_each_entry(dev, input_dev_list, node) {
		if (test_bit(EV_ABS, dev->evbit) &&
		    (test_bit(ABS_MT_POSITION_X, dev->absbit) ||
		     test_bit(ABS_X, dev->absbit))) {
			WRITE_ONCE(g_touch_dev, dev);
			mutex_unlock(input_mutex);
			return dev;
		}
	}
	mutex_unlock(input_mutex);
	return NULL;
}

static bool touch_slot_active(struct input_mt *mt, int slot)
{
	return input_mt_get_value(&mt->slots[slot], ABS_MT_TRACKING_ID) >= 0;
}

static bool touch_has_other_active(struct input_dev *dev, int skip_slot)
{
	struct input_mt *mt = dev->mt;
	int i;

	if (!mt) {
		return false;
	}
	for (i = 0; i < mt->num_slots; i++) {
		if (i == skip_slot) {
			continue;
		}
		if (touch_slot_active(mt, i)) {
			return true;
		}
	}
	return false;
}

static int touch_pick_slot(struct input_dev *dev, int cmd, int req_slot)
{
	struct input_mt *mt = dev->mt;
	int s;

	if (!mt || mt->num_slots <= 0) {
		return -EINVAL;
	}
	if (req_slot >= 0) {
		if (req_slot >= mt->num_slots) {
			return -EINVAL;
		}
		return req_slot;
	}
	if (cmd != RWMEM_TOUCH_DOWN) {
		if (g_last_sim_slot >= 0 && g_last_sim_slot < mt->num_slots) {
			return g_last_sim_slot;
		}
		return mt->num_slots - 1;
	}
	/* allocate from the top down to avoid user fingers on low slots */
	for (s = mt->num_slots - 1; s >= 0; s--) {
		if (s < BITS_PER_LONG && test_bit(s, &g_sim_slots)) {
			continue;
		}
		if (touch_slot_active(mt, s)) {
			continue;
		}
		g_last_sim_slot = s;
		return s;
	}
	g_last_sim_slot = mt->num_slots - 1;
	return g_last_sim_slot;
}

static int touch_info_query(struct input_dev *dev,
			    struct rwmem_touch_arg __user *arg,
			    struct rwmem_touch_arg *karg)
{
	int max_x;
	int max_y;

	max_x = input_abs_get_max(dev, ABS_MT_POSITION_X);
	if (!max_x) {
		max_x = input_abs_get_max(dev, ABS_X);
	}
	max_y = input_abs_get_max(dev, ABS_MT_POSITION_Y);
	if (!max_y) {
		max_y = input_abs_get_max(dev, ABS_Y);
	}
	karg->x = max_x;
	karg->y = max_y;
	karg->slot = dev->mt ? dev->mt->num_slots : 0;
	if (copy_to_user(arg, karg, sizeof(*karg))) {
		return -EFAULT;
	}
	return 0;
}

static void touch_release_user_slots(struct input_dev *dev)
{
	struct rwmem_touch_event frame[RWMEM_TOUCH_MAX_EVENTS];
	struct input_mt *mt = dev->mt;
	unsigned int n = 0;
	int prev_slot;
	int s;
	bool lifted = false;

	if (!mt) {
		return;
	}
	prev_slot = mt->slot;
	for (s = 0; s < mt->num_slots; s++) {
		if (s < BITS_PER_LONG && test_bit(s, &g_sim_slots)) {
			continue;
		}
		if (!touch_slot_active(mt, s)) {
			continue;
		}
		if (n + 4 >= RWMEM_TOUCH_MAX_EVENTS) {
			break;
		}
		frame[n++] = (struct rwmem_touch_event){ EV_ABS, ABS_MT_SLOT, s };
		frame[n++] = (struct rwmem_touch_event){ EV_ABS, ABS_MT_TRACKING_ID, -1 };
		lifted = true;
	}
	if (!lifted) {
		return;
	}
	if (!g_sim_slots) {
		frame[n++] = (struct rwmem_touch_event){ EV_KEY, BTN_TOUCH, 0 };
	}
	if (prev_slot >= 0 && prev_slot < mt->num_slots) {
		frame[n++] = (struct rwmem_touch_event){ EV_ABS, ABS_MT_SLOT, prev_slot };
	}
	frame[n++] = (struct rwmem_touch_event){ EV_SYN, SYN_REPORT, 0 };
	touch_queue_frame(frame, n);
	handle_cache_events(dev);
}

int __nocfi rwmem_touch(struct rwmem_touch_arg __user *arg)
{
	struct rwmem_touch_event frame[8];
	struct rwmem_touch_arg karg;
	struct input_dev *dev;
	struct input_mt *mt;
	unsigned int n = 0;
	int prev_slot;
	int slot;
	int id;

	if (!arg) {
		return -EINVAL;
	}
	if (copy_from_user(&karg, arg, sizeof(karg))) {
		return -EFAULT;
	}
	if (karg.cmd < RWMEM_TOUCH_DOWN || karg.cmd > RWMEM_TOUCH_BLOCK) {
		return -EINVAL;
	}
	if (!g_input_handle_event || !g_pool) {
		return -EINVAL;
	}

	dev = find_touch_device();
	if (!dev) {
		return -ENODEV;
	}
	if (karg.cmd == RWMEM_TOUCH_INFO) {
		return touch_info_query(dev, arg, &karg);
	}
	if (karg.cmd == RWMEM_TOUCH_BLOCK) {
		if (karg.x) {
			atomic_set(&g_block_user, 1);
			touch_release_user_slots(dev);
		} else {
			atomic_set(&g_block_user, 0);
		}
		return 0;
	}

	mt = dev->mt;
	slot = touch_pick_slot(dev, karg.cmd, karg.slot);
	if (slot < 0) {
		return slot;
	}
	prev_slot = mt->slot;

	frame[n++] = (struct rwmem_touch_event){ EV_ABS, ABS_MT_SLOT, slot };
	if (karg.cmd == RWMEM_TOUCH_UP) {
		frame[n++] = (struct rwmem_touch_event){ EV_ABS, ABS_MT_TRACKING_ID, -1 };
		if (!touch_has_other_active(dev, slot)) {
			frame[n++] = (struct rwmem_touch_event){ EV_KEY, BTN_TOUCH, 0 };
		}
		if (slot < BITS_PER_LONG) {
			clear_bit(slot, &g_sim_slots);
		}
	} else {
		id = input_mt_get_value(&mt->slots[slot], ABS_MT_TRACKING_ID);
		if (id < 0) {
			id = input_mt_new_trkid(mt);
		}
		frame[n++] = (struct rwmem_touch_event){ EV_ABS, ABS_MT_TRACKING_ID, id };
		frame[n++] = (struct rwmem_touch_event){ EV_ABS, ABS_MT_POSITION_X, karg.x };
		frame[n++] = (struct rwmem_touch_event){ EV_ABS, ABS_MT_POSITION_Y, karg.y };
		frame[n++] = (struct rwmem_touch_event){ EV_KEY, BTN_TOUCH, 1 };
		if (slot < BITS_PER_LONG) {
			set_bit(slot, &g_sim_slots);
		}
	}
	if (prev_slot >= 0 && prev_slot < mt->num_slots && prev_slot != slot) {
		frame[n++] = (struct rwmem_touch_event){ EV_ABS, ABS_MT_SLOT, prev_slot };
	}
	frame[n++] = (struct rwmem_touch_event){ EV_SYN, SYN_REPORT, 0 };
	touch_queue_frame(frame, n);
	handle_cache_events(dev);
	return 0;
}

int __nocfi rwmem_touch_init(void)
{
	g_input_handle_event = (hm_input_handle_event)
		rw_resolve("input_handle_event");
	if (!g_input_handle_event) {
		return -EOPNOTSUPP;
	}
	g_register_kprobe = (hm_register_kprobe)
		rw_resolve("register_kprobe");
	g_unregister_kprobe = (hm_unregister_kprobe)
		rw_resolve("unregister_kprobe");

	g_pool = kzalloc(sizeof(*g_pool), GFP_KERNEL);
	if (!g_pool) {
		return -ENOMEM;
	}
	spin_lock_init(&g_pool->event_lock);
	g_sim_slots = 0;
	g_last_sim_slot = -1;
	atomic_set(&g_block_user, 0);

	if (g_register_kprobe) {
		if (g_register_kprobe(&g_input_event_kp)) {
			pr_warn("[rwmem] input_event kprobe failed\n");
		}
		if (g_register_kprobe(&g_input_inject_event_kp)) {
			pr_warn("[rwmem] input_inject_event kprobe failed\n");
		}
	}
	return 0;
}

void __nocfi rwmem_touch_exit(void)
{
	atomic_set(&g_block_user, 0);
	if (g_unregister_kprobe) {
		g_unregister_kprobe(&g_input_event_kp);
		g_unregister_kprobe(&g_input_inject_event_kp);
	}
	kfree(g_pool);
	g_pool = NULL;
	g_touch_dev = NULL;
	g_sim_slots = 0;
	g_last_sim_slot = -1;
}

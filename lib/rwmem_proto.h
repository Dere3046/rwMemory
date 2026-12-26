// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#ifndef RWMEM_RWMEM_H
#define RWMEM_RWMEM_H

#define RWMEM_KEY_MAX 64
#define RWMEM_MAX_HANDLES 64
#define RWMEM_MAX_TRANSFER (16UL << 20)
#define RWMEM_MAPS_MAX 256

/* hello handled by Kerncall: SC_CMD_HELLO returns SC_MAGIC */
#define RWMEM_CMD_OPEN        0x1001
#define RWMEM_CMD_READ        0x1002
#define RWMEM_CMD_WRITE       0x1003
#define RWMEM_CMD_CLOSE       0x1004

#define RWMEM_CMD_PID_LIST    0x1100
#define RWMEM_CMD_QUERY_MAPS  0x1101
#define RWMEM_CMD_GET_CMDLINE 0x1102
#define RWMEM_CMD_FIND_PID    0x1103
#define RWMEM_CMD_PAGE_INFO   0x1104
#define RWMEM_CMD_PROC_INFO   0x1105

#define RWMEM_CMD_READ_FORCE  0x1200
#define RWMEM_CMD_WRITE_FORCE 0x1201
#define RWMEM_CMD_VECTOR      0x1202

#define RWMEM_CMD_REMAP       0x1400
#define RWMEM_CMD_GET_BASE    0x1500
#define RWMEM_CMD_TOUCH       0x1600
#define RWMEM_CMD_DMABUF      0x1700
#define RWMEM_CMD_IOMAP_READ   0x1800
#define RWMEM_CMD_IOMAP_WRITE  0x1801

#define RWMEM_CMD_GHOST_ALLOC  0x1900
#define RWMEM_CMD_GHOST_WRITE  0x1901
#define RWMEM_CMD_GHOST_FREE   0x1902

#define RWMEM_CMD_UXN_ARM      0x1A00
#define RWMEM_CMD_UXN_DISARM   0x1A01
#define RWMEM_CMD_HWBP_ARM     0x1A02
#define RWMEM_CMD_HWBP_DISARM  0x1A03
#define RWMEM_CMD_STEALTH_STAT 0x1A04
#define RWMEM_CMD_STEALTH_POLL 0x1A05

#define RWMEM_CMD_HIDE_DIR     0x1B00
#define RWMEM_CMD_HIDE_PROC    0x1B01

#define RWMEM_IOMAP_MAX        (1UL << 20)
#define RWMEM_GHOST_MAX        (16UL << 12)
#define RWMEM_PAGE_INSNS       1024U
#define RWMEM_HWBP_F_SPOOF_PTRACE (1U << 0)
#define RWMEM_HWBP_F_TRAMP        (1U << 1)

#define RWMEM_STEALTH_EV_UXN        1U
#define RWMEM_STEALTH_EV_HWBP_ENTRY 2U
#define RWMEM_STEALTH_EV_HWBP_RET   3U
#define RWMEM_STEALTH_EV_PTRACE     4U

#define RWMEM_TOUCH_DOWN  0
#define RWMEM_TOUCH_MOVE  1
#define RWMEM_TOUCH_UP    2
#define RWMEM_TOUCH_INFO  3
#define RWMEM_TOUCH_BLOCK 4

#define RWMEM_SOCK_IOC_CALL 0xC0705201U

struct rwmem_sock_req {
	char key[RWMEM_KEY_MAX];
	unsigned int cmd;
	unsigned int pad;
	unsigned long a0;
	unsigned long a1;
	unsigned long a2;
	unsigned long a3;
	long ret;
};

struct rwmem_remap_arg {
	int handle;
	unsigned long src_vaddr;
	unsigned long dst_vaddr;
	size_t size;
	int writable;
};

struct rwmem_base_arg {
	int handle;
	unsigned long out;
	char name[64];
};

struct rwmem_touch_arg {
	int cmd;
	int x;
	int y;
	int slot;
};

struct rwmem_dmabuf_arg {
	int handle;
	unsigned long vaddr;
	size_t size;
	int out_fd;
};

#define RWMEM_VEC_READ 0
#define RWMEM_VEC_WRITE 1

#define RWMEM_MAP_PATH_MAX 256

struct rwmem_map {
	unsigned long start;
	unsigned long end;
	unsigned long flags;
	char path[RWMEM_MAP_PATH_MAX];
};

struct rwmem_iovec {
	unsigned long vaddr;
	unsigned long size;
	unsigned long buf;
};

struct rwmem_cmdline {
	unsigned long arg_start;
	unsigned long arg_end;
};

struct rwmem_find_pid_arg {
	char name[64];
	int start;
	int pid;
};

struct rwmem_page {
	unsigned long pa;
	unsigned long pfn;
	unsigned long page;
	unsigned long flags;
	unsigned long compound_head;
	int refcount;
	int mapcount;
	unsigned int page_type;
};

struct rwmem_page_arg {
	int handle;
	unsigned long vaddr;
	struct rwmem_page info;
};

/* the pa field is read when set, otherwise handle and vaddr name it */
struct rwmem_iomap_arg {
	int handle;
	unsigned long vaddr;
	unsigned long pa;
	unsigned long buf;
	size_t size;
	int type;
};

enum rwmem_mem_type {
	RWMEM_MEM_NORMAL = 0,
	RWMEM_MEM_NORMAL_TAGGED,
	RWMEM_MEM_NORMAL_NC,
	RWMEM_MEM_NORMAL_WT,
	RWMEM_MEM_DEVICE_NGNRNE,
	RWMEM_MEM_DEVICE_NGNRE,
	RWMEM_MEM_DEVICE_GRE,
	RWMEM_MEM_NORMAL_INC_OWB,
};

struct rwmem_ghost_arg {
	int handle;
	int id;
	unsigned long va;
	unsigned long buf;
	size_t size;
};

struct rwmem_uxn_arg {
	int handle;
	int id;
	unsigned long orig_page;
	unsigned long recomp_page;
	unsigned long offset_map_ptr;
};

struct rwmem_hwbp_arg {
	int handle;
	int id;
	unsigned long target_addr;
	unsigned long tramp_addr;
	unsigned long resume_addr;
	int ret_delta;
	unsigned int flags;
};

struct rwmem_stealth_stat {
	unsigned long long uxn_hits;
	unsigned long long hwbp_entry_hits;
	unsigned long long hwbp_ret_hits;
	unsigned long long ptrace_spoof_hits;
};

struct rwmem_stealth_event {
	unsigned long long ts_ns;
	unsigned long long pc;
	unsigned long long lr;
	unsigned long long x0;
	unsigned int type;
	unsigned int pid;
};

struct rwmem_stealth_poll_arg {
	unsigned long buf;
	unsigned int max;
	unsigned int count;
	unsigned int dropped;
	unsigned int pad;
};

struct rwmem_proc_info {
	int pid;
	int tgid;
	int ppid;
	unsigned int uid;
	unsigned int euid;
	int prio;
	int alive;
	int has_mm;
	char comm[16];
};

struct rwmem_proc_info_arg {
	int handle;
	int pad;
	struct rwmem_proc_info info;
};

struct rwmem_hide_dir_arg {
	char name[64];
	int hide;
	int pad;
};

struct rwmem_hide_proc_arg {
	int pid;
	int hide;
};

#endif

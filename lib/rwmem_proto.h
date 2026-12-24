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

#define RWMEM_CMD_READ_FORCE  0x1200
#define RWMEM_CMD_WRITE_FORCE 0x1201
#define RWMEM_CMD_VECTOR      0x1202

#define RWMEM_CMD_REMAP       0x1400
#define RWMEM_CMD_GET_BASE    0x1500
#define RWMEM_CMD_TOUCH       0x1600
#define RWMEM_CMD_DMABUF      0x1700
#define RWMEM_CMD_IOMAP_READ  0x1800
#define RWMEM_CMD_IOMAP_WRITE 0x1801

#define RWMEM_IOMAP_MAX (1UL << 20)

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

#endif

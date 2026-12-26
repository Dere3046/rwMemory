// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#ifndef RWMEM_GHOST_H
#define RWMEM_GHOST_H

#include "rwmem_proto.h"

int rwmem_ghost_alloc(struct rwmem_ghost_arg __user *arg);
int rwmem_ghost_write(const struct rwmem_ghost_arg __user *arg);
int rwmem_ghost_free(int id);
void rwmem_ghost_exit(void);

#endif

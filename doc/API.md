# rwMemory API

cross process memory access library for arm64 gki. provides page table
translation, physical read and write, vma enumeration, cross process remap,
dma buf export, typed ioremap access, and multitouch injection behind a
command dispatch table. the library never installs a transport channel:
link it into a module and call `rwmem_dispatch` from any channel, or opt
into the reference syscall transport in `src/rwmem_sc.c`.

## Layout injection

the library never links a symbol resolver directly. non exported kernel
symbols come through `struct rwmem_resolver`, passed once to
`rwmem_core_init`. call sites are `__nocfi`, so a `__nocfi` wrapper
around `kallrecon_klp` is safe on old cfi kernels.

```c
struct rwmem_resolver {
	unsigned long (*name_to_addr)(const char *name);
};
```

struct offsets are resolved once and cached through `Type_info` (btf
first, task anchor scan fallback). when layout discovery fails, layout
dependent calls return `-EOPNOTSUPP` (`rwmem_pid_list`,
`rwmem_get_cmdline`, `rwmem_find_pid`) or `-EFAULT` (page walk without
a resolvable `pgd`). `rwmem_query_maps` uses compile time fields and
does not depend on btf.

## What a build compiles in

`deps.mk` exposes the full object set, include paths (`lib`, `src`), and
transitive dependencies (`KernCall`, `Type_info`). the syscall transport
object does not patch any slot until `rwmem_sc_init` is called.

| group | objects | notes |
|---|---|---|
| core | `lib/rwmem.o lib/rwmem_req.o lib/rwmem_proc.o` | required, handle table, page walk, dispatch, pid and page inspection |
| ioremap | `lib/ioremap.o` | typed physical read and write (`RWMEM_IOMAP_MAX = 1 MB`) |
| dmabuf | `lib/dmabuf.o` | zero copy dma buf export (`MODULE_IMPORT_NS(DMA_BUF)`) |
| touch | `lib/touch.o` | multitouch injection, screen info, user touch block |
| syscall transport | `src/rwmem_sc.o` | optional reference `ni_syscall` slot channel |

required ccflags for full build: `-DCONFIG_TI_REMAP -DCONFIG_KERNSC_PATCH
-DCONFIG_KERNSC_DISCOVER`. optional make flag: `RWMEM_MAPS_FINDVMA=1`
(use `find_vma` as start on kernels older than 6.1).

## Lifecycle and transport

`rwmem_open` returns a handle id in `0..RWMEM_MAX_HANDLES-1` (64),
backed by a ring allocated `struct pid` reference. each call resolves
the task via `pid_task` at call time, so the target may exit or exec
between calls. `rwmem_close` drops the reference.

**int rwmem_core_init(const struct rwmem_resolver *res)**

store the resolver and initialize internal subsystems (touch pool and
kprobes). returns `-EINVAL` when `res` or `res->name_to_addr` is null.

**void rwmem_core_exit(void)**

tear down internal subsystems (including restoring any active touch
block) and drop the resolver.

**unsigned long rwmem_name_to_addr(const char *name)**

query the injected resolver for a kernel symbol. returns `0` when
uninitialized or unknown.

**long rwmem_dispatch(unsigned int cmd, unsigned long a0, unsigned long a1, unsigned long a2, unsigned long a3)**

protocol request table mapping `RWMEM_CMD_*` and four raw arguments
onto library functions. a transport authenticates the caller first,
then forwards here. returns `-ENOSYS` for an unknown command.

**int rwmem_sc_init(const char *key)** and
**void rwmem_sc_exit(void)**

reference syscall transport in `src/rwmem_sc.c`. selects a free
`ni_syscall` slot (`249`, then `42`, `18`, `415`, then leftmost scan),
answers root only with a matching key, and forwards to `rwmem_dispatch`.
returns `-EINVAL` on empty key, or the `KernCall` errno.

**int rwmem_open(pid_t pid)**,
**void rwmem_close(int id)** and
**struct pid *rwmem_handle_get(int id)**

open, release, or borrow a referenced `struct pid` from the handle
table. `rwmem_open` returns `-EINVAL` (`pid <= 0`), `-ESRCH` (no such
pid), or `-EBUSY` (table full).

## Memory access

all physical reads and writes walk every page table level checking
`*_none` and `*_bad`, require `pte_present` and `pfn_valid(pte_pfn())`,
and copy through `copy_from_kernel_nofault` / `copy_to_kernel_nofault`.

**ssize_t rwmem_read(int id, size_t vaddr, char __user *buf, size_t size)** and
**ssize_t rwmem_write(int id, size_t vaddr, const char __user *buf, size_t size)**

walk target pages and transfer through the direct map. returns bytes
moved (partial count once at least one page moved) or `-EINVAL` (null
buf, `size == 0`, or `size > RWMEM_MAX_TRANSFER` 16 mb), `-EBADF` (bad
handle), `-ENOMEM` (bounce page), `-EPERM` (read only page on non force
write), `-EFAULT` (unmapped or user copy failure), `-EIO` (physical
copy failure).

**ssize_t rwmem_read_force(int id, size_t vaddr, char __user *buf, size_t size)** and
**ssize_t rwmem_write_force(int id, size_t vaddr, const char __user *buf, size_t size)**

temporarily flip the target pte under `pte_offset_map_lock` and flush
tlb on restore: write sets `PTE_DBM` and clears `PTE_RDONLY`, read sets
`PTE_USER`. restores original pte on every exit path.

**ssize_t rwmem_vector(int id, struct rwmem_iovec __user *vec, size_t count, int mode)**

batch non force transfer over `count` iovecs (`RWMEM_VEC_READ` or
`RWMEM_VEC_WRITE`). returns total bytes moved (or partial total if any
byte moved), else negative errno.

**size_t rwmem_phy_addr(struct mm_struct *mm, size_t vaddr, pte_t **out_pte, pmd_t **out_pmd)**,
**int rwmem_pgd_off(u32 *out)** and
**int rw_safe_read(void *dst, const void *src, size_t sz)**

low level translation and nofault helpers reused across modules.
`rwmem_pgd_off` returns `-ENOENT` when neither btf nor anchor scan
provides `mm_struct.pgd`.

## Process inspection

**ssize_t rwmem_pid_list(pid_t __user *buf, size_t max)**

walk the task list from `init_task` and copy up to `max` pids. returns
count or `-EINVAL`, `-ENOMEM`, `-EOPNOTSUPP`, `-ENODATA`, `-ENOENT`,
`-EFAULT`.

**int rwmem_find_pid(const struct rwmem_find_pid_arg __user *arg)**

snapshot tasks under rcu, then read each candidate cmdline outside rcu
and compare `argv[0]` basename against `arg->name` (falling back to
`task->comm`). only pids above `arg->start` are considered, making the
call resumable as an iterator. returns `0` with `arg->pid` filled, or
`-EINVAL`, `-EFAULT`, `-ENODATA`, `-EOPNOTSUPP`, `-ENOENT`.

**ssize_t rwmem_query_maps(int id, struct rwmem_map __user *out, size_t max, unsigned long start)**

enumerate target vm areas starting at `start` (`vma_iter_init` +
`mas_find` on 6.1+, `mm->mmap` or `find_vma` on older kernels). each
`struct rwmem_map` carries `start`, `end`, `flags`, and a 256 byte
`path` resolved with `d_path`. returns entry count or negative errno.

**ssize_t rwmem_get_cmdline(int id, struct rwmem_cmdline __user *out)**

return `arg_start` and `arg_end` addresses of the target `mm`. read the
string bytes with `rwmem_read`.

**int rwmem_get_base(const struct rwmem_base_arg __user *arg)**

walk target vmas and match `dentry->d_name.name` against `arg->name`,
writing `vm_start` to `arg->out`. returns `0` or `-ENOENT`, `-EINVAL`,
`-EFAULT`, `-EBADF`, `-ESRCH`.

**int rwmem_page_info(const struct rwmem_page_arg __user *arg)**

translate `arg->vaddr` via `rwmem_phy_addr`, locate `struct page`
through arm64 vmemmap, and populate `pa`, `pfn`, `page`, `flags`,
`compound_head`, `refcount`, raw `_mapcount`, and `page_type` using btf
offsets (falling back to build header layout when btf is absent).
returns `0` or `-EINVAL`, `-EFAULT`, `-EBADF`, `-ESRCH`.

## Mapping and export

**int rwmem_remap(const struct rwmem_remap_arg __user *arg)**

map source physical pages into the caller mm at page aligned
`dst_vaddr` using a `VM_PFNMAP` special mapping and `remap_pfn_range`,
pinning pages with `get_page` until unmap. requires `mas_find` (6.1+),
returning `-EOPNOTSUPP` on older kernels.

**int rwmem_dmabuf_export(const struct rwmem_dmabuf_arg __user *arg)**

pin source pages (`get_page`), export a dma buf backed by `sg_table`
with fault driven mmap, and write the fd to `arg->out_fd`. requires
`MODULE_IMPORT_NS(DMA_BUF)`.

**int rwmem_ioremap_read(const struct rwmem_iomap_arg __user *arg)** and
**int rwmem_ioremap_write(const struct rwmem_iomap_arg __user *arg)**

map a physical range (up to `RWMEM_IOMAP_MAX` 1 mb) with runtime
resolved `get_vm_area` and `ioremap_page_range` using the requested
`enum rwmem_mem_type` (`NORMAL`, `NORMAL_TAGGED`, `NORMAL_NC`,
`NORMAL_WT`, `DEVICE_NGNRNE`, `DEVICE_NGNRE`, `DEVICE_GRE`,
`NORMAL_INC_OWB`). uses byte wise `readb`/`writeb` for device types and
`memcpy` for normal types, then unmaps. if `arg->pa` is zero, walks
`arg->handle` and `arg->vaddr` and writes the resolved `pa` back.
returns `0` or `-EINVAL`, `-EFAULT`, `-EBADF`, `-ESRCH`, `-ENOMEM`,
`-ENODATA`, `-EOPNOTSUPP`.

## Touch injection

**int rwmem_touch_init(void)**,
**void rwmem_touch_exit(void)** and
**int rwmem_touch(struct rwmem_touch_arg __user *arg)**

inject multitouch protocol b events into the detected touch `input_dev`
via resolved `input_handle_event`, synchronized by kprobes on
`input_event` and `input_inject_event` strictly filtered to
`dev == g_touch_dev`. each frame is queued atomically under a single
`event_lock` acquisition to avoid half frame tearing.

commands in `arg->cmd`:
- `RWMEM_TOUCH_DOWN (0)` / `RWMEM_TOUCH_MOVE (1)` / `RWMEM_TOUCH_UP (2)`:
  passing `arg->slot < 0` auto selects the highest free slot scanning
  down from `num_slots - 1` (avoiding low slots used by real fingers)
  and reuses it on subsequent move and up calls. each frame restores
  `ABS_MT_SLOT` to the prior active slot; `UP` only emits
  `BTN_TOUCH = 0` when no other active slot remains.
- `RWMEM_TOUCH_INFO (3)`: writes `max_x`, `max_y`, and `num_slots` back
  into `arg->x`, `arg->y`, and `arg->slot`.
- `RWMEM_TOUCH_BLOCK (4)`: when `arg->x != 0`, lifts all currently
  active non simulated user slots and skips incoming user `input_event`
  calls on the touch device (stripping pac and clearing `PSTATE.BTYPE`)
  while simulated events continue through `input_handle_event`.
  `arg->x == 0` (and `rwmem_touch_exit`) restores normal user touch.

returns `0` or `-EINVAL`, `-EFAULT`, `-ENODEV`, `-EOPNOTSUPP`.

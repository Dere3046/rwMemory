# rwMemory Userspace SDK

zero dependency userspace bindings for `rwMemory` (`rwMM`) over the
syscall channel (or any injected `Transport`). both the rust crate
(`sdk/rust`) and the single header c++17 library (`sdk/cpp/rwmem.hpp`)
share the same protocol contract, preserve exact kernel errnos, support
custom handshake slot ordering, and close handles automatically via raii.

## Transport and handshake

the reference kernel transport (`src/rwmem_sc.c`) patches a single
free `ni_syscall` slot and preserves `-ENOSYS` for every unauthorized
call (non root, wrong key, unknown command). never scan `0..511`
because live syscalls will execute.

handshake sends `SC_CMD_HELLO (0x1000)` with the module key and expects
`SC_MAGIC (0x53434831)`. default slot order is `[249, 42, 18, 415]`.
callers may override the order, key, or magic through `HandshakeConfig`:

- rust: `HandshakeConfig::new("rwmem").with_slots(&[42, 249, 18, 415])`
- c++: `rwmem::HandshakeConfig cfg; cfg.key = "rwmem"; cfg.slots = {42, 249, 18, 415};`

both sdks expose a `Transport` abstraction and `probe_handshake()`
helper so custom transports (socket, cdev, procfs) or mock transports
for host unit tests plug in cleanly.

builtin transports match the kernel `RWMEM_TRANSPORT` build flag:

- `syscall` (default): `SyscallTransport` with `HandshakeConfig`
- `sock`: `SockTransport` with `SockConfig` over `sc_sock` raw socket
  (`ioctl` `RWMEM_SOCK_IOC_CALL = 0xC0705201`, 112-byte `rwmem_sock_req`)
- `none`: library only mode without bundled transport

## Rust SDK (`sdk/rust`)

crate name `rwmem-sdk`, pure `std` + raw `syscall`, zero external
crates.

```rust
use rwmem_sdk::{Client, HandshakeConfig, MemType};

let cfg = HandshakeConfig::new("rwmem").with_slots(&[42, 249, 18, 415]);
let client = Client::connect_with(&cfg)?;
let proc = client.open(pid)?;

let base = proc.find_module_base("libdemo.so")?;
let target = proc.read_chain(base + 0x1000, &[0x0, 0x10])?;
let val: u32 = proc.read(target)?;
proc.write(target, &(val + 1))?;

let info = client.touch_info()?;
client.touch_block(true)?;
client.touch_block(false)?;
```

- `Client`: `new`, `connect`, `connect_with`, `connect_sock`,
  `connect_sock_with`, `transport`, `open`, `pid_list`, `find_pid`,
  `find_all_pids`, `touch`, `touch_info`, `touch_block`,
  `touch_block_guard`, `tap`, `swipe`, `iomap_read_pa`, `iomap_write_pa`,
  `stealth_stat`, `stealth_poll`, `hide_dir`, `hide_proc`, `hide_proc_guard`
- `Process<'a, T>` (`Drop` sends `CLOSE`; `close(self)` returns errors):
  `handle`, `info`, `is_alive`, `read_bytes`, `write_bytes`, `read_force`,
  `write_force`, `read<V>`, `write<V>`, `vector_read`, `vector_write`,
  `query_maps`, `find_module_base`, `cmdline`, `page_info`, `remap`,
  `dmabuf_export` (`OwnedFd`), `iomap_read`, `iomap_write`,
  `ghost_alloc` (`GhostMem`), `uxn_arm` (`UxnRule`), `hwbp_arm` /
  `hwbp_arm_tramp` (`HwbpRule`), `read_chain`, `read_cstring`,
  `scan_pattern`
- errors: `RwMemError` (`Errno(i32)`, `HandshakeFailed`, `InvalidArg`,
  `NotFound`, `PartialTransfer`)

## C++17 SDK (`sdk/cpp/rwmem.hpp`)

single header, zero external dependencies, `namespace rwmem`.
`static_assert` verifies `MapEntry` (280 bytes) and `FindPidArg`
(72 bytes) against `lib/rwmem_proto.h`.

```cpp
#include "rwmem.hpp"

rwmem::HandshakeConfig cfg;
cfg.key = "rwmem";
cfg.slots = {42, 249, 18, 415};

auto client = rwmem::Client::connect(cfg);
if (!client) return client.err;

auto proc = client.value.open(pid);
if (!proc) return proc.err;

auto val = proc.value.read<uint32_t>(addr);
if (val) proc.value.write<uint32_t>(addr, val.value + 1);

auto tinfo = client.value.touch_info();
client.value.touch_block(true);
client.value.touch_block(false);
```

- `Result<T>` and `Status` carry `int err` (`0` on success, negative
  kernel errno on failure).
- `Process` and `DmaBuf` are move only raii wrappers that close their
  kernel handle or file descriptor on destruction.
- full api parity with `rwmem-sdk` (`Client` and `Process` methods).

## Command table

syscall register layout: `regs[0] = key`, `regs[1] = cmd`,
`regs[2..5] = a0..a3`.

| command | value | args (`a0..a3`) |
|---|---|---|
| `SC_CMD_HELLO` | `0x1000` | returns `SC_MAGIC` (`0x53434831`) |
| `OPEN` | `0x1001` | `a0 = pid` -> handle id |
| `READ` / `WRITE` | `0x1002` / `0x1003` | `a0 = handle, a1 = vaddr, a2 = size, a3 = buf` |
| `CLOSE` | `0x1004` | `a0 = handle` |
| `PID_LIST` | `0x1100` | `a1 = buf, a2 = max` |
| `QUERY_MAPS` | `0x1101` | `a0 = handle, a1 = MapEntry*, a2 = max, a3 = start` |
| `GET_CMDLINE` | `0x1102` | `a0 = handle, a1 = CmdlineRange*` |
| `FIND_PID` | `0x1103` | `a0 = FindPidArg*` |
| `PAGE_INFO` | `0x1104` | `a0 = PageArg*` |
| `PROC_INFO` | `0x1105` | `a0 = ProcInfoArg*` |
| `READ_FORCE` / `WRITE_FORCE` | `0x1200` / `0x1201` | same layout as `READ` / `WRITE` |
| `VECTOR` | `0x1202` | `a0 = handle, a1 = Iovec*, a2 = count, a3 = mode` |
| `REMAP` | `0x1400` | `a0 = RemapArg*` |
| `GET_BASE` | `0x1500` | `a0 = BaseArg*` |
| `TOUCH` | `0x1600` | `a0 = TouchArg*` (`0 down, 1 move, 2 up, 3 info, 4 block`) |
| `DMABUF` | `0x1700` | `a0 = DmabufArg*` |
| `IOMAP_READ` / `IOMAP_WRITE` | `0x1800` / `0x1801` | `a0 = IomapArg*` (`MemType` `0..7`) |
| `GHOST_ALLOC` / `GHOST_WRITE` / `GHOST_FREE` | `0x1900` / `0x1901` / `0x1902` | `a0 = GhostArg*` (or `id` for `FREE`) |
| `UXN_ARM` / `UXN_DISARM` | `0x1A00` / `0x1A01` | `a0 = UxnArg*` (or `id` for `DISARM`) |
| `HWBP_ARM` / `HWBP_DISARM` | `0x1A02` / `0x1A03` | `a0 = HwbpArg*` (or `id` for `DISARM`) |
| `STEALTH_STAT` | `0x1A04` | `a0 = StealthStat*` |
| `STEALTH_POLL` | `0x1A05` | `a0 = StealthPollArg*` (drains `StealthEvent` ring; `SockTransport::recv_event` receives `irq_work` push) |
| `HIDE_DIR` | `0x1B00` | `a0 = HideDirArg*` |
| `HIDE_PROC` | `0x1B01` | `a0 = HideProcArg*` |

`MemType` values: `0 Normal`, `1 NormalTagged`, `2 NormalNc`,
`3 NormalWt`, `4 DeviceNgnrne`, `5 DeviceNgnre`, `6 DeviceGre`,
`7 NormalIncOwb`.

## Examples and integration

- rust apps can live directly under `sdk/rust/src/bin/<name>.rs`
  (`cargo build --release --bin <name>`) or depend on
  `rwmem-sdk = { path = "..." }` from another crate.
- c++17 apps include `sdk/cpp/rwmem.hpp` directly with no extra
  libraries or build steps.
- `User/attacker-rs`: rust cli example depending on `../../sdk/rust`.
  usage: `rwmem-attacker <pid> <hex_addr> [key] [slot1,slot2,...]`.

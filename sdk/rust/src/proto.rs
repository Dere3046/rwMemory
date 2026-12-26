// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

pub const SC_CMD_HELLO: u32 = 0x1000;
pub const SC_MAGIC: usize = 0x5343_4831;
pub const SC_SOCK_PROTO: i32 = 0x53;
pub const SC_SOCK_LEVEL: i32 = 0x5343;
pub const SC_SOCK_OPT_HELLO: i32 = 0x1000;
pub const RWMEM_SOCK_IOC_CALL: u64 = 0xC070_5201;
pub const RWMEM_KEY_MAX: usize = 64;

pub const RWMEM_CMD_OPEN: u32 = 0x1001;
pub const RWMEM_CMD_READ: u32 = 0x1002;
pub const RWMEM_CMD_WRITE: u32 = 0x1003;
pub const RWMEM_CMD_CLOSE: u32 = 0x1004;

pub const RWMEM_CMD_PID_LIST: u32 = 0x1100;
pub const RWMEM_CMD_QUERY_MAPS: u32 = 0x1101;
pub const RWMEM_CMD_GET_CMDLINE: u32 = 0x1102;
pub const RWMEM_CMD_FIND_PID: u32 = 0x1103;
pub const RWMEM_CMD_PAGE_INFO: u32 = 0x1104;
pub const RWMEM_CMD_PROC_INFO: u32 = 0x1105;

pub const RWMEM_CMD_READ_FORCE: u32 = 0x1200;
pub const RWMEM_CMD_WRITE_FORCE: u32 = 0x1201;
pub const RWMEM_CMD_VECTOR: u32 = 0x1202;

pub const RWMEM_CMD_REMAP: u32 = 0x1400;
pub const RWMEM_CMD_GET_BASE: u32 = 0x1500;
pub const RWMEM_CMD_TOUCH: u32 = 0x1600;
pub const RWMEM_CMD_DMABUF: u32 = 0x1700;
pub const RWMEM_CMD_IOMAP_READ: u32 = 0x1800;
pub const RWMEM_CMD_IOMAP_WRITE: u32 = 0x1801;

pub const RWMEM_CMD_GHOST_ALLOC: u32 = 0x1900;
pub const RWMEM_CMD_GHOST_WRITE: u32 = 0x1901;
pub const RWMEM_CMD_GHOST_FREE: u32 = 0x1902;

pub const RWMEM_CMD_UXN_ARM: u32 = 0x1A00;
pub const RWMEM_CMD_UXN_DISARM: u32 = 0x1A01;
pub const RWMEM_CMD_HWBP_ARM: u32 = 0x1A02;
pub const RWMEM_CMD_HWBP_DISARM: u32 = 0x1A03;
pub const RWMEM_CMD_STEALTH_STAT: u32 = 0x1A04;
pub const RWMEM_CMD_STEALTH_POLL: u32 = 0x1A05;

pub const RWMEM_CMD_HIDE_DIR: u32 = 0x1B00;
pub const RWMEM_CMD_HIDE_PROC: u32 = 0x1B01;

pub const RWMEM_MAX_TRANSFER: usize = 16 << 20;
pub const RWMEM_IOMAP_MAX: usize = 1 << 20;
pub const RWMEM_GHOST_MAX: usize = 16 << 12;
pub const RWMEM_PAGE_INSNS: usize = 1024;
pub const RWMEM_HWBP_F_SPOOF_PTRACE: u32 = 1 << 0;
pub const RWMEM_HWBP_F_TRAMP: u32 = 1 << 1;
pub const RWMEM_STEALTH_EV_UXN: u32 = 1;
pub const RWMEM_STEALTH_EV_HWBP_ENTRY: u32 = 2;
pub const RWMEM_STEALTH_EV_HWBP_RET: u32 = 3;
pub const RWMEM_STEALTH_EV_PTRACE: u32 = 4;
pub const RWMEM_MAP_PATH_MAX: usize = 256;
pub const RWMEM_MAPS_MAX: usize = 256;
pub const RWMEM_MAX_HANDLES: usize = 64;

pub const DEFAULT_HANDSHAKE_SLOTS: [isize; 4] = [249, 42, 18, 415];

#[repr(i32)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum MemType {
    Normal = 0,
    NormalTagged = 1,
    NormalNc = 2,
    NormalWt = 3,
    DeviceNgnrne = 4,
    DeviceNgnre = 5,
    DeviceGre = 6,
    NormalIncOwb = 7,
}

#[repr(i32)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TouchCmd {
    Down = 0,
    Move = 1,
    Up = 2,
    Info = 3,
    Block = 4,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct RwmemSockReq {
    pub key: [u8; RWMEM_KEY_MAX],
    pub cmd: u32,
    pub pad: u32,
    pub a0: u64,
    pub a1: u64,
    pub a2: u64,
    pub a3: u64,
    pub ret: i64,
}

const _: () = assert!(std::mem::size_of::<RwmemSockReq>() == 112);

impl Default for RwmemSockReq {
    fn default() -> Self {
        Self {
            key: [0u8; RWMEM_KEY_MAX],
            cmd: 0,
            pad: 0,
            a0: 0,
            a1: 0,
            a2: 0,
            a3: 0,
            ret: 0,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SwipeSpec {
    pub from_x: i32,
    pub from_y: i32,
    pub to_x: i32,
    pub to_y: i32,
    pub steps: u32,
    pub duration_ms: u64,
    pub slot: i32,
}

impl Default for SwipeSpec {
    fn default() -> Self {
        Self {
            from_x: 0,
            from_y: 0,
            to_x: 0,
            to_y: 0,
            steps: 10,
            duration_ms: 200,
            slot: -1,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct TouchInfo {
    pub max_x: i32,
    pub max_y: i32,
    pub num_slots: i32,
}

#[repr(i32)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum VecMode {
    Read = 0,
    Write = 1,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct RwmemRemapArg {
    pub handle: i32,
    pub src_vaddr: u64,
    pub dst_vaddr: u64,
    pub size: usize,
    pub writable: i32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct RwmemBaseArg {
    pub handle: i32,
    pub out: u64,
    pub name: [u8; 64],
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct RwmemTouchArg {
    pub cmd: i32,
    pub x: i32,
    pub y: i32,
    pub slot: i32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct RwmemDmabufArg {
    pub handle: i32,
    pub vaddr: u64,
    pub size: usize,
    pub out_fd: i32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct RwmemMap {
    pub start: u64,
    pub end: u64,
    pub flags: u64,
    pub path: [u8; RWMEM_MAP_PATH_MAX],
}

impl Default for RwmemMap {
    fn default() -> Self {
        Self {
            start: 0,
            end: 0,
            flags: 0,
            path: [0u8; RWMEM_MAP_PATH_MAX],
        }
    }
}

impl RwmemMap {
    pub fn path_str(&self) -> String {
        let end = self
            .path
            .iter()
            .position(|&b| b == 0)
            .unwrap_or(self.path.len());
        String::from_utf8_lossy(&self.path[..end]).into_owned()
    }
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct RwmemIovec {
    pub vaddr: u64,
    pub size: u64,
    pub buf: u64,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemCmdline {
    pub arg_start: u64,
    pub arg_end: u64,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct RwmemFindPidArg {
    pub name: [u8; 64],
    pub start: i32,
    pub pid: i32,
}

impl Default for RwmemFindPidArg {
    fn default() -> Self {
        Self {
            name: [0u8; 64],
            start: 0,
            pid: 0,
        }
    }
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemPage {
    pub pa: u64,
    pub pfn: u64,
    pub page: u64,
    pub flags: u64,
    pub compound_head: u64,
    pub refcount: i32,
    pub mapcount: i32,
    pub page_type: u32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemPageArg {
    pub handle: i32,
    pub vaddr: u64,
    pub info: RwmemPage,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemIomapArg {
    pub handle: i32,
    pub vaddr: u64,
    pub pa: u64,
    pub buf: u64,
    pub size: usize,
    pub mem_type: i32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemGhostArg {
    pub handle: i32,
    pub id: i32,
    pub va: u64,
    pub buf: u64,
    pub size: usize,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemUxnArg {
    pub handle: i32,
    pub id: i32,
    pub orig_page: u64,
    pub recomp_page: u64,
    pub offset_map_ptr: u64,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemHwbpArg {
    pub handle: i32,
    pub id: i32,
    pub target_addr: u64,
    pub tramp_addr: u64,
    pub resume_addr: u64,
    pub ret_delta: i32,
    pub flags: u32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemStealthStat {
    pub uxn_hits: u64,
    pub hwbp_entry_hits: u64,
    pub hwbp_ret_hits: u64,
    pub ptrace_spoof_hits: u64,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemStealthEvent {
    pub ts_ns: u64,
    pub pc: u64,
    pub lr: u64,
    pub x0: u64,
    pub ev_type: u32,
    pub pid: u32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemStealthPollArg {
    pub buf: u64,
    pub max: u32,
    pub count: u32,
    pub dropped: u32,
    pub pad: u32,
}

const _: () = assert!(std::mem::size_of::<RwmemGhostArg>() == 32);
const _: () = assert!(std::mem::size_of::<RwmemUxnArg>() == 32);
const _: () = assert!(std::mem::size_of::<RwmemHwbpArg>() == 40);
const _: () = assert!(std::mem::size_of::<RwmemStealthStat>() == 32);
const _: () = assert!(std::mem::size_of::<RwmemStealthEvent>() == 40);
const _: () = assert!(std::mem::size_of::<RwmemStealthPollArg>() == 24);

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemProcInfo {
    pub pid: i32,
    pub tgid: i32,
    pub ppid: i32,
    pub uid: u32,
    pub euid: u32,
    pub prio: i32,
    pub alive: i32,
    pub has_mm: i32,
    pub comm: [u8; 16],
}

impl RwmemProcInfo {
    pub fn comm_str(&self) -> String {
        let end = self
            .comm
            .iter()
            .position(|&b| b == 0)
            .unwrap_or(self.comm.len());
        String::from_utf8_lossy(&self.comm[..end]).into_owned()
    }
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemProcInfoArg {
    pub handle: i32,
    pub pad: i32,
    pub info: RwmemProcInfo,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct RwmemHideDirArg {
    pub name: [u8; 64],
    pub hide: i32,
    pub pad: i32,
}

impl Default for RwmemHideDirArg {
    fn default() -> Self {
        Self {
            name: [0u8; 64],
            hide: 0,
            pad: 0,
        }
    }
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct RwmemHideProcArg {
    pub pid: i32,
    pub hide: i32,
}

const _: () = assert!(std::mem::size_of::<RwmemProcInfo>() == 48);
const _: () = assert!(std::mem::size_of::<RwmemProcInfoArg>() == 56);
const _: () = assert!(std::mem::size_of::<RwmemHideDirArg>() == 72);
const _: () = assert!(std::mem::size_of::<RwmemHideProcArg>() == 8);

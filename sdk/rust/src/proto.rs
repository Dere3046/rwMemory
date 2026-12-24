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

pub const RWMEM_CMD_READ_FORCE: u32 = 0x1200;
pub const RWMEM_CMD_WRITE_FORCE: u32 = 0x1201;
pub const RWMEM_CMD_VECTOR: u32 = 0x1202;

pub const RWMEM_CMD_REMAP: u32 = 0x1400;
pub const RWMEM_CMD_GET_BASE: u32 = 0x1500;
pub const RWMEM_CMD_TOUCH: u32 = 0x1600;
pub const RWMEM_CMD_DMABUF: u32 = 0x1700;
pub const RWMEM_CMD_IOMAP_READ: u32 = 0x1800;
pub const RWMEM_CMD_IOMAP_WRITE: u32 = 0x1801;

pub const RWMEM_MAX_TRANSFER: usize = 16 << 20;
pub const RWMEM_IOMAP_MAX: usize = 1 << 20;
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

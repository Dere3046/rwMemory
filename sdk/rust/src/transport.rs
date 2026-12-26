// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

use std::ffi::CString;

use crate::error::RwMemError;
use crate::proto::{
    RwmemSockReq, RwmemStealthEvent, DEFAULT_HANDSHAKE_SLOTS, RWMEM_SOCK_IOC_CALL, SC_CMD_HELLO,
    SC_MAGIC, SC_SOCK_LEVEL, SC_SOCK_OPT_HELLO, SC_SOCK_PROTO,
};

const SOCK_RAW: i32 = 3;
const MSG_DONTWAIT: i32 = 0x40;
const EAGAIN: i32 = 11;

extern "C" {
    fn syscall(num: isize, ...) -> isize;
    fn socket(domain: i32, ty: i32, protocol: i32) -> i32;
    fn getsockopt(fd: i32, level: i32, optname: i32, optval: *mut i32, optlen: *mut u32) -> i32;
    fn ioctl(fd: i32, request: u64, ...) -> i32;
    fn recv(fd: i32, buf: *mut std::ffi::c_void, len: usize, flags: i32) -> isize;
    fn close(fd: i32) -> i32;
}

pub trait Transport {
    fn call(
        &self,
        cmd: u32,
        a0: usize,
        a1: usize,
        a2: usize,
        a3: usize,
    ) -> Result<usize, RwMemError>;
}

#[derive(Debug, Clone)]
pub struct HandshakeConfig {
    pub key: String,
    pub slots: Vec<isize>,
    pub magic: usize,
}

impl Default for HandshakeConfig {
    fn default() -> Self {
        Self {
            key: String::from("rwmem"),
            slots: DEFAULT_HANDSHAKE_SLOTS.to_vec(),
            magic: SC_MAGIC,
        }
    }
}

impl HandshakeConfig {
    pub fn new(key: impl Into<String>) -> Self {
        Self {
            key: key.into(),
            slots: DEFAULT_HANDSHAKE_SLOTS.to_vec(),
            magic: SC_MAGIC,
        }
    }

    pub fn with_slots(mut self, slots: &[isize]) -> Self {
        self.slots = slots.to_vec();
        self
    }

    pub fn with_magic(mut self, magic: usize) -> Self {
        self.magic = magic;
        self
    }
}

pub fn probe_handshake<F>(slots: &[isize], magic: usize, mut probe: F) -> Result<isize, RwMemError>
where
    F: FnMut(isize) -> Option<usize>,
{
    if slots.is_empty() {
        return Err(RwMemError::InvalidArg("handshake slot list is empty"));
    }
    for &slot in slots {
        if probe(slot) == Some(magic) {
            return Ok(slot);
        }
    }
    Err(RwMemError::HandshakeFailed)
}

#[derive(Debug, Clone)]
pub struct SyscallTransport {
    slot: isize,
    key: CString,
}

impl SyscallTransport {
    pub fn connect(key: &str) -> Result<Self, RwMemError> {
        let cfg = HandshakeConfig::new(key);
        Self::connect_with(&cfg)
    }

    pub fn connect_with(cfg: &HandshakeConfig) -> Result<Self, RwMemError> {
        let key = CString::new(cfg.key.as_str())
            .map_err(|_| RwMemError::InvalidArg("key contains interior nul byte"))?;
        let slot = probe_handshake(&cfg.slots, cfg.magic, |cand| {
            // SAFETY: key is a valid NUL-terminated CString living across the syscall.
            let ret = unsafe {
                syscall(
                    cand,
                    key.as_ptr(),
                    usize::try_from(SC_CMD_HELLO).ok()?,
                    0usize,
                    0usize,
                    0usize,
                    0usize,
                )
            };
            if ret == -1 {
                None
            } else {
                usize::try_from(ret).ok()
            }
        })?;
        Ok(Self { slot, key })
    }

    pub fn from_raw(slot: isize, key: &str) -> Result<Self, RwMemError> {
        let key = CString::new(key)
            .map_err(|_| RwMemError::InvalidArg("key contains interior nul byte"))?;
        Ok(Self { slot, key })
    }

    pub fn slot(&self) -> isize {
        self.slot
    }
}

impl Transport for SyscallTransport {
    fn call(
        &self,
        cmd: u32,
        a0: usize,
        a1: usize,
        a2: usize,
        a3: usize,
    ) -> Result<usize, RwMemError> {
        // SAFETY: self.key is a valid NUL-terminated CString; arguments match rwmem syscall ABI.
        let ret = unsafe { syscall(self.slot, self.key.as_ptr(), cmd as usize, a0, a1, a2, a3) };
        if ret == -1 {
            let err = std::io::Error::last_os_error().raw_os_error().unwrap_or(5);
            return Err(RwMemError::Errno(err));
        }
        usize::try_from(ret).map_err(|_| RwMemError::Errno(5))
    }
}

#[derive(Debug, Clone)]
pub struct SockConfig {
    pub key: String,
    pub families: Vec<i32>,
    pub protocol: i32,
    pub magic: usize,
}

impl Default for SockConfig {
    fn default() -> Self {
        Self {
            key: String::from("rwmem"),
            families: (12..46).collect(),
            protocol: SC_SOCK_PROTO,
            magic: SC_MAGIC,
        }
    }
}

impl SockConfig {
    pub fn new(key: impl Into<String>) -> Self {
        Self {
            key: key.into(),
            ..Self::default()
        }
    }

    pub fn with_families(mut self, families: &[i32]) -> Self {
        self.families = families.to_vec();
        self
    }

    pub fn with_protocol(mut self, protocol: i32) -> Self {
        self.protocol = protocol;
        self
    }

    pub fn with_magic(mut self, magic: usize) -> Self {
        self.magic = magic;
        self
    }
}

#[derive(Debug)]
pub struct SockTransport {
    fd: i32,
    family: i32,
    key: [u8; 64],
}

impl SockTransport {
    pub fn connect(key: &str) -> Result<Self, RwMemError> {
        Self::connect_with(&SockConfig::new(key))
    }

    pub fn connect_with(cfg: &SockConfig) -> Result<Self, RwMemError> {
        if cfg.key.is_empty() || cfg.key.len() >= 64 {
            return Err(RwMemError::InvalidArg("key length must be 1..63"));
        }
        if cfg.families.is_empty() {
            return Err(RwMemError::InvalidArg("socket family list is empty"));
        }
        let mut key = [0u8; 64];
        key[..cfg.key.len()].copy_from_slice(cfg.key.as_bytes());

        for &fam in &cfg.families {
            // SAFETY: plain socket syscall wrapper.
            let fd = unsafe { socket(fam, SOCK_RAW, cfg.protocol) };
            if fd < 0 {
                continue;
            }
            let mut val: i32 = 0;
            let mut len: u32 = u32::try_from(std::mem::size_of::<i32>())
                .map_err(|_| RwMemError::InvalidArg("socklen overflow"))?;
            // SAFETY: val and len point to valid stack scalars.
            let ok = unsafe { getsockopt(fd, SC_SOCK_LEVEL, SC_SOCK_OPT_HELLO, &mut val, &mut len) };
            if ok != 0 || usize::try_from(val).ok() != Some(cfg.magic) {
                // SAFETY: fd is owned locally and open.
                unsafe { close(fd) };
                continue;
            }
            let cand = Self { fd, family: fam, key };
            if cand.call(SC_CMD_HELLO, 0, 0, 0, 0) == Ok(cfg.magic) {
                return Ok(cand);
            }
        }
        Err(RwMemError::HandshakeFailed)
    }

    pub fn family(&self) -> i32 {
        self.family
    }

    pub fn raw_fd(&self) -> i32 {
        self.fd
    }

    pub fn recv_event(&self, nonblock: bool) -> Result<Option<RwmemStealthEvent>, RwMemError> {
        let mut ev = RwmemStealthEvent::default();
        let flags = if nonblock { MSG_DONTWAIT } else { 0 };
        // SAFETY: self.fd is open and ev is a valid #[repr(C)] 40-byte struct.
        let n = unsafe {
            recv(
                self.fd,
                (&mut ev as *mut RwmemStealthEvent).cast(),
                std::mem::size_of::<RwmemStealthEvent>(),
                flags,
            )
        };
        if n < 0 {
            let err = std::io::Error::last_os_error().raw_os_error().unwrap_or(5);
            if err == EAGAIN {
                return Ok(None);
            }
            return Err(RwMemError::Errno(err));
        }
        if usize::try_from(n).ok() != Some(std::mem::size_of::<RwmemStealthEvent>()) {
            return Err(RwMemError::Errno(5));
        }
        Ok(Some(ev))
    }
}

impl Drop for SockTransport {
    fn drop(&mut self) {
        if self.fd >= 0 {
            // SAFETY: self.fd is owned uniquely by this SockTransport.
            unsafe { close(self.fd) };
            self.fd = -1;
        }
    }
}

impl Transport for SockTransport {
    fn call(
        &self,
        cmd: u32,
        a0: usize,
        a1: usize,
        a2: usize,
        a3: usize,
    ) -> Result<usize, RwMemError> {
        let mut req = RwmemSockReq {
            key: self.key,
            cmd,
            pad: 0,
            a0: a0 as u64,
            a1: a1 as u64,
            a2: a2 as u64,
            a3: a3 as u64,
            ret: 0,
        };
        // SAFETY: self.fd is open and req is a valid #[repr(C)] 112-byte struct.
        let rc = unsafe { ioctl(self.fd, RWMEM_SOCK_IOC_CALL, &mut req as *mut RwmemSockReq) };
        if rc < 0 {
            let err = std::io::Error::last_os_error().raw_os_error().unwrap_or(5);
            return Err(RwMemError::Errno(err));
        }
        if req.ret < 0 {
            let err = i32::try_from(-req.ret).unwrap_or(5);
            return Err(RwMemError::Errno(err));
        }
        usize::try_from(req.ret).map_err(|_| RwMemError::Errno(5))
    }
}

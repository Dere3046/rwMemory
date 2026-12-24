// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

use std::mem::size_of;
use std::os::fd::{FromRawFd, OwnedFd};

use crate::error::RwMemError;
use crate::proto::{
    MemType, RwmemBaseArg, RwmemCmdline, RwmemDmabufArg, RwmemIomapArg, RwmemIovec, RwmemMap,
    RwmemPage, RwmemPageArg, RwmemRemapArg, VecMode, RWMEM_CMD_CLOSE, RWMEM_CMD_DMABUF,
    RWMEM_CMD_GET_BASE, RWMEM_CMD_GET_CMDLINE, RWMEM_CMD_IOMAP_READ, RWMEM_CMD_IOMAP_WRITE,
    RWMEM_CMD_PAGE_INFO, RWMEM_CMD_QUERY_MAPS, RWMEM_CMD_READ, RWMEM_CMD_READ_FORCE,
    RWMEM_CMD_REMAP, RWMEM_CMD_VECTOR, RWMEM_CMD_WRITE, RWMEM_CMD_WRITE_FORCE, RWMEM_IOMAP_MAX,
    RWMEM_MAX_TRANSFER,
};
use crate::transport::Transport;

pub struct Process<'a, T: Transport> {
    transport: &'a T,
    handle: i32,
    closed: bool,
}

impl<'a, T: Transport> Process<'a, T> {
    pub(crate) fn new(transport: &'a T, handle: i32) -> Self {
        Self {
            transport,
            handle,
            closed: false,
        }
    }

    pub fn handle(&self) -> i32 {
        self.handle
    }

    pub fn close(mut self) -> Result<(), RwMemError> {
        self.closed = true;
        let raw = usize::try_from(self.handle).map_err(|_| RwMemError::InvalidArg("bad handle"))?;
        self.transport.call(RWMEM_CMD_CLOSE, raw, 0, 0, 0)?;
        Ok(())
    }

    fn raw_handle(&self) -> Result<usize, RwMemError> {
        usize::try_from(self.handle).map_err(|_| RwMemError::InvalidArg("bad handle"))
    }

    fn rw_call(&self, cmd: u32, vaddr: u64, ptr: usize, len: usize) -> Result<usize, RwMemError> {
        if len == 0 {
            return Ok(0);
        }
        if len > RWMEM_MAX_TRANSFER {
            return Err(RwMemError::InvalidArg("transfer exceeds RWMEM_MAX_TRANSFER"));
        }
        let h = self.raw_handle()?;
        let va = usize::try_from(vaddr).map_err(|_| RwMemError::InvalidArg("vaddr overflow"))?;
        self.transport.call(cmd, h, va, len, ptr)
    }

    pub fn read_bytes(&self, vaddr: u64, buf: &mut [u8]) -> Result<usize, RwMemError> {
        self.rw_call(RWMEM_CMD_READ, vaddr, buf.as_mut_ptr() as usize, buf.len())
    }

    pub fn write_bytes(&self, vaddr: u64, data: &[u8]) -> Result<usize, RwMemError> {
        self.rw_call(RWMEM_CMD_WRITE, vaddr, data.as_ptr() as usize, data.len())
    }

    pub fn read_force(&self, vaddr: u64, buf: &mut [u8]) -> Result<usize, RwMemError> {
        self.rw_call(
            RWMEM_CMD_READ_FORCE,
            vaddr,
            buf.as_mut_ptr() as usize,
            buf.len(),
        )
    }

    pub fn write_force(&self, vaddr: u64, data: &[u8]) -> Result<usize, RwMemError> {
        self.rw_call(
            RWMEM_CMD_WRITE_FORCE,
            vaddr,
            data.as_ptr() as usize,
            data.len(),
        )
    }

    pub fn read<V: Copy + Default>(&self, vaddr: u64) -> Result<V, RwMemError> {
        let mut val = V::default();
        let len = size_of::<V>();
        // SAFETY: V is Copy and initialized via Default; we treat its backing bytes as &mut [u8].
        let bytes = unsafe { std::slice::from_raw_parts_mut((&mut val as *mut V).cast::<u8>(), len) };
        let got = self.read_bytes(vaddr, bytes)?;
        if got != len {
            return Err(RwMemError::PartialTransfer {
                transferred: got,
                expected: len,
            });
        }
        Ok(val)
    }

    pub fn write<V: Copy>(&self, vaddr: u64, val: &V) -> Result<(), RwMemError> {
        let len = size_of::<V>();
        // SAFETY: reading initialized bytes of &V for the duration of the syscall.
        let bytes = unsafe { std::slice::from_raw_parts((val as *const V).cast::<u8>(), len) };
        let put = self.write_bytes(vaddr, bytes)?;
        if put != len {
            return Err(RwMemError::PartialTransfer {
                transferred: put,
                expected: len,
            });
        }
        Ok(())
    }

    pub fn vector_read(&self, iovecs: &mut [RwmemIovec]) -> Result<usize, RwMemError> {
        if iovecs.is_empty() {
            return Ok(0);
        }
        let h = self.raw_handle()?;
        self.transport.call(
            RWMEM_CMD_VECTOR,
            h,
            iovecs.as_mut_ptr() as usize,
            iovecs.len(),
            VecMode::Read as usize,
        )
    }

    pub fn vector_write(&self, iovecs: &[RwmemIovec]) -> Result<usize, RwMemError> {
        if iovecs.is_empty() {
            return Ok(0);
        }
        let h = self.raw_handle()?;
        self.transport.call(
            RWMEM_CMD_VECTOR,
            h,
            iovecs.as_ptr() as usize,
            iovecs.len(),
            VecMode::Write as usize,
        )
    }

    pub fn query_maps(&self, start: u64, max: usize) -> Result<Vec<RwmemMap>, RwMemError> {
        if max == 0 {
            return Ok(Vec::new());
        }
        let h = self.raw_handle()?;
        let start_va = usize::try_from(start).map_err(|_| RwMemError::InvalidArg("start overflow"))?;
        let mut buf = vec![RwmemMap::default(); max];
        let count = self.transport.call(
            RWMEM_CMD_QUERY_MAPS,
            h,
            buf.as_mut_ptr() as usize,
            max,
            start_va,
        )?;
        buf.truncate(count.min(max));
        Ok(buf)
    }

    pub fn find_module_base(&self, name: &str) -> Result<u64, RwMemError> {
        if name.is_empty() {
            return Err(RwMemError::InvalidArg("module name must not be empty"));
        }
        let mut arg = RwmemBaseArg {
            handle: self.handle,
            out: 0,
            name: [0u8; 64],
        };
        let copy_len = name.len().min(arg.name.len() - 1);
        arg.name[..copy_len].copy_from_slice(&name.as_bytes()[..copy_len]);
        self.transport.call(
            RWMEM_CMD_GET_BASE,
            (&mut arg as *mut RwmemBaseArg) as usize,
            0,
            0,
            0,
        )?;
        if arg.out == 0 {
            return Err(RwMemError::NotFound);
        }
        Ok(arg.out)
    }

    pub fn cmdline(&self) -> Result<String, RwMemError> {
        let h = self.raw_handle()?;
        let mut cl = RwmemCmdline::default();
        self.transport.call(
            RWMEM_CMD_GET_CMDLINE,
            h,
            (&mut cl as *mut RwmemCmdline) as usize,
            0,
            0,
        )?;
        if cl.arg_end <= cl.arg_start {
            return Ok(String::new());
        }
        let len = usize::try_from(cl.arg_end - cl.arg_start)
            .map_err(|_| RwMemError::InvalidArg("cmdline length overflow"))?
            .min(4096);
        let mut buf = vec![0u8; len];
        let got = self.read_bytes(cl.arg_start, &mut buf)?;
        buf.truncate(got);
        let end = buf.iter().position(|&b| b == 0).unwrap_or(buf.len());
        Ok(String::from_utf8_lossy(&buf[..end]).into_owned())
    }

    pub fn page_info(&self, vaddr: u64) -> Result<RwmemPage, RwMemError> {
        let mut arg = RwmemPageArg {
            handle: self.handle,
            vaddr,
            info: RwmemPage::default(),
        };
        self.transport.call(
            RWMEM_CMD_PAGE_INFO,
            (&mut arg as *mut RwmemPageArg) as usize,
            0,
            0,
            0,
        )?;
        Ok(arg.info)
    }

    pub fn remap(
        &self,
        src_vaddr: u64,
        dst_vaddr: u64,
        size: usize,
        writable: bool,
    ) -> Result<(), RwMemError> {
        let mut arg = RwmemRemapArg {
            handle: self.handle,
            src_vaddr,
            dst_vaddr,
            size,
            writable: i32::from(writable),
        };
        self.transport.call(
            RWMEM_CMD_REMAP,
            (&mut arg as *mut RwmemRemapArg) as usize,
            0,
            0,
            0,
        )?;
        Ok(())
    }

    pub fn dmabuf_export(&self, vaddr: u64, size: usize) -> Result<OwnedFd, RwMemError> {
        let mut arg = RwmemDmabufArg {
            handle: self.handle,
            vaddr,
            size,
            out_fd: -1,
        };
        self.transport.call(
            RWMEM_CMD_DMABUF,
            (&mut arg as *mut RwmemDmabufArg) as usize,
            0,
            0,
            0,
        )?;
        if arg.out_fd < 0 {
            return Err(RwMemError::Errno(5));
        }
        // SAFETY: kernel dmabuf export returns a fresh owned file descriptor on success.
        Ok(unsafe { OwnedFd::from_raw_fd(arg.out_fd) })
    }

    pub fn iomap_read(
        &self,
        vaddr: u64,
        buf: &mut [u8],
        mem_type: MemType,
    ) -> Result<u64, RwMemError> {
        if buf.is_empty() || buf.len() > RWMEM_IOMAP_MAX {
            return Err(RwMemError::InvalidArg("iomap size out of bounds"));
        }
        let mut arg = RwmemIomapArg {
            handle: self.handle,
            vaddr,
            pa: 0,
            buf: buf.as_mut_ptr() as u64,
            size: buf.len(),
            mem_type: mem_type as i32,
        };
        self.transport.call(
            RWMEM_CMD_IOMAP_READ,
            (&mut arg as *mut RwmemIomapArg) as usize,
            0,
            0,
            0,
        )?;
        Ok(arg.pa)
    }

    pub fn iomap_write(
        &self,
        vaddr: u64,
        data: &[u8],
        mem_type: MemType,
    ) -> Result<u64, RwMemError> {
        if data.is_empty() || data.len() > RWMEM_IOMAP_MAX {
            return Err(RwMemError::InvalidArg("iomap size out of bounds"));
        }
        let mut arg = RwmemIomapArg {
            handle: self.handle,
            vaddr,
            pa: 0,
            buf: data.as_ptr() as u64,
            size: data.len(),
            mem_type: mem_type as i32,
        };
        self.transport.call(
            RWMEM_CMD_IOMAP_WRITE,
            (&mut arg as *mut RwmemIomapArg) as usize,
            0,
            0,
            0,
        )?;
        Ok(arg.pa)
    }

    pub fn read_chain(&self, base: u64, offsets: &[u64]) -> Result<u64, RwMemError> {
        let mut addr = base;
        for &off in offsets {
            let next: u64 = self.read(addr.wrapping_add(off))?;
            if next == 0 {
                return Err(RwMemError::NotFound);
            }
            addr = next;
        }
        Ok(addr)
    }

    pub fn read_cstring(&self, vaddr: u64, max_len: usize) -> Result<String, RwMemError> {
        if max_len == 0 {
            return Ok(String::new());
        }
        let mut buf = vec![0u8; max_len];
        let got = self.read_bytes(vaddr, &mut buf)?;
        buf.truncate(got);
        let end = buf.iter().position(|&b| b == 0).unwrap_or(buf.len());
        Ok(String::from_utf8_lossy(&buf[..end]).into_owned())
    }

    pub fn scan_pattern(
        &self,
        start: u64,
        size: usize,
        pattern: &[u8],
        mask: &[u8],
    ) -> Result<Vec<u64>, RwMemError> {
        if pattern.is_empty() || pattern.len() != mask.len() {
            return Err(RwMemError::InvalidArg("pattern and mask length mismatch"));
        }
        if size < pattern.len() {
            return Ok(Vec::new());
        }
        let chunk_size = 64 * 1024;
        let overlap = pattern.len() - 1;
        let mut buf = vec![0u8; chunk_size + overlap];
        let mut hits = Vec::new();
        let mut offset = 0usize;

        while offset < size {
            let rem = size - offset;
            let to_read = rem.min(buf.len());
            let got = self.read_bytes(start + offset as u64, &mut buf[..to_read])?;
            if got < pattern.len() {
                break;
            }
            let scan_end = got - pattern.len() + 1;
            for i in 0..scan_end {
                let matched = pattern
                    .iter()
                    .zip(mask.iter())
                    .enumerate()
                    .all(|(j, (&p, &m))| (buf[i + j] & m) == (p & m));
                if matched {
                    hits.push(start + (offset + i) as u64);
                }
            }
            if to_read < buf.len() || got <= overlap {
                break;
            }
            offset += chunk_size;
        }
        Ok(hits)
    }
}

impl<T: Transport> Drop for Process<'_, T> {
    fn drop(&mut self) {
        if !self.closed {
            if let Ok(raw) = usize::try_from(self.handle) {
                let _ = self.transport.call(RWMEM_CMD_CLOSE, raw, 0, 0, 0);
            }
        }
    }
}

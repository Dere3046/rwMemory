// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

use std::thread;
use std::time::Duration;

use crate::error::RwMemError;
use crate::process::Process;
use crate::proto::{
    MemType, RwmemFindPidArg, RwmemHideDirArg, RwmemHideProcArg, RwmemIomapArg,
    RwmemStealthEvent, RwmemStealthPollArg, RwmemStealthStat, RwmemTouchArg, SwipeSpec, TouchCmd,
    TouchInfo, RWMEM_CMD_FIND_PID, RWMEM_CMD_HIDE_DIR, RWMEM_CMD_HIDE_PROC, RWMEM_CMD_IOMAP_READ,
    RWMEM_CMD_IOMAP_WRITE, RWMEM_CMD_OPEN, RWMEM_CMD_PID_LIST, RWMEM_CMD_STEALTH_POLL,
    RWMEM_CMD_STEALTH_STAT, RWMEM_CMD_TOUCH, RWMEM_IOMAP_MAX,
};
use crate::transport::{HandshakeConfig, SockConfig, SockTransport, SyscallTransport, Transport};

pub struct Client<T: Transport> {
    transport: T,
}

impl Client<SyscallTransport> {
    pub fn connect(key: &str) -> Result<Self, RwMemError> {
        Ok(Self {
            transport: SyscallTransport::connect(key)?,
        })
    }

    pub fn connect_with(cfg: &HandshakeConfig) -> Result<Self, RwMemError> {
        Ok(Self {
            transport: SyscallTransport::connect_with(cfg)?,
        })
    }
}

impl Client<SockTransport> {
    pub fn connect_sock(key: &str) -> Result<Self, RwMemError> {
        Ok(Self {
            transport: SockTransport::connect(key)?,
        })
    }

    pub fn connect_sock_with(cfg: &SockConfig) -> Result<Self, RwMemError> {
        Ok(Self {
            transport: SockTransport::connect_with(cfg)?,
        })
    }
}

pub struct TouchBlockGuard<'a, T: Transport> {
    client: &'a Client<T>,
    active: bool,
}

pub struct HideProcGuard<'a, T: Transport> {
    client: &'a Client<T>,
    pid: i32,
    active: bool,
}

impl<T: Transport> HideProcGuard<'_, T> {
    pub fn release(mut self) -> Result<(), RwMemError> {
        if !self.active {
            return Ok(());
        }
        self.active = false;
        self.client.hide_proc(self.pid, false)
    }
}

impl<T: Transport> Drop for HideProcGuard<'_, T> {
    fn drop(&mut self) {
        if self.active {
            let _ = self.client.hide_proc(self.pid, false);
            self.active = false;
        }
    }
}

impl<'a, T: Transport> TouchBlockGuard<'a, T> {
    pub fn release(mut self) -> Result<(), RwMemError> {
        if !self.active {
            return Ok(());
        }
        self.active = false;
        self.client.touch_block(false)
    }
}

impl<T: Transport> Drop for TouchBlockGuard<'_, T> {
    fn drop(&mut self) {
        if self.active {
            let _ = self.client.touch_block(false);
            self.active = false;
        }
    }
}

impl<T: Transport> Client<T> {
    pub fn new(transport: T) -> Self {
        Self { transport }
    }

    pub fn transport(&self) -> &T {
        &self.transport
    }

    pub fn open(&self, pid: i32) -> Result<Process<'_, T>, RwMemError> {
        if pid <= 0 {
            return Err(RwMemError::InvalidArg("pid must be positive"));
        }
        let raw_pid = usize::try_from(pid).map_err(|_| RwMemError::InvalidArg("pid overflow"))?;
        let raw_handle = self.transport.call(RWMEM_CMD_OPEN, raw_pid, 0, 0, 0)?;
        let handle = i32::try_from(raw_handle)
            .map_err(|_| RwMemError::InvalidArg("handle out of range"))?;
        Ok(Process::new(&self.transport, handle))
    }

    pub fn pid_list(&self, max: usize) -> Result<Vec<i32>, RwMemError> {
        if max == 0 {
            return Ok(Vec::new());
        }
        let mut buf = vec![0i32; max];
        let count = self
            .transport
            .call(RWMEM_CMD_PID_LIST, 0, buf.as_mut_ptr() as usize, max, 0)?;
        buf.truncate(count.min(max));
        Ok(buf)
    }

    pub fn find_pid(&self, name: &str, start: i32) -> Result<i32, RwMemError> {
        if name.is_empty() {
            return Err(RwMemError::InvalidArg("name must not be empty"));
        }
        let mut arg = RwmemFindPidArg {
            start,
            ..RwmemFindPidArg::default()
        };
        let copy_len = name.len().min(arg.name.len() - 1);
        arg.name[..copy_len].copy_from_slice(&name.as_bytes()[..copy_len]);
        self.transport
            .call(RWMEM_CMD_FIND_PID, (&mut arg as *mut RwmemFindPidArg) as usize, 0, 0, 0)?;
        Ok(arg.pid)
    }

    pub fn find_all_pids(&self, name: &str) -> Result<Vec<i32>, RwMemError> {
        let mut out = Vec::new();
        let mut start = 0;
        loop {
            match self.find_pid(name, start) {
                Ok(pid) if pid > start => {
                    out.push(pid);
                    start = pid;
                }
                Ok(_) => break,
                Err(RwMemError::Errno(2)) => break,
                Err(e) => return Err(e),
            }
        }
        Ok(out)
    }

    pub fn touch(&self, cmd: TouchCmd, x: i32, y: i32, slot: i32) -> Result<(), RwMemError> {
        let mut arg = RwmemTouchArg {
            cmd: cmd as i32,
            x,
            y,
            slot,
        };
        self.transport
            .call(RWMEM_CMD_TOUCH, (&mut arg as *mut RwmemTouchArg) as usize, 0, 0, 0)?;
        Ok(())
    }

    pub fn touch_info(&self) -> Result<TouchInfo, RwMemError> {
        let mut arg = RwmemTouchArg {
            cmd: TouchCmd::Info as i32,
            x: 0,
            y: 0,
            slot: 0,
        };
        self.transport
            .call(RWMEM_CMD_TOUCH, (&mut arg as *mut RwmemTouchArg) as usize, 0, 0, 0)?;
        Ok(TouchInfo {
            max_x: arg.x,
            max_y: arg.y,
            num_slots: arg.slot,
        })
    }

    pub fn touch_block(&self, block: bool) -> Result<(), RwMemError> {
        self.touch(TouchCmd::Block, i32::from(block), 0, 0)
    }

    pub fn touch_block_guard(&self) -> Result<TouchBlockGuard<'_, T>, RwMemError> {
        self.touch_block(true)?;
        Ok(TouchBlockGuard {
            client: self,
            active: true,
        })
    }

    pub fn tap(&self, x: i32, y: i32, hold_ms: u64, slot: i32) -> Result<(), RwMemError> {
        self.touch(TouchCmd::Down, x, y, slot)?;
        if hold_ms > 0 {
            thread::sleep(Duration::from_millis(hold_ms));
        }
        self.touch(TouchCmd::Up, x, y, slot)
    }

    pub fn swipe(&self, spec: &SwipeSpec) -> Result<(), RwMemError> {
        let steps = spec.steps.max(1);
        let step_ms = spec.duration_ms / u64::from(steps);
        let dx = i64::from(spec.to_x) - i64::from(spec.from_x);
        let dy = i64::from(spec.to_y) - i64::from(spec.from_y);
        let steps_i = i64::from(steps);

        self.touch(TouchCmd::Down, spec.from_x, spec.from_y, spec.slot)?;
        for i in 1..=steps {
            if step_ms > 0 {
                thread::sleep(Duration::from_millis(step_ms));
            }
            let ii = i64::from(i);
            let x = i32::try_from(i64::from(spec.from_x) + (dx * ii) / steps_i)
                .map_err(|_| RwMemError::InvalidArg("swipe x overflow"))?;
            let y = i32::try_from(i64::from(spec.from_y) + (dy * ii) / steps_i)
                .map_err(|_| RwMemError::InvalidArg("swipe y overflow"))?;
            self.touch(TouchCmd::Move, x, y, spec.slot)?;
        }
        self.touch(TouchCmd::Up, spec.to_x, spec.to_y, spec.slot)
    }

    pub fn iomap_read_pa(
        &self,
        pa: u64,
        buf: &mut [u8],
        mem_type: MemType,
    ) -> Result<(), RwMemError> {
        if buf.is_empty() || buf.len() > RWMEM_IOMAP_MAX {
            return Err(RwMemError::InvalidArg("iomap size out of bounds"));
        }
        let mut arg = RwmemIomapArg {
            handle: 0,
            vaddr: 0,
            pa,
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
        Ok(())
    }

    pub fn stealth_stat(&self) -> Result<RwmemStealthStat, RwMemError> {
        let mut st = RwmemStealthStat::default();
        self.transport.call(
            RWMEM_CMD_STEALTH_STAT,
            (&mut st as *mut RwmemStealthStat) as usize,
            0,
            0,
            0,
        )?;
        Ok(st)
    }

    pub fn stealth_poll(&self, max: u32) -> Result<(Vec<RwmemStealthEvent>, u32), RwMemError> {
        if max == 0 {
            return Err(RwMemError::InvalidArg("poll max must be positive"));
        }
        let mut events = vec![RwmemStealthEvent::default(); max as usize];
        let mut arg = RwmemStealthPollArg {
            buf: events.as_mut_ptr() as u64,
            max,
            count: 0,
            dropped: 0,
            pad: 0,
        };
        self.transport.call(
            RWMEM_CMD_STEALTH_POLL,
            (&mut arg as *mut RwmemStealthPollArg) as usize,
            0,
            0,
            0,
        )?;
        events.truncate(arg.count as usize);
        Ok((events, arg.dropped))
    }

    pub fn hide_dir(&self, name: &str, hide: bool) -> Result<(), RwMemError> {
        if name.is_empty() || name.len() >= 64 {
            return Err(RwMemError::InvalidArg("hide dir name length must be 1..63"));
        }
        let mut arg = RwmemHideDirArg {
            hide: i32::from(hide),
            ..RwmemHideDirArg::default()
        };
        arg.name[..name.len()].copy_from_slice(name.as_bytes());
        self.transport.call(
            RWMEM_CMD_HIDE_DIR,
            (&mut arg as *mut RwmemHideDirArg) as usize,
            0,
            0,
            0,
        )?;
        Ok(())
    }

    pub fn hide_proc(&self, pid: i32, hide: bool) -> Result<(), RwMemError> {
        if pid <= 0 {
            return Err(RwMemError::InvalidArg("pid must be positive"));
        }
        let mut arg = RwmemHideProcArg {
            pid,
            hide: i32::from(hide),
        };
        self.transport.call(
            RWMEM_CMD_HIDE_PROC,
            (&mut arg as *mut RwmemHideProcArg) as usize,
            0,
            0,
            0,
        )?;
        Ok(())
    }

    pub fn hide_proc_guard(&self, pid: i32) -> Result<HideProcGuard<'_, T>, RwMemError> {
        self.hide_proc(pid, true)?;
        Ok(HideProcGuard {
            client: self,
            pid,
            active: true,
        })
    }

    pub fn iomap_write_pa(
        &self,
        pa: u64,
        data: &[u8],
        mem_type: MemType,
    ) -> Result<(), RwMemError> {
        if data.is_empty() || data.len() > RWMEM_IOMAP_MAX {
            return Err(RwMemError::InvalidArg("iomap size out of bounds"));
        }
        let mut arg = RwmemIomapArg {
            handle: 0,
            vaddr: 0,
            pa,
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
        Ok(())
    }
}

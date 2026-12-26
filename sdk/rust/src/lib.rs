// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

pub mod client;
pub mod error;
pub mod process;
pub mod proto;
pub mod transport;

pub use client::{Client, HideProcGuard, TouchBlockGuard};
pub use error::RwMemError;
pub use process::{GhostMem, HwbpRule, Process, UxnRule};
pub use proto::{
    MemType, RwmemBaseArg, RwmemCmdline, RwmemDmabufArg, RwmemFindPidArg, RwmemGhostArg,
    RwmemHideDirArg, RwmemHideProcArg, RwmemHwbpArg, RwmemIomapArg, RwmemIovec, RwmemMap,
    RwmemPage, RwmemPageArg, RwmemProcInfo, RwmemProcInfoArg, RwmemRemapArg, RwmemSockReq,
    RwmemStealthEvent, RwmemStealthPollArg, RwmemStealthStat, RwmemTouchArg, RwmemUxnArg,
    SwipeSpec, TouchCmd, TouchInfo, VecMode, DEFAULT_HANDSHAKE_SLOTS, RWMEM_GHOST_MAX,
    RWMEM_HWBP_F_SPOOF_PTRACE, RWMEM_HWBP_F_TRAMP, RWMEM_KEY_MAX, RWMEM_MAP_PATH_MAX,
    RWMEM_MAX_TRANSFER, RWMEM_PAGE_INSNS, RWMEM_SOCK_IOC_CALL, RWMEM_STEALTH_EV_HWBP_ENTRY,
    RWMEM_STEALTH_EV_HWBP_RET, RWMEM_STEALTH_EV_PTRACE, RWMEM_STEALTH_EV_UXN, SC_CMD_HELLO,
    SC_MAGIC, SC_SOCK_LEVEL, SC_SOCK_OPT_HELLO, SC_SOCK_PROTO,
};
pub use transport::{
    probe_handshake, HandshakeConfig, SockConfig, SockTransport, SyscallTransport, Transport,
};

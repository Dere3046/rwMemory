// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

pub mod client;
pub mod error;
pub mod process;
pub mod proto;
pub mod transport;

pub use client::{Client, TouchBlockGuard};
pub use error::RwMemError;
pub use process::Process;
pub use proto::{
    MemType, RwmemBaseArg, RwmemCmdline, RwmemDmabufArg, RwmemFindPidArg, RwmemIomapArg,
    RwmemIovec, RwmemMap, RwmemPage, RwmemPageArg, RwmemRemapArg, RwmemSockReq, RwmemTouchArg,
    SwipeSpec, TouchCmd, TouchInfo, VecMode, DEFAULT_HANDSHAKE_SLOTS, RWMEM_KEY_MAX,
    RWMEM_MAP_PATH_MAX, RWMEM_MAX_TRANSFER, RWMEM_SOCK_IOC_CALL, SC_CMD_HELLO, SC_MAGIC,
    SC_SOCK_LEVEL, SC_SOCK_OPT_HELLO, SC_SOCK_PROTO,
};
pub use transport::{
    probe_handshake, HandshakeConfig, SockConfig, SockTransport, SyscallTransport, Transport,
};

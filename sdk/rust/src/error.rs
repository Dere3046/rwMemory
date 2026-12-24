// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

use std::fmt;

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum RwMemError {
    Errno(i32),
    HandshakeFailed,
    InvalidArg(&'static str),
    NotFound,
    PartialTransfer {
        transferred: usize,
        expected: usize,
    },
}

impl fmt::Display for RwMemError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Errno(err) => write!(f, "rwmem errno {err}"),
            Self::HandshakeFailed => write!(f, "rwmem handshake failed on all candidate slots"),
            Self::InvalidArg(msg) => write!(f, "rwmem invalid argument: {msg}"),
            Self::NotFound => write!(f, "rwmem target not found"),
            Self::PartialTransfer {
                transferred,
                expected,
            } => write!(f, "rwmem partial transfer: {transferred}/{expected}"),
        }
    }
}

impl std::error::Error for RwMemError {}

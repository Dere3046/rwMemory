// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

use std::env;
use std::process::ExitCode;

use rwmem_sdk::{Client, HandshakeConfig, DEFAULT_HANDSHAKE_SLOTS};

const FALLBACK_EMPTY_SLOTS: [isize; 14] = [
    250, 251, 252, 253, 254, 255, 256, 257, 295, 296, 297, 298, 299, 300,
];

fn default_slots() -> Vec<isize> {
    let mut slots = Vec::with_capacity(DEFAULT_HANDSHAKE_SLOTS.len() + FALLBACK_EMPTY_SLOTS.len());
    slots.extend_from_slice(&DEFAULT_HANDSHAKE_SLOTS);
    slots.extend_from_slice(&FALLBACK_EMPTY_SLOTS);
    slots
}

fn parse_slots(raw: &str) -> Result<Vec<isize>, String> {
    raw.split(',')
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .map(|s| s.parse::<isize>().map_err(|e| format!("bad slot '{s}': {e}")))
        .collect()
}

fn run() -> Result<(), String> {
    let args: Vec<String> = env::args().collect();
    if args.len() < 3 {
        let prog = args.first().map_or("rwmem-attacker", String::as_str);
        return Err(format!("usage: {prog} <pid> <hex_addr> [key] [slot1,slot2,...]"));
    }

    let pid: i32 = args[1]
        .parse()
        .map_err(|e| format!("bad pid '{}': {e}", args[1]))?;
    let addr_str = args[2].strip_prefix("0x").unwrap_or(&args[2]);
    let addr = u64::from_str_radix(addr_str, 16)
        .map_err(|e| format!("bad hex addr '{}': {e}", args[2]))?;
    let key = args.get(3).map_or("rwmem", String::as_str);
    let slots = match args.get(4) {
        Some(raw) => parse_slots(raw)?,
        None => default_slots(),
    };

    let cfg = HandshakeConfig::new(key).with_slots(&slots);
    let client = Client::connect_with(&cfg).map_err(|e| format!("connect failed: {e}"))?;
    println!("[attacker] slot: {}", client.transport().slot());

    let proc = client.open(pid).map_err(|e| format!("open failed: {e}"))?;
    println!("[attacker] handle: {}", proc.handle());

    let before = proc
        .read_cstring(addr, 32)
        .map_err(|e| format!("read failed: {e}"))?;
    println!("[attacker] read: {before}");

    proc.write_bytes(addr, b"PWNED_BY_ATTK\0")
        .map_err(|e| format!("write failed: {e}"))?;

    let after = proc
        .read_cstring(addr, 32)
        .map_err(|e| format!("read after write failed: {e}"))?;
    println!("[attacker] after: {after}");
    Ok(())
}

fn main() -> ExitCode {
    match run() {
        Ok(()) => ExitCode::SUCCESS,
        Err(msg) => {
            eprintln!("[attacker] {msg}");
            ExitCode::FAILURE
        }
    }
}

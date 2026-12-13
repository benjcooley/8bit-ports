//! Load a linked test program and execute cc8b calls using the target
//! CPU's own clocks, calling convention and permitted memory ranges.
#![allow(dead_code)]
#[path = "../../../../compiler/tests/support/mod.rs"]
mod mos;
#[path = "w65816.rs"]
mod w65816;
#[path = "../../../../compiler/tests/z80_support/mod.rs"]
pub mod z80;

use std::{collections::BTreeMap, fs, path::PathBuf};

pub enum Cpu {
    Mos(mos::Cpu),
    Native(w65816::Machine),
    Z80(z80::Cpu),
}

impl Cpu {
    pub fn memory(&mut self) -> &mut [u8] {
        match self {
            Self::Native(cpu) => &mut cpu.memory,
            Self::Mos(cpu) => &mut cpu.memory,
            Self::Z80(cpu) => &mut cpu.memory,
        }
    }

    pub fn call(&mut self, address: u16) -> (usize, u64) {
        match self {
            Self::Native(cpu) => cpu.call(address),
            Self::Mos(cpu) => {
                let (_, steps) = cpu.call(address, &[]).unwrap();
                (steps, cpu.last_cycles())
            }
            Self::Z80(cpu) => {
                cpu.call(address).unwrap();
                (cpu.steps, cpu.cycles)
            }
        }
    }
}

impl Cpu {
    pub fn trace_ports(&mut self, select: u16, data: u16) {
        match self {
            Self::Mos(cpu) => cpu.trace_user_memory(true),
            Self::Z80(cpu) => {
                cpu.trace(select, 1);
                cpu.trace(data, 1);
            }
            Self::Native(cpu) => cpu.ports = Some([select, data]),
        }
    }

    pub fn writes(&self, select: u16, data: u16) -> Vec<(u16, u8)> {
        match self {
            Self::Mos(cpu) => cpu
                .memory_accesses()
                .iter()
                .filter_map(|&access| match access {
                    mos::MemoryAccess::Write { address, value }
                        if address == select || address == data =>
                    {
                        Some((address, value))
                    }
                    _ => None,
                })
                .collect(),
            Self::Z80(cpu) => z80_writes(&cpu.accesses),
            Self::Native(cpu) => cpu.writes.clone(),
        }
    }
}

pub fn z80_writes(events: &[z80::Access]) -> Vec<(u16, u8)> {
    events
        .iter()
        .filter_map(|&e| match e {
            z80::Access::Write { address, value } => Some((address, value)),
            _ => None,
        })
        .collect()
}

pub fn load(args: &mut impl Iterator<Item = String>) -> (String, Cpu, BTreeMap<String, u16>) {
    let target = args.next().unwrap();
    let path = PathBuf::from(args.next().unwrap());
    let mut number = || args.next().unwrap().parse::<u16>().unwrap();
    let (origin, ram, bytes) = (number(), number(), usize::from(number()));
    let image = fs::read(&path).unwrap();
    let cpu = match target.as_str() {
        "65816" => {
            let direct = usize::from(number());
            let zp_bytes = usize::from(number());
            let code = usize::from(origin);
            let code_bytes = usize::from(number());
            let start = usize::from(ram);
            Cpu::Native(w65816::Machine::new(
                &image,
                code..code + code_bytes,
                start..start + bytes,
                direct..direct + zp_bytes,
            ))
        }
        "6502" => {
            let mut cpu = mos::Cpu::new(&image, origin);
            cpu.allow_user_memory(ram, bytes).unwrap();
            Cpu::Mos(cpu)
        }
        "z80" => {
            let mut cpu = z80::Cpu::new(&image, origin);
            cpu.allow_memory(ram, bytes);
            Cpu::Z80(cpu)
        }
        _ => panic!("unknown target {target}"),
    };
    let symbols: BTreeMap<_, _> = fs::read_to_string(path.with_extension("lbl"))
        .unwrap()
        .lines()
        .filter_map(|line| {
            let mut words = line.split_whitespace();
            if words.next()? != "al" {
                return None;
            }
            let address = u16::from_str_radix(words.next()?, 16).ok()?;
            Some((words.next()?.trim_start_matches('.').to_owned(), address))
        })
        .collect();
    (target, cpu, symbols)
}

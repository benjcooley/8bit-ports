//! Execute linked cc8b code on the independent test CPUs from the tools checkout.
#![allow(dead_code)]
#[path = "../../../compiler/tests/support/mod.rs"]
mod mos;
#[path = "../../../compiler/tests/z80_support/mod.rs"]
mod z80;
use std::{collections::BTreeMap, fs, path::PathBuf};

pub enum Cpu {
    Mos(mos::Cpu),
    Z80(z80::Cpu),
}

impl Cpu {
    pub fn memory(&mut self) -> &mut [u8] {
        match self {
            Self::Mos(cpu) => &mut cpu.memory,
            Self::Z80(cpu) => &mut cpu.memory,
        }
    }
    pub fn call(&mut self, address: usize) -> (usize, u64) {
        match self {
            Self::Mos(cpu) => {
                let (_, steps) = cpu.call_with_limit(address as u16, &[], 1_000_000).unwrap();
                (steps, cpu.last_cycles())
            }
            Self::Z80(cpu) => {
                cpu.call(address as u16).unwrap();
                (cpu.steps, cpu.cycles)
            }
        }
    }
}

/// Consume target, linked binary, ROM origin, RAM origin and RAM size.
/// The accompanying label file identifies both state and static call slots.
pub fn load(args: &mut impl Iterator<Item = String>) -> (String, Cpu, BTreeMap<String, usize>) {
    let target = args.next().unwrap();
    let path = PathBuf::from(args.next().unwrap());
    let mut number = || args.next().unwrap().parse::<u16>().unwrap();
    let (origin, ram, bytes) = (number(), number(), usize::from(number()));
    let image = fs::read(&path).unwrap();
    let cpu = match target.as_str() {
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
    let labels = fs::read_to_string(path.with_extension("lbl")).unwrap();
    let symbols: BTreeMap<_, _> = labels
        .lines()
        .filter_map(|line| {
            let mut words = line.split_whitespace();
            if words.next()? != "al" {
                return None;
            }
            let address = usize::from_str_radix(words.next()?, 16).ok()?;
            Some((words.next()?.trim_start_matches('.').to_owned(), address))
        })
        .collect();
    (target, cpu, symbols)
}

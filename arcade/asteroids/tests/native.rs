//! Execute linked cc8b code on the independent test CPUs from the tools checkout.
#![allow(dead_code)]
#[path = "../../../../compiler/tests/support/mod.rs"]
mod mos;
#[path = "../../../../compiler/tests/z80_support/mod.rs"]
mod z80;
use std::{collections::BTreeMap, env, fs, path::PathBuf};

enum Cpu {
    Mos(mos::Cpu),
    Z80(z80::Cpu),
}

impl Cpu {
    fn memory(&mut self) -> &mut [u8] {
        match self {
            Self::Mos(cpu) => &mut cpu.memory,
            Self::Z80(cpu) => &mut cpu.memory,
        }
    }
    fn call(&mut self, address: usize) -> (usize, u64) {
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

fn word(bytes: &[u8]) -> usize {
    u16::from_le_bytes([bytes[0], bytes[1]]) as usize
}

fn main() {
    let mut args = env::args().skip(1);
    let target = args.next().unwrap();
    let path = PathBuf::from(args.next().unwrap());
    let mut number = || args.next().unwrap().parse::<u16>().unwrap();
    let (origin, ram, bytes) = (number(), number(), usize::from(number()));
    let image = fs::read(&path).unwrap();
    let mut cpu = match target.as_str() {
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
            Some((words.next()?.trim_start_matches('.'), address))
        })
        .collect();
    let state = symbols["dvg"];
    let display = symbols["dvg_words"];
    let trace = fs::read(args.next().unwrap()).unwrap();
    assert_eq!(trace.len() % 23, 0);
    for (index, record) in trace.chunks_exact(23).enumerate() {
        if record[0] == 0 {
            cpu.call(symbols["dvg_reset"]);
        } else {
            let pc = word(&cpu.memory()[state..]);
            let first = display + 2 * pc;
            let second = display + 2 * ((pc + 1) % 4096);
            cpu.memory()[first..first + 2].copy_from_slice(&record[1..3]);
            cpu.memory()[second..second + 2].copy_from_slice(&record[3..5]);
            cpu.call(symbols["dvg_step"]);
            assert_eq!(cpu.memory()[symbols["dvg_step__result"]], record[22]);
        }
        // Exclude the unused portion of the four-entry return stack.
        let live = 6 + 2 * usize::from(record[19]);
        let actual = &cpu.memory()[state..state + 18];
        assert_eq!(&actual[..live], &record[5..5 + live], "DVG record {index}");
        assert_eq!(&actual[14..], &record[19..], "DVG record {index}");
    }
    let data = fs::read(args.next().unwrap()).unwrap();
    cpu.memory()[display + 4096..display + 6144].copy_from_slice(&data);
    let game = fs::read(args.next().unwrap()).unwrap();
    let mut records = &game[..];
    let mut ticks = 0;
    let mut steps = 0;
    let mut cycles = 0;
    let mut worst = 0;
    while let Some((&button, rest)) = records.split_first() {
        if ticks == 0 {
            cpu.call(symbols["asteroid_reset"]);
        } else {
            cpu.memory()[symbols["asteroid_frame__arg0"]] = button;
            let (instructions, elapsed) = cpu.call(symbols["asteroid_frame"]);
            steps += instructions;
            cycles += elapsed;
            worst = worst.max(elapsed);
        }
        let length = word(&rest[4..]);
        records = rest;
        for (name, size) in [
            ("asteroid", 21),
            ("position_x", 64),
            ("position_y", 64),
            ("speed_x", 32),
            ("speed_y", 32),
            ("kind", 32),
            ("dvg_words", 2 * length),
        ] {
            let address = symbols[name];
            assert_eq!(
                &cpu.memory()[address..address + size],
                &records[..size],
                "{target} {name} at tick {ticks}"
            );
            records = &records[size..];
        }
        ticks += 1;
    }
    assert_eq!(ticks, 1025);
    assert_eq!(&cpu.memory()[display + 4096..display + 6144], data);
    println!("{target} passed {} DVG snapshots, {ticks} board snapshots, {steps} instructions and {cycles} cycles over 1024 ticks, peak {worst} cycles", trace.len()/23);
}

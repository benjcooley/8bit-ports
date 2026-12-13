//! Replay the original program's checked call snapshots on linked cc8b code.
#![allow(dead_code)]
#[path = "../../../../compiler/tests/support/mod.rs"]
mod mos;
#[path = "../../../../compiler/tests/z80_support/mod.rs"]
mod z80;
use std::{collections::BTreeMap, fs, io::Read, path::PathBuf};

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

    fn call(&mut self, entry: u16) {
        match self {
            Self::Mos(cpu) => {
                cpu.call(entry, &[]).unwrap();
            }
            Self::Z80(cpu) => cpu.call(entry).unwrap(),
        }
    }
}

fn main() {
    let mut args = std::env::args().skip(1);
    let target = args.next().unwrap();
    let path = PathBuf::from(args.next().unwrap());
    let mut number = || args.next().unwrap().parse::<u16>().unwrap();
    let (origin, ram, length) = (number(), number(), usize::from(number()));
    let image = fs::read(&path).unwrap();
    let mut cpu = match target.as_str() {
        "6502" => {
            let mut cpu = mos::Cpu::new(&image, origin);
            cpu.allow_user_memory(ram, length).unwrap();
            Cpu::Mos(cpu)
        }
        "z80" => {
            let mut cpu = z80::Cpu::new(&image, origin);
            cpu.allow_memory(ram, length);
            Cpu::Z80(cpu)
        }
        _ => panic!("unexpected target {target}"),
    };
    let symbols: BTreeMap<_, _> = fs::read_to_string(path.with_extension("lbl"))
        .unwrap()
        .lines()
        .filter_map(|line| {
            let mut fields = line.split_whitespace();
            if fields.next()? != "al" {
                return None;
            }
            let location = u16::from_str_radix(fields.next()?, 16).ok()?;
            Some((fields.next()?.trim_start_matches('.').to_owned(), location))
        })
        .collect();
    let addr = |name: &str| usize::from(symbols[name]);
    const SIZE: usize = 167; // byte-only struct, checked by the host
    let state = addr("dkjr_game")..addr("dkjr_game") + SIZE;
    let mut cases = Vec::new();
    std::io::stdin().read_to_end(&mut cases).unwrap();
    let records = cases.chunks_exact(7 + 2 * SIZE);
    assert!(records.remainder().is_empty() && !cases.is_empty());
    let count = records.len();
    assert_eq!(count, 637_314, "incomplete set of source snapshots");
    for (index, record) in records.enumerate() {
        let (header, body) = record.split_at(7);
        let (before, expected) = body.split_at(SIZE);
        // Vary unused bytes to catch accidental dependence on a previous call.
        cpu.memory()[usize::from(ram)..usize::from(ram) + length].fill(index as u8);
        cpu.memory()[state.clone()].copy_from_slice(before);
        let original = u16::from_le_bytes([header[0], header[1]]);
        let (name, has_result) = match original {
            0x0066 => {
                cpu.memory()[addr("dkjr_frame__arg0")] = header[2];
                cpu.memory()[addr("dkjr_frame__arg1")] = header[3];
                cpu.memory()[addr("dkjr_frame__arg2")] = header[4];
                ("dkjr_frame", false)
            }
            0x0291 => ("dkjr_reset_queue", false),
            0x02bd => ("dkjr_run_task", true),
            0x0350 => ("dkjr_check_bonus", false),
            0x1247 => ("dkjr_setup_player", true),
            0x309f => {
                cpu.memory()[addr("dkjr_enqueue__arg0")] = header[3];
                cpu.memory()[addr("dkjr_enqueue__arg1")] = header[2];
                ("dkjr_enqueue", false)
            }
            0x40aa => ("dkjr_player_sprites", false),
            0x4f24 => {
                cpu.memory()[addr("dkjr_start_coordinates__arg0")] = header[2];
                ("dkjr_start_coordinates", true)
            }
            _ => panic!("unexpected source entry {original:04x}"),
        };
        cpu.call(symbols[name]);
        if has_result {
            let result = addr(&format!("{name}__result"));
            assert_eq!(
                &cpu.memory()[result..result + 2],
                &header[5..],
                "{name} case {index}"
            );
        }
        let actual = &cpu.memory()[state.clone()];
        if let Some(i) = actual.iter().zip(expected).position(|(a, b)| a != b) {
            panic!(
                "{name} case {index}, state byte {i}: actual {} expected {}",
                actual[i], expected[i]
            );
        }
    }
    println!("{target} agrees on {count} complete call results and state snapshots");
}

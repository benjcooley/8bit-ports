//! Replay the original program's checked call snapshots on linked cc8b code.
#![allow(dead_code)]
mod flight;
#[path = "../../../../compiler/src/targets/z80/disassemble.rs"]
mod disassemble;
#[path = "../../../../compiler/tests/support/mod.rs"]
mod mos;
#[path = "../../../../compiler/tests/z80_support/mod.rs"]
mod z80;
use std::{
    collections::BTreeMap,
    fs,
    io::{self, BufReader, Read},
    path::PathBuf,
};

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

    fn call(&mut self, entry: u16) -> (usize, u64) {
        match self {
            Self::Mos(cpu) => {
                let (_, steps) = cpu.call(entry, &[]).unwrap();
                (steps, cpu.last_cycles())
            }
            Self::Z80(cpu) => {
                cpu.call(entry).unwrap();
                (cpu.steps, cpu.cycles)
            }
        }
    }
}

#[derive(Default, Clone, Copy)]
struct Cost {
    calls: u64,
    steps: usize,
    cycles: u64,
    peak: u64,
}

impl Cost {
    fn add(&mut self, (steps, cycles): (usize, u64)) {
        self.calls += 1;
        self.steps += steps;
        self.cycles += cycles;
        self.peak = self.peak.max(cycles);
    }

    fn print(&self, target: &str, group: &str) {
        assert!(self.calls > 0);
        println!(
            "{target:>8} {group:>10} {:>6} calls, {:6.2} instructions, {:7.2} clocks, peak {}",
            self.calls,
            self.steps as f64 / self.calls as f64,
            self.cycles as f64 / self.calls as f64,
            self.peak
        );
    }
}

// Re-execute the verified Z80 movement code with the same inputs as the
// compiled core. Use the same instruction runner to count both paths.
fn original_call(
    entry: u16,
    board: &mut z80::Cpu,
    fields: &[(usize, usize)],
    before: &[u8],
    after: &[u8],
    terrain: Option<&[u8]>,
) -> (usize, u64) {
    if let Some(header) = terrain {
        board.memory[0x6000..0x8000].fill(0);
        flight::terrain(&mut board.memory[0x7400..0x7800], header);
    }
    board.memory[0x6a9e] = 0; // normal player input
    board.memory[0x6a8b] = 0; // stationary ground
    for &(field, address) in fields {
        board.memory[address] = before[field];
    }
    if terrain.is_some() {
        flight::run(board);
    } else {
        board.call_with_limit(entry, 512).unwrap();
    }
    for &(field, address) in fields {
        assert_eq!(
            board.memory[address], after[field],
            "original at {address:04x}"
        );
    }
    (board.steps, board.cycles)
}

// Sparse original paths share tails and helpers. Mark only bytes consumed by
// executed instructions, counting overlapping and repeated bytes once.
fn footprint(cpu: &z80::Cpu, sprites: std::ops::Range<usize>, label: &str) {
    let mut seen = vec![false; 65536];
    for (pc, &hits) in cpu.profile_hits.as_ref().unwrap().iter().enumerate() {
        if hits != 0 {
            let (bytes, _) = disassemble::decode(&cpu.memory[pc..], pc as u16)
                .unwrap_or_else(|| panic!("unknown opcode at {pc:04x}"));
            seen[pc..pc + bytes].fill(true);
        }
    }
    let shared = seen[sprites].iter().filter(|&&hit| hit).count();
    let total = seen.iter().filter(|&&hit| hit).count();
    println!(
        "{label} reached {} motion and {shared} shared sprite code bytes",
        total - shared
    );
}

// Hand-checked intermediate boundaries. These deliberately
// stop before the landing query or inject its result at the dispatcher.
fn flight_boundaries(program: &[u8]) {
    let seed = || {
        let mut cpu = z80::Cpu::new(program, 0);
        cpu.allow_memory(0x6000, 0x2000);
        cpu.memory[0x6000..0x8000].fill(0);
        cpu.memory[0x6005] = 3;
        cpu.memory[0x6200] = 1;
        cpu.memory[0x6203] = 0x80;
        cpu.memory[0x6205] = 0x90;
        cpu.memory[0x6207] = 0x8e;
        cpu.memory[0x6212..0x6214].copy_from_slice(&[1, 0x48]);
        cpu.memory[0x6216] = 1;
        cpu.memory[0x6227] = 1;
        cpu
    };
    let advance = |cpu: &mut z80::Cpu, start, stop| {
        cpu.pc = start;
        for _ in 0..512 {
            if cpu.pc == stop {
                assert_eq!(cpu.sp, 0xfffe);
                return;
            }
            cpu.step().unwrap();
        }
        panic!("flight did not reach {stop:04x}");
    };
    for (velocity, position) in [(0xff80u16, 0x7f80u16), (0, 0x8000), (0x80, 0x8080)] {
        for selector in [0x4f, 0x50, 0x51, 0x52, 0x53, 0x54] {
            let mut cpu = seed();
            cpu.memory[0x6210..0x6212].copy_from_slice(&velocity.to_be_bytes());
            cpu.memory[0x6a8a] = selector;
            advance(&mut cpu, 0x1bb2, 0x1c05);
            let height = if velocity != 0xff80 && (0x50..=0x53).contains(&selector) {
                0x8dd0u16
            } else {
                0x8ec0
            };
            assert_eq!(&cpu.memory[0x6203..0x6205], &position.to_be_bytes());
            assert_eq!(&cpu.memory[0x6205..0x6207], &height.to_be_bytes());
            assert_eq!(&cpu.memory[0x620b..0x620d], &[0x80, 0x90]);
            assert_eq!(cpu.memory[0x6214], 1);
        }
    }
    for (landed, platform, recovery) in [(0, 0, 0), (1, 0, 4), (1, 1, 1)] {
        let mut cpu = seed();
        cpu.a = 1;
        cpu.b = landed;
        cpu.memory[0x6a8b] = platform;
        cpu.memory[0x6205] = 0x93;
        advance(&mut cpu, 0x1c08, 0x1da6);
        assert_eq!(cpu.memory[0x6216], 1 - landed);
        assert_eq!(cpu.memory[0x621e], recovery);
        assert_eq!(cpu.memory[0x6082], 3 * landed);
        if landed == 1 {
            assert_eq!((cpu.memory[0x6205], cpu.memory[0x6207]), (0x90, 0x8f));
        } else {
            assert_eq!(&cpu.memory[0x6210..0x6215], &[0; 5]);
            assert_eq!(cpu.memory[0x621f], 1);
        }
    }
    let mut cpu = seed();
    cpu.memory[0x6205] = 0xf8;
    cpu.memory[0x6212..0x6214].fill(0);
    advance(&mut cpu, 0x1bb2, 0x47bc);
    assert_eq!(&cpu.memory[0x6009..0x600b], &[1, 13]);
    println!("Verified 22 source-only flight, landing and fall boundaries");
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
    let mut traces = BufReader::new(io::stdin().lock());
    let mut sizes = [0; 2];
    traces.read_exact(&mut sizes).unwrap();
    let [bulk_len, player_len] = sizes.map(usize::from);
    let size = bulk_len + player_len;
    let bulk = addr("dkjr_game")..addr("dkjr_game") + bulk_len;
    let player = addr("dkjr_player")..addr("dkjr_player") + player_len;
    let mut map = vec![0; size * 2];
    traces.read_exact(&mut map).unwrap();
    let fields = map
        .chunks_exact(2)
        .enumerate()
        .filter_map(|(i, pair)| {
            let address = usize::from(u16::from_le_bytes([pair[0], pair[1]]));
            (address != 0).then_some((i, address))
        })
        .collect::<Vec<_>>();
    let mut board = args.next().map(|rom| {
        let program = fs::read(rom).unwrap();
        flight_boundaries(&program);
        let mut reference = z80::Cpu::new(&program, 0);
        reference.allow_memory(0x6000, 0x2000);
        reference
    });
    let mut source_cost = [Cost::default(); 12];
    let mut native_cost = [Cost::default(); 12];
    let mut record = vec![0; 7 + 2 * size];
    let count = 842_890 + 71_648;
    for index in 0..count {
        traces.read_exact(&mut record).unwrap();
        let (header, body) = record.split_at(7);
        let (before, expected) = body.split_at(size);
        // Change every unused frame byte, then restore the independent
        // player and bulk objects at their actual linked addresses.
        cpu.memory()[usize::from(ram)..usize::from(ram) + length].fill(index as u8);
        cpu.memory()[bulk.clone()].copy_from_slice(&before[..bulk_len]);
        cpu.memory()[player.clone()].copy_from_slice(&before[bulk_len..]);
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
            0x1ac3 => ("dkjr_move_player", false),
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
        if let Cpu::Z80(native) = &mut cpu {
            native.enable_profile(board.is_some() && original == 0x1ac3);
        }
        let terrain = (original == 0x1ac3 && header[2] >= 7).then_some(header);
        if terrain.is_some() {
            let base = addr("dkjr_terrain");
            flight::terrain(&mut cpu.memory()[base..base + 1024], header);
        }
        let cost = cpu.call(symbols[name]);
        if original == 0x1ac3 || original == 0x40aa {
            let group = if original == 0x40aa {
                6
            } else {
                usize::from(header[2])
            };
            native_cost[group].add(cost);
            if let Some(reference) = board.as_mut() {
                reference.enable_profile(original == 0x1ac3);
                source_cost[group].add(original_call(
                    original, reference, &fields, before, expected, terrain,
                ));
            }
        }
        if has_result {
            let result = addr(&format!("{name}__result"));
            assert_eq!(
                &cpu.memory()[result..result + 2],
                &header[5..],
                "{name} case {index}"
            );
        }
        assert_eq!(
            &cpu.memory()[bulk.clone()],
            &expected[..bulk_len],
            "{name} bulk case {index}"
        );
        assert_eq!(
            &cpu.memory()[player.clone()],
            &expected[bulk_len..],
            "{name} player case {index}"
        );
    }
    assert_eq!(traces.read(&mut [0]).unwrap(), 0, "trailing snapshots");
    for (i, group) in [
        "left wall",
        "takeoff",
        "input",
        "stride",
        "directions",
        "recovery",
        "sprites",
        "jump arc",
        "fractions",
        "reversal",
        "floor",
        "fall",
    ]
    .iter()
    .enumerate()
    {
        if board.is_some() {
            source_cost[i].print("original", group);
        }
        native_cost[i].print(&target, group);
    }
    if let (Some(reference), Cpu::Z80(native)) = (board, &cpu) {
        footprint(&reference, 0x40aa..0x40f4, "original");
        footprint(
            native,
            addr("dkjr_player_sprites")..addr("dkjr_setup_player"),
            "cc8b",
        );
    }
    // The link order follows source order. Include untaken branches here.
    let sprites = addr("dkjr_setup_player") - addr("dkjr_player_sprites");
    let movement = addr("dkjr_play") - addr("dkjr_launch_jump");
    println!("{target} motion {movement} bytes, shared sprites {sprites} bytes");
    println!("{target} agrees on {count} complete call results and state snapshots");
}

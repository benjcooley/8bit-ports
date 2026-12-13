//! Replay original CPU vectors, then compare complete C sessions on both targets.
#![allow(dead_code)]
#[path = "../../../../compiler/tests/support/mod.rs"]
mod mos;
#[path = "../../../../compiler/tests/z80_support/mod.rs"]
mod z80;

use std::{collections::BTreeMap, fs, io::Read, path::PathBuf};

// The unoptimized Z80 image now reaches $F4D1 with RAM video.
// The relocated 539-byte message table must also end below the $FF00 stack.
const MESSAGES: u16 = 0xfc00;
const PROMPT: usize = 1 + 4 * 128;
const START_DELAY: usize = 3 * 31 + 2 * 48 + 16;
const START: usize = START_DELAY + 6;
const FRONT: usize = 35;
const START_RECORD: usize = 7 + FRONT + PROMPT + START + 2048;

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
                let (_, steps) = cpu.call_with_limit(entry, &[], 1_000_000).unwrap();
                (steps, cpu.last_cycles())
            }
            Self::Z80(cpu) => {
                cpu.call(entry).unwrap();
                (cpu.steps, cpu.cycles)
            }
        }
    }
    fn word(&mut self, addr: usize, value: u16) {
        self.memory()[addr..addr + 2].copy_from_slice(&value.to_le_bytes());
    }
}

fn main() {
    let mut args = std::env::args().skip(1);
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
        _ => panic!("unknown target"),
    };
    let symbols: BTreeMap<_, _> = fs::read_to_string(path.with_extension("lbl"))
        .unwrap()
        .lines()
        .filter_map(|line| {
            let mut fields = line.split_whitespace();
            if fields.next()? != "al" {
                return None;
            }
            let addr = u16::from_str_radix(fields.next()?, 16).ok()?;
            Some((fields.next()?.trim_start_matches('.').to_owned(), addr))
        })
        .collect();
    let addr = |name: &str| usize::from(symbols[name]);
    let video = if let Some(base) = args.next() {
        let base = base.parse::<u16>().unwrap();
        assert!(
            !symbols.contains_key("galaga_video"),
            "unexpected RAM mirror"
        );
        assert!(usize::from(origin) + image.len() <= usize::from(base));
        match &mut cpu {
            Cpu::Mos(cpu) => cpu.allow_user_memory(base, 2048).unwrap(),
            Cpu::Z80(cpu) => cpu.allow_memory(base, 2048),
        }
        usize::from(base)
    } else {
        addr("galaga_video")
    };
    let mut data = Vec::new();
    std::io::stdin().read_to_end(&mut data).unwrap();
    let (table, cases) = data.split_at(0x160c - 0x13f1);
    // Deliberately relocate the original table outside the linked image.
    let table_start = usize::from(MESSAGES);
    assert!(usize::from(origin) + image.len() <= table_start);
    assert!(video + 2048 <= table_start);
    assert!(table_start + table.len() <= 0xff00);
    cpu.memory()[table_start..table_start + table.len()].copy_from_slice(table);
    let step_result = addr("galaga_step_screen__result");
    for x in 0..=u16::MAX {
        cpu.word(addr("galaga_step_screen__arg0"), x);
        cpu.call(symbols["galaga_step_screen"]);
        assert_eq!(
            cpu.memory()[step_result..step_result + 2],
            x.wrapping_sub(32).to_le_bytes()
        );
    }
    let (cases, front) = cases.split_at((256 + 986) * (6 + 2048));
    for case in cases.chunks_exact(6 + 2048) {
        let (head, expected) = case.split_at(6);
        let id = head[0];
        let address = u16::from_le_bytes([head[1], head[2]]);
        cpu.memory()[video..video + 2048].fill(head[3]);
        if id == 0 {
            cpu.call(symbols["galaga_clear_screen"]);
        } else {
            cpu.word(addr("galaga_draw_message__arg0"), MESSAGES);
            cpu.memory()[addr("galaga_draw_message__arg1")] = id;
            cpu.word(addr("galaga_draw_message__arg2"), address);
            cpu.call(symbols["galaga_draw_message"]);
            let result = addr("galaga_draw_message__result");
            assert_eq!(
                cpu.memory()[result..result + 2],
                head[4..],
                "id {id} at {address:04x}"
            );
        }
        let actual = &cpu.memory()[video..video + 2048];
        if let Some(at) = actual.iter().zip(expected).position(|(a, b)| a != b) {
            panic!(
                "id {id} at {address:04x}, offset {at:04x}, actual {} expected {}",
                actual[at], expected[at]
            );
        }
    }
    let (prompts, front) = front.split_at(65536 * (5 + PROMPT + 2048));
    let prompt = addr("galaga_prompt");
    let cursor = addr("galaga_bonus_cursor");
    for (pair, row) in prompts.chunks_exact(5 + PROMPT + 2048).enumerate() {
        assert_eq!(u16::from_le_bytes([row[0], row[1]]) as usize, pair);
        cpu.memory()[video..video + 2048].fill(row[2]);
        cpu.memory()[prompt..prompt + PROMPT].fill(row[2]);
        cpu.word(addr("galaga_start_prompt__arg0"), MESSAGES);
        cpu.memory()[addr("galaga_start_prompt__arg1")] = row[0];
        cpu.memory()[addr("galaga_start_prompt__arg2")] = row[1];
        cpu.call(symbols["galaga_start_prompt"]);
        assert_eq!(
            &cpu.memory()[cursor..cursor + 2],
            &row[3..5],
            "cursor {pair}"
        );
        assert_eq!(
            &cpu.memory()[prompt..prompt + PROMPT],
            &row[5..5 + PROMPT],
            "sprites {pair}"
        );
        assert!(
            &cpu.memory()[video..video + 2048] == &row[5 + PROMPT..],
            "prompt {pair}"
        );
    }
    let (starts, front) = front.split_at((3070 + 512) * START_RECORD);
    test_start(&mut cpu, &symbols, video, starts);
    let (front, extra) = front.split_at(262144 * 84 + (4096 + 512) * 134);
    test_front(&mut cpu, &symbols, video, front);
    let extra = test_badges(&mut cpu, &symbols, video, extra);
    let (grid, extra) = extra.split_at(65536 * (65 + 130));
    test_grid(&mut cpu, &symbols, grid);
    let (wave, extra) = extra.split_at(1020 * 135);
    test_wave(&mut cpu, &symbols, wave);
    let extra = test_points(&mut cpu, &symbols, video, extra);
    let (&has_sub, extra) = extra.split_first().unwrap();
    let pilot = if has_sub == 0 {
        extra
    } else {
        let (timers, rest) = extra.split_at(65536 * 14);
        let (hits, pilot) = rest.split_at(2456 * 1467);
        test_hits(&mut cpu, &symbols, hits);
        test_timers(&mut cpu, &symbols, timers);
        println!("65536 frame and divider pairs matched");
        pilot
    };
    test_pilot(&mut cpu, &symbols, pilot);
    let vectors = |name: &str| fs::read(path.with_file_name(name)).unwrap();
    test_launch(&mut cpu, &symbols, &vectors("launch.cases"));
    test_formation(&mut cpu, &symbols, &vectors("formation.cases"));
    if has_sub != 0 {
        test_flight(&mut cpu, &symbols, &vectors("flight.cases"));
    }
    test_session(&mut cpu, &symbols, video, &vectors("session.cases"));
    println!("{target} matches 65536 address steps, 1242 display, 65536 prompt, 3070 start, 512 stage and 266752 foreground cases");
}

// Compare the complete sprite, player and tile banks at each foreground poll.
fn test_start(cpu: &mut Cpu, symbols: &BTreeMap<String, u16>, video: usize, data: &[u8]) {
    let addr = |name: &str| usize::from(symbols[name]);
    let front = addr("galaga_front");
    let start = addr("galaga_start");
    let latch = addr("galaga_start_latch");
    let regions = [
        (front, FRONT),
        (addr("galaga_prompt"), PROMPT),
        (start, START),
        (video, 2048),
    ];
    for row in data.chunks_exact(START_RECORD) {
        let (head, mut expected) = row.split_at(7);
        let [operation, pair, input, poll, seed, ready, pulse] = <[u8; 7]>::try_from(head).unwrap();
        for (base, len) in regions {
            cpu.memory()[base..base + len].fill(seed);
        }
        cpu.memory()[latch] = seed;
        cpu.memory()[front + 2] = pair;
        let entry = match operation {
            0 => {
                cpu.memory()[front] = poll;
                "galaga_begin_game"
            }
            1 => {
                cpu.memory()[start + START_DELAY] = poll;
                "galaga_finish_start"
            }
            2 => {
                cpu.memory()[start] = input;
                "galaga_announce_stage"
            }
            _ => panic!("unknown operation {operation}"),
        };
        cpu.word(addr(&format!("{entry}__arg0")), MESSAGES);
        if operation != 2 {
            cpu.memory()[addr(&format!("{entry}__arg1"))] = input;
        }
        cpu.call(symbols[entry]);
        if operation != 2 {
            assert_eq!(
                cpu.memory()[addr(&format!("{entry}__result"))],
                ready,
                "{head:?}"
            );
        }
        assert_eq!(cpu.memory()[latch], pulse, "{head:?}");
        for (base, len) in regions {
            let actual = &cpu.memory()[base..base + len];
            let (want, rest) = expected.split_at(len);
            if let Some(i) = actual.iter().zip(want).position(|(a, b)| a != b) {
                panic!(
                    "{entry} {head:?} at {base:04x}+{i}, got {} expected {}",
                    actual[i], want[i]
                );
            }
            expected = rest;
        }
    }
}

// The host oracle sends complete before and after state from original RAM.
// Video is losslessly encoded as a uniform seed plus the affected range.
fn test_front(cpu: &mut Cpu, symbols: &BTreeMap<String, u16>, video: usize, mut data: &[u8]) {
    let state = usize::from(symbols["galaga_front"]);
    let entry = [
        "galaga_credit_task",
        "galaga_flash_players",
        "galaga_init_scores",
    ];
    let args = entry.map(|name| usize::from(symbols[&format!("{name}__arg0")]));
    let result = usize::from(symbols["galaga_credit_task__result"]);
    let mut counts = [0usize; 3];
    let mut screen = [0u8; 2048];
    while !data.is_empty() {
        let task = usize::from(data[0]);
        let input = data[1];
        let seed = data[2];
        let service = data[3];
        let (before, after) = (&data[4..39], &data[39..74]);
        let (start, len) = if task == 0 { (0x33, 10) } else { (0x3c3, 60) };
        screen.fill(seed);
        screen[start..start + len].copy_from_slice(&data[74..74 + len]);
        cpu.memory()[video..video + 2048].fill(seed);
        cpu.memory()[state..state + 35].copy_from_slice(before);
        cpu.memory()[args[task]] = input;
        cpu.call(symbols[entry[task]]);
        if task == 0 {
            assert_eq!(cpu.memory()[result], service, "service redirect");
        }
        assert_eq!(
            &cpu.memory()[state..state + 35],
            after,
            "task {task} input {input} initial {before:?}"
        );
        let actual = &cpu.memory()[video..video + 2048];
        if let Some(at) = actual.iter().zip(screen.iter()).position(|(a, b)| a != b) {
            panic!(
                "task {task}, input {input}, offset {at:04x}, actual {} expected {}",
                actual[at], screen[at]
            );
        }
        data = &data[74 + len..];
        counts[task] += 1;
    }
    assert_eq!(counts, [262144, 4096, 512]);
}
// Each record carries the original sub/main pair's before and after bytes.
fn test_timers(cpu: &mut Cpu, symbols: &BTreeMap<String, u16>, data: &[u8]) {
    let clock = usize::from(symbols["galaga_clock"]);
    let start = usize::from(symbols["galaga_start"]);
    let stage_delay = start + START_DELAY + 5;
    let delay = start + START_DELAY;
    assert_eq!(data.len(), 65_536 * 14);
    for record in data.chunks_exact(14) {
        let (initial, expected) = record.split_at(7);
        let ram = cpu.memory();
        ram[clock..clock + 5].copy_from_slice(&initial[..5]);
        ram[stage_delay] = initial[5];
        ram[delay] = initial[6];
        cpu.call(symbols["galaga_tick_timers"]);
        let ram = cpu.memory();
        assert_eq!(&ram[clock..clock + 5], &expected[..5], "{initial:?}");
        assert_eq!(ram[stage_delay], expected[5], "{initial:?}");
        assert_eq!(ram[delay], expected[6], "{initial:?}");
    }
}

fn test_badges<'a>(
    cpu: &mut Cpu,
    symbols: &BTreeMap<String, u16>,
    video: usize,
    mut data: &'a [u8],
) -> &'a [u8] {
    let addr = |name: &str| usize::from(symbols[name]);
    let front = addr("galaga_front");
    let start = addr("galaga_start");
    let mut ticks = 0;
    for _ in 0..512 {
        let [stage, reserves, mut frame, immediate] = <[u8; 4]>::try_from(&data[..4]).unwrap();
        data = &data[4..];
        let mut screen = [0u8; 2048];
        for (i, v) in screen.iter_mut().enumerate() {
            *v = stage.wrapping_add((i * 23) as u8);
        }
        let ram = cpu.memory();
        ram[video..video + 2048].copy_from_slice(&screen);
        ram[front + 5] = reserves;
        ram[front + 11 + 21] = 0xa5;
        ram[start] = stage;
        ram[start + 4] = stage.wrapping_add(1) & 3;
        ram[addr("galaga_begin_badges__arg1")] = immediate;
        let mut entry = "galaga_begin_badges";
        loop {
            cpu.memory()[addr(&format!("{entry}__arg0"))] = frame;
            cpu.call(symbols[entry]);
            let row = &data[..130];
            data = &data[130..];
            ticks += 1;
            assert_eq!(
                cpu.memory()[addr(&format!("{entry}__result"))],
                row[0],
                "stage {stage} frame {frame}"
            );
            assert_eq!(cpu.memory()[front + 11 + 21], row[1], "badge sound {stage}");
            screen[..64].copy_from_slice(&row[2..66]);
            screen[1024..1088].copy_from_slice(&row[66..]);
            if let Some(cell) = cpu.memory()[video..video + 2048]
                .iter()
                .zip(screen.iter())
                .position(|(a, b)| a != b)
            {
                panic!(
                    "badge stage {stage} frame {frame} cell {cell} got {} expected {}",
                    cpu.memory()[video + cell],
                    screen[cell]
                );
            }
            if row[0] == 1 {
                break;
            }
            entry = "galaga_step_badges";
            frame = frame.wrapping_add(1);
        }
    }
    println!("512 badge sequences, {ticks} polls match");
    data
}
// Compare all four calls with the before/after regions from test_pilot.c.
// Include exact slot contents, including the Y and flag bytes left on exit.
fn test_pilot(cpu: &mut Cpu, symbols: &BTreeMap<String, u16>, data: &[u8]) {
    let addr = |name: &str| usize::from(symbols[name]);
    let start = addr("galaga_start");
    let first = addr("galaga_prompt") + 1 + 96;
    cpu.memory()[first - 96..first].fill(0x80);
    let regions = [
        (addr("galaga_pilot"), 4),
        (start + START_DELAY + 3, 1),
        (start + 6, 1),
        (start + 31 + 5, 2),
        (addr("galaga_front") + 11 + 15, 1),
        (first, 8),
        (first + 128, 8),
        (first + 256, 8),
        (first + 384, 8),
    ];
    let calls = [
        "galaga_spawn_fighter",
        "galaga_move_fighter",
        "galaga_fire",
        "galaga_move_shots",
    ];
    let mut counts = [0usize; 4];
    let mut instructions = [0usize; 4];
    let mut costs = [0u64; 4];
    let mut peaks = [0u64; 4];
    let bytes = regions.iter().map(|r| r.1).sum::<usize>();
    assert_eq!(data.len() % (3 + 2 * bytes), 0);
    for row in data.chunks_exact(3 + 2 * bytes) {
        let task = usize::from(row[0]);
        let name = calls[task];
        let (mut before, mut after) = row[3..].split_at(bytes);
        for (base, n) in regions {
            cpu.memory()[base..base + n].copy_from_slice(&before[..n]);
            before = &before[n..];
        }
        if task == 0 {
            cpu.memory()[addr("galaga_spawn_fighter__arg0")] = row[2];
        } else if task < 3 {
            cpu.memory()[addr(&format!("{name}__arg0"))] = row[1];
            cpu.memory()[addr(&format!("{name}__arg1"))] = row[2];
        }
        let (steps, elapsed) = cpu.call(symbols[name]);
        for (base, n) in regions {
            assert_eq!(
                &cpu.memory()[base..base + n],
                &after[..n],
                "{name} case {} at ${base:04x}",
                counts[task]
            );
            after = &after[n..];
        }
        counts[task] += 1;
        instructions[task] += steps;
        costs[task] += elapsed;
        peaks[task] = peaks[task].max(elapsed);
    }
    assert_eq!(&counts[..3], &[512, 8192, 4096]);
    assert!(matches!(counts[3], 0 | 32768));
    for (i, name) in calls.iter().enumerate() {
        if counts[i] != 0 {
            println!(
                "{name}: {} cases, mean {:.1} instructions and {:.1} clocks, max {} clocks",
                counts[i],
                instructions[i] as f64 / counts[i] as f64,
                costs[i] as f64 / counts[i] as f64,
                peaks[i]
            );
        }
    }
}

include!("grid.rs");
include!("wave.rs");
include!("hits.rs");
include!("flight.rs");
include!("launch.rs");
include!("points.rs");
include!("session.rs");
include!("formation.rs");

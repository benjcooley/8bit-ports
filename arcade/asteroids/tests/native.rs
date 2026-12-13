//! Compare a linked DVG and game core against independent host snapshots.
#[path = "../../../tests/support/linked.rs"]
mod linked;
use std::{env, fs};

fn word(bytes: &[u8]) -> usize {
    u16::from_le_bytes([bytes[0], bytes[1]]) as usize
}

fn main() {
    let mut args = env::args().skip(1);
    let (target, mut cpu, symbols) = linked::load(&mut args);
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
        if ticks == 0 || ticks == 1025 || ticks == 2114 || ticks == 3315 {
            assert_eq!(button, if ticks == 0 { 0 } else { 255 });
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
            ("asteroid", 38),
            ("position_x", 70),
            ("position_y", 70),
            ("speed_x", 35),
            ("speed_y", 35),
            ("kind", 35),
            ("high_scores", 20),
            ("initials", 30),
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
    assert_eq!(ticks, 6574);
    assert_eq!(&cpu.memory()[display + 4096..display + 6144], data);
    println!("{target} passed {} DVG snapshots, {ticks} board snapshots, {steps} instructions and {cycles} cycles over 6570 ticks, peak {worst} cycles", trace.len()/23);
}

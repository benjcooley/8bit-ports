//! Compare the complete persistent state against a host trace after every tick.
#[path = "../../../tests/support/linked.rs"]
mod linked;
use std::{env, fs};

fn main() {
    let mut args = env::args().skip(1);
    let (target, mut cpu, symbols) = linked::load(&mut args);
    let assets = fs::read(args.next().unwrap()).unwrap();
    let trace = fs::read(args.next().unwrap()).unwrap();
    let fields = [
        ("invaders", 35),
        ("alien_x", 55),
        ("alien_y", 55),
        ("alien_image", 55),
        ("shield", 176),
        ("bomb_x", 3),
        ("bomb_y", 3),
        ("bomb_pose", 3),
    ];
    let start = symbols["invader_assets"];
    cpu.memory()[start..start + 512].copy_from_slice(&assets);
    // The test CPUs initialize RAM with a sentinel. Model a cold BSS clear
    // once, then let the second reset operate on the previous game's RAM.
    for (name, size) in fields {
        let addr = symbols[name];
        cpu.memory()[addr..addr + size].fill(0);
    }
    let stride = 1 + fields.iter().map(|(_, len)| len).sum::<usize>();
    assert_eq!(trace.len(), stride * 8194);
    let mut steps = 0;
    let mut cycles = 0;
    let mut peak = 0;
    for (index, snapshot) in trace.chunks_exact(stride).enumerate() {
        let input = snapshot[0];
        if index % 4097 == 0 {
            assert_eq!(input, 255);
            cpu.call(symbols["invaders_reset"]);
        } else {
            cpu.memory()[symbols["invaders_frame__arg0"]] = input;
            let (count, clocks) = cpu.call(symbols["invaders_frame"]);
            steps += count;
            cycles += clocks;
            peak = peak.max(clocks);
        }
        let mut offset = 1;
        for (name, size) in fields {
            let addr = symbols[name];
            assert_eq!(
                &cpu.memory()[addr..addr + size],
                &snapshot[offset..offset + size],
                "{target} {name} differs at snapshot {index}"
            );
            offset += size;
        }
    }
    assert_eq!(&cpu.memory()[start..start + 512], assets);
    println!("{target} matched 8194 snapshots, {steps} instructions, {cycles} clocks over 8192 ticks, peak {peak}");
}

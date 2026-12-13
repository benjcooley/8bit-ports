//! Replay the 68000 cabinet trace from run.py on linked cc8b code.
//! The input stream names fields by order, independent of the linker's
//! layout. Only explicit seed records may overwrite state between calls.
mod linked;

use std::{env, io::Read};

#[derive(Default)]
struct Cost {
    calls: u64,
    instructions: usize,
    clocks: u64,
    peak: u64,
}

fn main() {
    let mut args = env::args().skip(1);
    let (target, mut cpu, symbols) = linked::load(&mut args);
    let addr = |name: &str| usize::from(symbols[name]);
    let entries = ["sf_cabinet_reset", "sf_queue_sound", "sf_cabinet_tick"];
    let mut costs = entries.map(|_| Cost::default());
    let fields = [
        ("sf_pads", 24),
        ("sf_coins", 16),
        ("sf_tasks", 32),
        ("sf_clock", 4),
        ("sf_latched_sticks", 2),
        ("sf_sound_latch", 2),
        ("sf_ticks", 2),
        ("sf_sound", 32),
    ]
    .map(|(name, size)| (name, addr(name), size));
    let mut trace = Vec::new();
    std::io::stdin().read_to_end(&mut trace).unwrap();
    let mut data = trace.as_slice();
    let mut case = 0;
    while !data.is_empty() {
        case += 1;
        let (header, rest) = data.split_at(12);
        data = rest;
        let op = usize::from(header[0]);
        assert!(header[1] <= 1);
        if header[1] == 1 {
            for (_, start, size) in fields {
                cpu.memory()[start..start + size].copy_from_slice(&data[..size]);
                data = &data[size..];
            }
        }
        let memory = cpu.memory();
        match op {
            0 => {
                // Force reset to initialize every compared byte on a warm start.
                for (_, start, size) in fields {
                    memory[start..start + size].fill(0xa5);
                }
                memory[addr("sf_cabinet_reset__arg0")] = header[2];
            }
            1 => {
                let command = addr("sf_queue_sound__arg0");
                memory[command..command + 2].copy_from_slice(&header[2..4]);
            }
            2 => {
                let sticks = addr("sf_sticks");
                let cabinet = addr("sf_cabinet");
                memory[sticks..sticks + 2].copy_from_slice(&header[2..4]);
                memory[cabinet..cabinet + 8].copy_from_slice(&header[4..12]);
            }
            _ => panic!("unknown operation {op} in case {case}"),
        }
        let (steps, clocks) = cpu.call(symbols[entries[op]]);
        let cost = &mut costs[op];
        cost.calls += 1;
        cost.instructions += steps;
        cost.clocks += clocks;
        cost.peak = cost.peak.max(clocks);
        if op == 2 {
            assert_eq!(
                cpu.memory()[addr("sf_cabinet_tick__result")],
                u8::from(header[11] == 0),
                "{target} case {case} latch strobe"
            );
        }
        for (name, start, size) in fields {
            assert_eq!(
                &cpu.memory()[start..start + size],
                &data[..size],
                "{target} case {case} {} {name}",
                entries[op]
            );
            data = &data[size..];
        }
    }
    for (name, cost) in entries.iter().zip(costs) {
        assert!(cost.calls > 0);
        println!("{target} {name} matched {} calls, mean {:.1} instructions and {:.1} clocks, peak {} clocks",
                 cost.calls, cost.instructions as f64 / cost.calls as f64,
                 cost.clocks as f64 / cost.calls as f64, cost.peak);
    }
}

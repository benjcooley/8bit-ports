//! Verify the C foreground task resumptions on each linked cc8b CPU.
//! The only inputs are DIP settings, four switches and two pad samples.
//! No game state is injected between ticks.
mod linked;
use std::{env, io::Read};

fn main() {
    let mut args = env::args().skip(1);
    let (target, mut cpu, symbols) = linked::load(&mut args);
    let addr = |name: &str| usize::from(symbols[name]);
    let fields = [
        ("sf_pads", 24),
        ("sf_coins", 16),
        ("sf_tasks", 32),
        ("sf_clock", 4),
        ("sf_latched_sticks", 2),
        ("sf_sound_latch", 2),
        ("sf_ticks", 2),
        ("sf_sound", 32),
        ("sf_credit", 11),
        ("sf_front", 8),
        ("sf_coin_lines", 2),
        ("sf_cabinet", 8),
    ]
    .map(|(name, size)| (name, addr(name), size));
    let mut trace = Vec::new();
    std::io::stdin().read_to_end(&mut trace).unwrap();
    let record = 6 + fields.iter().map(|&(_, _, size)| size).sum::<usize>();
    assert_eq!(trace.len() % record, 0);
    let ticks = trace.len() / record;
    assert!(ticks > 0);
    let mut clocks = 0;
    let mut maximum = 0;
    let mut instructions = 0;
    for (frame, data) in trace.chunks_exact(record).enumerate() {
        if data[0] != 255 {
            cpu.memory()[addr("sf_front_reset__arg0")] = data[0];
            cpu.call(symbols["sf_front_reset"]);
        }
        let panel = addr("sf_cabinet");
        let stick = addr("sf_sticks");
        let m = cpu.memory();
        m[panel] = data[4];
        m[panel + 1] = data[5];
        m[panel + 2] = 0;
        m[panel + 3] = 0;
        m[panel + 6] = data[1];
        m[stick] = !data[3];
        m[stick + 1] = 255;
        m[addr("sf_front_tick__arg0")] = data[2];
        let (steps, elapsed) = cpu.call(symbols["sf_front_tick"]);
        clocks += elapsed;
        instructions += steps;
        maximum = maximum.max(elapsed);
        let mut cursor = 6;
        for (name, start, size) in fields {
            assert_eq!(
                &cpu.memory()[start..start + size],
                &data[cursor..cursor + size],
                "{target} tick {frame}, field {name}"
            );
            cursor += size;
        }
    }
    println!("{target}: {ticks} foreground ticks match, mean {:.1} instructions, {:.1} clocks, peak {maximum} clocks",
        instructions as f64 / ticks as f64, clocks as f64 / ticks as f64);
}

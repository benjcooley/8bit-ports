// Compare four-frame groups sampled by test_formation.c. Only even
// board addresses in the pending-hit plane belong to the hit task.
fn test_formation(cpu: &mut Cpu, symbols: &BTreeMap<String, u16>, data: &[u8]) {
    let addr = |name: &str| usize::from(symbols[name]);
    let mut regions = vec![
        (addr("galaga_swarm"), 5),
        (addr("galaga_prompt"), 513),
        (addr("galaga_flights"), 240),
        (addr("galaga_grid"), 65),
        (addr("galaga_start") + 3, 1),
        (addr("galaga_front") + 11, 1),
        (addr("galaga_clock") + 2, 1),
    ];
    regions.extend((0..48).map(|i| (addr("galaga_hits") + 2 * i, 1)));
    let bytes: usize = regions.iter().map(|r| r.1).sum();
    let length = 1 + 2 * bytes + 256;
    let latch = symbols["galaga_latch_bounds"];
    let latch_arg = addr("galaga_latch_bounds__arg0");
    let positions = addr("galaga_prompt") + 1 + 2 * 128;
    let entry = symbols["galaga_formation_step"];
    let arg = addr("galaga_formation_step__arg0");
    let mut clocks = 0u64;
    let mut peak = 0u64;
    let mut instructions = 0usize;
    assert_eq!(data.len(), 1024 * length);
    for (i, row) in data.chunks_exact(length).enumerate() {
        let ram = cpu.memory();
        ram[latch_arg] = row[0];
        let mut cursor = 1;
        for &(base, n) in &regions {
            ram[base..base + n].copy_from_slice(&row[cursor..cursor + n]);
            cursor += n;
        }
        let (latch_steps, latch_elapsed) = cpu.call(latch);
        // The motion task can move the objects between the two main tasks.
        let ram = cpu.memory();
        ram[positions..positions + 256].copy_from_slice(&row[cursor..cursor + 256]);
        cursor += 256;
        ram[arg] = row[0];
        let (steps, elapsed) = cpu.call(entry);
        let ram = cpu.memory();
        for &(base, n) in &regions {
            for offset in 0..n {
                assert_eq!(
                    ram[base + offset],
                    row[cursor + offset],
                    "formation {i} at ${base:04x} + {offset}"
                );
            }
            cursor += n;
        }
        clocks += latch_elapsed + elapsed;
        instructions += latch_steps + steps;
        peak = peak.max(latch_elapsed + elapsed);
    }
    let count = data.len() / length;
    println!(
        "Formation including clipping: {count} ticks, mean {:.1} instructions and {:.1} clocks, max {peak} clocks",
        instructions as f64 / count as f64,
        clocks as f64 / count as f64
    );
}

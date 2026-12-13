// Replay the second CPU's complete scan, including all 12 motion records,
// all four object planes and both active-flight counters.
fn test_flight(cpu: &mut Cpu, symbols: &BTreeMap<String, u16>, data: &[u8]) {
    let addr = |name: &str| usize::from(symbols[name]);
    let regions = [
        (addr("galaga_flights"), 240),
        (addr("galaga_prompt") + 1, 512),
        (addr("galaga_flying"), 1),
        (addr("galaga_previous_flying"), 1),
    ];
    let bytes = regions.iter().map(|r| r.1).sum::<usize>();
    let length = 36 + 2 * bytes;
    let grid = addr("galaga_grid");
    // Isolated motion scans have no armed fighter (sub $9015).
    cpu.memory()[addr("galaga_start") + 32] = 0;
    let entry = symbols["galaga_move_flights"];
    let mut clocks = 0u64;
    let mut peak = 0u64;
    let mut instructions = 0usize;
    assert_eq!(data.len(), 60_932 * length);
    for (i, row) in data.chunks_exact(length).enumerate() {
        cpu.memory()[addr("galaga_move_flights__arg0")] = row[0];
        cpu.memory()[addr("galaga_move_flights__arg1")] = row[1];
        cpu.memory()[addr("galaga_wave") + 128] = row[2];
        cpu.memory()[addr("galaga_start")] = row[3];
        cpu.memory()[grid..grid + 32].copy_from_slice(&row[4..36]);
        let (mut before, mut after) = row[36..].split_at(bytes);
        for (base, n) in regions {
            cpu.memory()[base..base + n].copy_from_slice(&before[..n]);
            before = &before[n..];
        }
        let (steps, elapsed) = cpu.call(entry);
        assert_eq!(cpu.memory()[addr("galaga_move_flights__result")], 1);
        for (base, n) in regions {
            for offset in 0..n {
                assert_eq!(
                    cpu.memory()[base + offset],
                    after[offset],
                    "flight {i} at ${base:04x} + {offset}"
                );
            }
            after = &after[n..];
        }
        clocks += elapsed;
        instructions += steps;
        peak = peak.max(elapsed);
    }
    let count = data.len() / length;
    println!(
        "galaga_move_flights: {count} ticks, mean {:.1} instructions and {:.1} clocks, max {peak} clocks",
        instructions as f64 / count as f64,
        clocks as f64 / count as f64
    );
}

// Replay both active score fields, all pending counters, the reserve
// strip, bonus threshold, audio request and packed bonus audit.
fn test_points<'a>(
    cpu: &mut Cpu,
    symbols: &BTreeMap<String, u16>,
    video: usize,
    data: &'a [u8],
) -> &'a [u8] {
    let addr = |name: &str| usize::from(symbols[name]);
    let front = addr("galaga_front");
    let start = addr("galaga_start");
    let regions = [
        (video, 64),
        (video + 0x3e0, 32),
        (start + START_DELAY - 16, 16),
        (start + 29, 1),
        (front + 5, 1),
        (front + 11 + 10, 1),
        (addr("galaga_bonus_audit"), 2),
    ];
    let bytes = regions.iter().map(|r| r.1).sum::<usize>();
    let length = 2 + 2 * bytes;
    let (cases, rest) = data.split_at(4096 * length);
    for (i, row) in cases.chunks_exact(length).enumerate() {
        cpu.memory()[front + 3] = row[0];
        cpu.memory()[addr("galaga_collect_points__arg0")] = row[1];
        let (mut before, mut after) = row[2..].split_at(bytes);
        for (base, n) in regions {
            cpu.memory()[base..base + n].copy_from_slice(&before[..n]);
            before = &before[n..];
        }
        cpu.call(symbols["galaga_collect_points"]);
        for (base, n) in regions {
            assert_eq!(
                &cpu.memory()[base..base + n],
                &after[..n],
                "points case {i} at ${base:04x}"
            );
            after = &after[n..];
        }
    }
    println!("4096 score and bonus cases matched");
    rest
}

// test_hits in hits.h exports each shot slot and two copies of the touched
// regions. The motion flags are the final byte of each 20-byte record.
fn test_hits(cpu: &mut Cpu, symbols: &BTreeMap<String, u16>, data: &[u8]) {
    let addr = |name: &str| usize::from(symbols[name]);
    let player = addr("galaga_start");
    let flights = addr("galaga_flights");
    let slot = addr("galaga_shot_contacts__arg0");
    let mut regions = vec![
        (addr("galaga_prompt") + 1, 512),
        (addr("galaga_hits"), 103),
        (player, 62),
        (player + 189, 16),
        (player + 209, 1),
        (addr("galaga_front") + 11, 24),
        (addr("galaga_clock") + 4, 1),
        (addr("galaga_grid") + 65, 2),
    ];
    regions.extend((0..12).map(|i| (flights + 20 * i + 19, 1)));
    const PLANE: usize = 733;
    const RECORD: usize = 1 + 2 * PLANE;
    assert_eq!(data.len(), 2_456 * RECORD);
    for (i, record) in data.chunks_exact(RECORD).enumerate() {
        let ram = cpu.memory();
        ram[slot] = record[0];
        let mut cursor = 1;
        for &(at, len) in &regions {
            ram[at..at + len].copy_from_slice(&record[cursor..cursor + len]);
            cursor += len;
        }
        assert_eq!(cursor, 1 + PLANE);
        cpu.call(symbols["galaga_shot_contacts"]);
        let ram = cpu.memory();
        for &(at, len) in &regions {
            assert_eq!(
                &ram[at..at + len],
                &record[cursor..cursor + len],
                "contact case {i} at {at:04x}"
            );
            cursor += len;
        }
    }
}

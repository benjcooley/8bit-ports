fn test_wave(cpu: &mut Cpu, symbols: &BTreeMap<String, u16>, data: &[u8]) {
    let wave = usize::from(symbols["galaga_wave"]);
    let frame = usize::from(symbols["galaga_clock"]);
    let player = usize::from(symbols["galaga_start"]);
    let captured = usize::from(symbols["galaga_prompt"]) + 1 + 128 + 4;
    assert_eq!(data.len(), 1020 * 135);
    for row in data.chunks_exact(135) {
        let (header, expected) = row.split_at(5);
        let [stage, dual, returning, seed, image] = *header else {
            unreachable!()
        };
        let ram = cpu.memory();
        ram[wave..wave + 130].fill(seed);
        ram[frame] = seed;
        ram[player] = stage;
        ram[player + 4] = stage.wrapping_add(1) & 3;
        ram[player + 6] = dual;
        ram[player + 10] = returning;
        ram[captured] = seed;
        cpu.call(symbols["galaga_first_wave"]);
        let ram = cpu.memory();
        assert_eq!(&ram[wave..wave + 130], expected, "wave {header:?}");
        assert_eq!(ram[captured], image);
    }
}

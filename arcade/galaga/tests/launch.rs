// Compare all 12 records, including the unused bytes from previous occupants.
fn test_launch(cpu: &mut Cpu, symbols: &BTreeMap<String, u16>, data: &[u8]) {
    let addr = |name: &str| usize::from(symbols[name]);
    let player = addr("galaga_start");
    let actors = addr("galaga_prompt") + 1;
    let flights = addr("galaga_flights");
    let wave = addr("galaga_wave");
    let delay = addr("galaga_clock") + 3;
    let targets = player + START_DELAY + 4;
    assert_eq!(data.len(), 10240 * 512);
    for (index, row) in data.chunks_exact(512).enumerate() {
        let ram = cpu.memory();
        let cursor = usize::from(row[9]);
        ram[wave + cursor..wave + cursor + 2].copy_from_slice(&row[..2]);
        ram[wave + 129] = 0x35;
        ram[addr("galaga_launch_tick__arg0")] = row[2];
        ram[addr("galaga_launch_tick__arg1")] = row[5];
        ram[player + 1] = row[9];
        ram[player + 3] = 0;
        ram[player + 4] = row[6];
        ram[player + 5] = row[10];
        ram[player + 32] = row[4];
        ram[delay] = row[7];
        ram[targets] = row[8];
        ram[actors..actors + 128].fill(0x80);
        ram[actors + 128..actors + 256].fill(row[8]);
        ram[flights..flights + 240].fill(row[8]);
        for i in 0..12 {
            ram[flights + i * 20 + 19] = 0x80 | u8::from(i < usize::from(row[3]));
        }
        cpu.call(symbols["galaga_launch_tick"]);
        let ram = cpu.memory();
        let result = [
            ram[player + 1],
            ram[player + 3],
            ram[player + 5],
            ram[delay],
            ram[targets],
        ];
        assert_eq!(&result, &row[11..16], "launch {index}");
        assert_eq!(&ram[actors..actors + 256], &row[16..272], "launch {index}");
        assert_eq!(&ram[flights..flights + 240], &row[272..], "launch {index}");
    }
    println!("10240 launch and gate cases matched");
}

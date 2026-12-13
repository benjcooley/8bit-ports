//! Compare a host run and three linked builds with the original music CPU.
mod linked;
use linked::{z80, z80_writes};
use std::{env, fs};

const RESET_BYTES: usize = 46 * 2;
const PREVIOUS: usize = 0xc001;
const LATCH: usize = 0xc800;
const SELECT: u16 = 0xe000;
const DATA: u16 = SELECT + 1;

fn check_ports(events: &[(u16, u8)], select: u16, data: u16, expected: &[u8]) {
    assert_eq!(events.len(), RESET_BYTES);
    for (i, &(port, value)) in events.iter().enumerate() {
        assert_eq!(port, if i % 2 == 0 { select } else { data }, "port {i}");
        assert_eq!(value, expected[i], "write {i}");
    }
}

#[derive(Default)]
struct Cost {
    calls: u64,
    clocks: u64,
    instructions: usize,
    peak: u64,
}
impl Cost {
    fn add(&mut self, instructions: usize, clocks: u64) {
        self.calls += 1;
        self.clocks += clocks;
        self.instructions += instructions;
        self.peak = self.peak.max(clocks);
    }
    fn report(&self, name: &str) {
        println!(
            "{name} poll, {} cases, mean {:.1} instructions, {:.1} clocks, peak {}",
            self.calls,
            self.instructions as f64 / self.calls as f64,
            self.clocks as f64 / self.calls as f64,
            self.peak
        );
    }
}

fn reference(chip: &[u8], host: &[u8]) {
    let mut cpu = z80::Cpu::new(chip, 0);
    cpu.allow_memory(0xc000, 2048);
    cpu.allow_memory(SELECT, 2);
    cpu.trace(SELECT, 2);
    for (pass, &seed) in [0, 0xa5].iter().enumerate() {
        // Start after interrupt and stack setup. Use the runner's private
        // stack, with writable driver RAM initially clean or dirty.
        cpu.memory[0xc000..LATCH].fill(seed);
        cpu.accesses.clear();
        cpu.pc = 0x70;
        cpu.steps = 0;
        cpu.cycles = 0;
        while cpu.pc != 9 {
            assert!(cpu.steps < 10000);
            cpu.memory[DATA as usize] = 0; // FM status always ready for a write
            cpu.step().unwrap();
        }
        assert_eq!(cpu.memory[PREVIOUS], 0);
        assert_eq!(cpu.sp, 0xfffe);
        check_ports(
            &z80_writes(&cpu.accesses),
            SELECT,
            DATA,
            &host[pass * RESET_BYTES..],
        );
        if pass == 0 {
            println!(
                "Original reset, {} instructions, {} clocks including RAM clear and delay",
                cpu.steps, cpu.cycles
            );
        }
    }
    cpu.accesses.clear();
    let mut cost = Cost::default();
    for (pair, expected) in host[2 * RESET_BYTES..].chunks_exact(2).enumerate() {
        cpu.memory[PREVIOUS] = (pair >> 8) as u8;
        cpu.memory[LATCH] = pair as u8;
        // Stop on RET or at the first instruction of the table lookup.
        cpu.pc = 0x019d;
        cpu.sp = 0xfffc;
        cpu.memory[0xfffc..0xfffe].fill(0xff);
        cpu.steps = 0;
        cpu.cycles = 0;
        while !matches!(cpu.pc, 0xffff | 0x01b4) {
            assert!(cpu.steps < 32);
            cpu.step().unwrap();
        }
        assert_eq!(
            [u8::from(cpu.pc == 0x01b4), cpu.memory[PREVIOUS]],
            expected,
            "{pair:04x}"
        );
        cost.add(cpu.steps, cpu.cycles);
    }
    assert!(cpu.accesses.is_empty());
    cost.report("Original Z80");
}

fn check_image(args: &mut impl Iterator<Item = String>, host: &[u8]) {
    let (name, mut cpu, labels) = linked::load(args);
    let select = labels["sf_music_select"];
    let data = labels["sf_music_data"];
    let previous = labels["sf_music_previous"] as usize;
    let reset = labels["sf_music_reset"];
    let poll = labels["sf_music_poll"];
    let command = labels["sf_music_poll__arg0"] as usize;
    let result = labels["sf_music_poll__result"] as usize;
    cpu.trace_ports(select, data);
    let mut cost = Cost::default();
    for (pass, &seed) in [0, 0xa5].iter().enumerate() {
        cpu.memory()[previous] = seed;
        let (steps, cycles) = cpu.call(reset);
        assert_eq!(cpu.memory()[previous], 0);
        let events = cpu.writes(select, data);
        check_ports(&events, select, data, &host[pass * RESET_BYTES..]);
        if pass == 0 {
            println!("{name} reset, {steps} instructions, {cycles} clocks for 46 FM writes");
        }
    }
    for (pair, expected) in host[2 * RESET_BYTES..].chunks_exact(2).enumerate() {
        cpu.memory()[previous] = (pair >> 8) as u8;
        cpu.memory()[command] = pair as u8;
        let (steps, cycles) = cpu.call(poll);
        cost.add(steps, cycles);
        assert!(cpu.writes(select, data).is_empty());
        let observed = [cpu.memory()[result], cpu.memory()[previous]];
        assert_eq!(observed, expected, "{name} {pair:04x}");
    }
    cost.report(&name);
}

fn main() {
    let mut args = env::args().skip(1);
    let chip = fs::read(args.next().unwrap()).unwrap();
    let host = fs::read(args.next().unwrap()).unwrap();
    assert_eq!(host.len(), RESET_BYTES * 2 + 65536 * 2);
    reference(&chip, &host);
    for _ in 0..3 {
        check_image(&mut args, &host);
    }
    assert!(args.next().is_none());
}

//! Compare the board's 8080 code with a host trace for two small routines.
//! These paths use instructions common to both CPUs. They depend only on
//! carry, sign and zero, never parity, decimal adjust or undocumented flags.
//! The execution engine's Z80 cycle count is not an 8080 timing measurement.
#[path = "../../../../compiler/tests/z80_support/mod.rs"]
mod z80;
use std::{env, fs};

fn run(cpu: &mut z80::Cpu, start: u16, stop: u16) -> usize {
    cpu.pc = start;
    cpu.steps = 0;
    while cpu.pc != stop {
        assert!(cpu.steps < 256, "missed exit at {stop:04x}");
        cpu.step().unwrap();
    }
    cpu.steps
}

fn main() {
    let mut args = env::args().skip(1);
    let program = fs::read(args.next().unwrap()).unwrap();
    let trace = fs::read(args.next().unwrap()).unwrap();
    let mut result = trace.into_iter();
    let mut cpu = z80::Cpu::new(&program, 0);
    cpu.allow_memory(0x2000, 1024);
    let mut moves = 0;
    for x in 16..=185 {
        for buttons in 0..4 {
            // Start immediately after reading the active player's switch
            // port. Stop before the player drawing and timer writes.
            cpu.a = buttons << 5;
            cpu.b = x + 32;
            cpu.memory[0x201b] = cpu.b;
            run(&mut cpu, 0x0366, 0x036f);
            assert_eq!(
                result.next(),
                Some(cpu.memory[0x201b] - 32),
                "x={x} mask={buttons}"
            );
            moves += 1;
        }
    }
    let mut positions = 0;
    for x in 0..=48 {
        for y in (48..=160).step_by(8) {
            cpu.memory[0x2009] = y;
            cpu.memory[0x200a] = x + 32;
            for index in 0..55 {
                // RET Z alone terminates the column loop. Execute it with
                // a sentinel address on the test CPU's private stack.
                cpu.l = index;
                cpu.sp = 0xfffc;
                cpu.memory[0xfffc..0xfffe].fill(0xff);
                run(&mut cpu, 0x017a, 0xffff);
                let point = [cpu.c - 32, cpu.l];
                // Select the row's first pose, excluding the animation
                // offset and hardware shifter.
                cpu.memory[0x2004] = cpu.d;
                cpu.memory[0x2005] = 0;
                cpu.set_hl(0x2002);
                run(&mut cpu, 0x0117, 0x0128);
                let actual = [
                    result.next().unwrap(),
                    result.next().unwrap(),
                    result.next().unwrap(),
                ];
                assert_eq!(
                    actual,
                    [point[0], point[1], cpu.l],
                    "rack={x},{y} slot={index}"
                );
                positions += 1;
            }
        }
    }
    assert_eq!(result.next(), None);
    println!(
        "{moves} control cases and {positions} positions and poses match the board instructions"
    );
}

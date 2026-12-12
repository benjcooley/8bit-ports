// Run the linked self-test with the compiler's independent instruction runners.
#![allow(dead_code)]
#[path = "../../../../compiler/tests/support/mod.rs"]
mod mos;
#[path = "../../../../compiler/tests/z80_support/mod.rs"]
mod z80;

enum Machine {
    Mos(mos::Cpu),
    Z80(z80::Cpu),
}

impl Machine {
    fn memory(&mut self) -> &mut [u8] {
        match self {
            Machine::Mos(cpu) => &mut cpu.memory[..],
            Machine::Z80(cpu) => &mut cpu.memory[..],
        }
    }

    fn call(&mut self, entry: u16) {
        match self {
            Machine::Mos(cpu) => {
                cpu.call_with_limit(entry, &[], 10_000_000).unwrap();
            }
            Machine::Z80(cpu) => cpu.call_with_limit(entry, 10_000_000).unwrap(),
        }
    }
}

// Each trace comes from the independent Z80 program, including the button
// samples used before the first traced image. Resolve all symbols at link time.
fn replay(cpu: &mut Machine, mut args: impl Iterator<Item = String>) {
    let Some(path) = args.next() else { return };
    let mut number = || args.next().unwrap().parse::<u16>().unwrap();
    let (reset, tick) = (number(), number());
    let planes = [(number() as usize, 1024), (number() as usize, 384)];
    let inputs = [number(), number(), number(), number()];
    let data = std::fs::read(path).unwrap();
    let mut cursor = data.as_slice();
    let mut frames = 0;
    let mut images = 0;
    while let Some((&command, rest)) = cursor.split_first() {
        cursor = rest;
        match command {
            0 => cpu.call(reset),
            1 => {
                for (address, byte) in inputs.iter().zip(&cursor[..4]) {
                    cpu.memory()[*address as usize] = *byte;
                }
                cursor = &cursor[4..];
                cpu.call(tick);
                frames += 1;
            }
            2 => {
                for (address, size) in planes {
                    let actual = &cpu.memory()[address..address + size];
                    let expected = &cursor[..size];
                    if let Some(i) = actual.iter().zip(expected).position(|(a, b)| a != b) {
                        panic!(
                            "frame {frames} address {:#06x}: native {:02x} expected {:02x}",
                            address + i,
                            actual[i],
                            expected[i]
                        );
                    }
                    cursor = &cursor[size..];
                }
                images += 1;
            }
            _ => panic!("unexpected record {command}"),
        }
    }
    assert_eq!(images, 4 * (770 + 160 + 64));
    println!("{frames} native frames, {images} matching tile and sprite images");
}

fn main() {
    let mut args = std::env::args().skip(1);
    let target = args.next().unwrap();
    let image = std::fs::read(args.next().unwrap()).unwrap();
    let mut number = || args.next().unwrap().parse::<u16>().unwrap();
    let (origin, ram, length) = (number(), number(), number() as usize);
    let (entry, result) = (number(), number() as usize);
    let mut machine = match target.as_str() {
        "6502" => {
            let mut cpu = mos::Cpu::new(&image, origin);
            cpu.allow_user_memory(ram, length).unwrap();
            Machine::Mos(cpu)
        }
        "z80" => {
            let mut cpu = z80::Cpu::new(&image, origin);
            cpu.allow_memory(ram, length);
            Machine::Z80(cpu)
        }
        _ => panic!("unexpected target {target}"),
    };
    machine.call(entry);
    assert_eq!(machine.memory()[result], 0, "{target} failed dk_selftest");
    println!("{target} native self-test passed");
    replay(&mut machine, args);
}

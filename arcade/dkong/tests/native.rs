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

    // Instructions and clocks are distinct. Include the final return
    // instruction and exclude the synthetic caller's stack setup.
    fn call(&mut self, entry: u16) -> (usize, u64) {
        match self {
            Machine::Mos(cpu) => {
                let (_, steps) = cpu.call_with_limit(entry, &[], 10_000_000).unwrap();
                (steps, cpu.last_cycles())
            }
            Machine::Z80(cpu) => {
                cpu.call_with_limit(entry, 10_000_000).unwrap();
                (cpu.steps, cpu.cycles)
            }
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
    let stage = number() as usize;
    let inputs = [number(), number(), number(), number()];
    let data = std::fs::read(path).unwrap();
    let mut cursor = data.as_slice();
    let mut frames = 0;
    let mut images = 0;
    let mut player_states = 0;
    let mut costs = Vec::new();
    let mut instructions = 0;
    while let Some((&command, rest)) = cursor.split_first() {
        cursor = rest;
        match command {
            0 => {
                cpu.call(reset);
            }
            1 | 4 => {
                for (address, byte) in inputs.iter().zip(&cursor[..4]) {
                    cpu.memory()[*address as usize] = *byte;
                }
                cursor = &cursor[4..];
                let (steps, cycles) = cpu.call(tick);
                if command == 4 {
                    instructions += steps;
                    costs.push(cycles);
                }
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
            3 => {
                // The board stores integer pixels before fractions. The
                // two generated machines store 8.8 words low byte first.
                let actual = &cpu.memory()[stage..stage + 38];
                for (i, expected) in cursor[..38].iter().enumerate() {
                    let index = if (16..20).contains(&i) { i ^ 1 } else { i };
                    assert_eq!(actual[index], *expected, "frame {frames} player byte {i}");
                }
                player_states += 1;
                cursor = &cursor[38..];
            }
            _ => panic!("unexpected record {command}"),
        }
    }
    let count = costs.len();
    // Girders and rivets, then level two, then level three through conveyors.
    let level_play = (1_376 + 1_509) + (1_315 + 877 + 1_845) + (1_350 + 848);
    // Continue through four falls on the elevators and six stationary
    // girder lives in the independent two-player replay.
    let ending_play = 4 * 54 + 6 * 198;
    assert_eq!(count, 4 * 600 + 198 + level_play + ending_play);
    costs.sort_unstable();
    let unit = match cpu {
        Machine::Mos(_) => "6502 cycles",
        Machine::Z80(_) => "Z80 T-states",
    };
    println!(
        "{count} active frames, {} mean instructions, {unit} mean {}, p95 {}, max {}",
        instructions / count,
        costs.iter().sum::<u64>() / count as u64,
        costs[(count * 95 - 1) / 100],
        costs[count - 1]
    );
    // The attract test records two consecutive cycles after the two boot frames.
    let attract = 6_041 - 2;
    let credit_prompt = 1 + 2 * 32;
    let level_images = 1 + level_play + (505 + 993) + (505 + 513 + 993) + (505 + 555);
    let opening_images = 5 * (770 + 160 + 64) + 4 * 600 + 198 + 296 + 226;
    // The first route adds 2,272 ticks to the entry screen, 46 editing,
    // 128 to return to attract, then another coin. The paired run omits
    // the two boot frames from its image count.
    let ending_images = 2_272 + 46 + 128 + 3 + (7_004 - 2);
    assert_eq!(images, opening_images + attract + credit_prompt + level_images + ending_images);
    // The exit stays in phase 22 until the height wait. Setup and
    // spawn add 65 actor records per board.
    let level_states = 1 + level_play + (232 + 544) + (232 + 240 + 544) + (232 + 282) + 7 * 65;
    let ending_states = 1_962 + 3_749;
    assert_eq!(player_states, 6 * 65 + 4 * 600 + 198 + 296 + level_states + ending_states);
    println!("{frames} native frames, {images} matching tile and sprite images, {player_states} matching player records");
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

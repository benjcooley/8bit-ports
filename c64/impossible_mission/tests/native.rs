// Run the cc8b-linked 6502 and Z80 binaries for Impossible Mission using the
// compiler's independent instruction runners, checking both the ROM-free
// self-test and the original C64 6502 reference trace.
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

    fn call(&mut self, entry: u16) -> u64 {
        match self {
            Machine::Mos(cpu) => {
                cpu.call_with_limit(entry, &[], 50_000_000).unwrap();
                cpu.last_cycles()
            }
            Machine::Z80(cpu) => {
                cpu.call_with_limit(entry, 50_000_000).unwrap();
                0
            }
        }
    }
}

fn replay(target: &str, cpu: &mut Machine, mut args: impl Iterator<Item = String>) {
    let Some(path) = args.next() else { return };
    let mut num = || args.next().unwrap().parse::<u16>().unwrap();
    let gen_entry = num();
    let gen_arg0 = num() as usize;
    let gen_arg1 = num() as usize;
    let gen_arg2 = num() as usize;
    let irq_entry = num();
    let irq_result = num() as usize;
    let scroll_entry = num();
    let scroll_result = num() as usize;
    let sym_map = num() as usize;
    let sym_grid = num() as usize;
    let sym_pw = num() as usize;
    let sym_cards = num() as usize;
    let sym_pieces = num() as usize;
    let sym_furn = num() as usize;
    let sym_out = num() as usize;
    let sym_screen = num() as usize;
    let sym_color = num() as usize;

    let data = std::fs::read(path).unwrap();
    let mut cursor = data.as_slice();
    let mut missions = 0u32;
    let mut irq_checks = 0u32;
    let mut scroll_checks = 0u32;
    let mut max_mission_cycles = 0u64;
    let mut irq_cycles = 0u64;
    let mut scroll_cycles = 0u64;

    while let Some((&kind, rest)) = cursor.split_first() {
        cursor = rest;
        match kind {
            0 => {
                let (lo, hi, raster) = (cursor[0], cursor[1], cursor[2]);
                cursor = &cursor[3..];
                cpu.memory()[gen_arg0] = lo;
                cpu.memory()[gen_arg1] = hi;
                cpu.memory()[gen_arg2] = raster;
                let cyc = cpu.call(gen_entry);
                if cyc > max_mission_cycles {
                    max_mission_cycles = cyc;
                }
                let checks = [
                    ("im_map", sym_map, 816usize),
                    ("im_room_grid", sym_grid, 54),
                    ("im_password", sym_pw, 9),
                    ("im_cards", sym_cards, 1296),
                    ("im_pieces", sym_pieces, 144),
                    ("im_furniture", sym_furn, 126),
                ];
                for (name, addr, len) in checks {
                    let expected = &cursor[..len];
                    let actual = &cpu.memory()[addr..addr + len];
                    if let Some(i) = actual.iter().zip(expected).position(|(a, b)| a != b) {
                        panic!(
                            "{target} mission {missions} {name}[{i}]: native {:02x} expected {:02x}",
                            actual[i], expected[i]
                        );
                    }
                    cursor = &cursor[len..];
                }
                missions += 1;
            }
            1 => {
                irq_cycles = cpu.call(irq_entry);
                assert_eq!(cpu.memory()[irq_result], 0, "{target} irq test failed");
                let expected = &cursor[..10];
                let actual = &cpu.memory()[sym_out..sym_out + 10];
                assert_eq!(actual, expected, "{target} 600-frame IRQ state mismatch");
                cursor = &cursor[10..];
                irq_checks += 1;
            }
            2 => {
                scroll_cycles = cpu.call(scroll_entry);
                assert_eq!(cpu.memory()[scroll_result], 0, "{target} scroll test failed");
                for (name, addr) in [("im_screen", sym_screen), ("im_color", sym_color)] {
                    let expected = &cursor[..1000];
                    let actual = &cpu.memory()[addr..addr + 1000];
                    if let Some(i) = actual.iter().zip(expected).position(|(a, b)| a != b) {
                        panic!(
                            "{target} elevator scroll {name}[{i}]: native {:02x} expected {:02x}",
                            actual[i], expected[i]
                        );
                    }
                    cursor = &cursor[1000..];
                }
                scroll_checks += 1;
            }
            _ => panic!("unexpected trace record {kind}"),
        }
    }
    assert_eq!(missions, 4);
    assert_eq!(irq_checks, 1);
    assert_eq!(scroll_checks, 1);
    if target == "6502" {
        println!(
            "{target} native replay passed: {missions} missions (peak {max_mission_cycles} cyc), 76 elevator scroll frames ({scroll_cycles} cyc total), 600 ticks ({irq_cycles} cyc total, {} cyc/frame)",
            irq_cycles / 600
        );
    } else {
        println!("{target} native replay passed: {missions} missions, 76 elevator scroll frames, 600 ticks");
    }
}

fn main() {
    let mut args = std::env::args().skip(1);
    let target = args.next().unwrap();
    let image = std::fs::read(args.next().unwrap()).unwrap();
    let data_file = args.next().unwrap();
    let mut num = || args.next().unwrap().parse::<u16>().unwrap();
    let (origin, ram, length) = (num(), num(), num() as usize);
    let data_origin = num() as usize;
    let (entry, result) = (num(), num() as usize);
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
    let init_data = std::fs::read(&data_file).unwrap();
    if !init_data.is_empty() {
        machine.memory()[data_origin..data_origin + init_data.len()].copy_from_slice(&init_data);
    }
    let cycles = machine.call(entry);
    let code = machine.memory()[result];
    assert_eq!(code, 0, "{target} failed im_selftest with code {code}");
    if target == "6502" {
        println!("{target} native self-test passed ({cycles} cycles)");
    } else {
        println!("{target} native self-test passed");
    }
    replay(&target, &mut machine, args);
}

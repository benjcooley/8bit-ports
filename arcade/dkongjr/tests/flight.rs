// Additional *original* opcodes reached through $1bb2. The shared runner
// deliberately accepts only the instruction forms emitted by cc8b. Keep
// the extra board operations local and charge every CPIR repetition.
use super::z80::{Cpu, C, H, N, PV, S, Z};

fn push(cpu: &mut Cpu, word: u16) {
    cpu.sp -= 2;
    let at = usize::from(cpu.sp);
    cpu.memory[at..at + 2].copy_from_slice(&word.to_le_bytes());
}

pub fn run(cpu: &mut Cpu) {
    cpu.pc = 0x1ac3;
    cpu.sp = 0xfffe;
    cpu.cycles = 0;
    cpu.steps = 0;
    push(cpu, 0xffff);
    let (mut a, mut f) = (0, 0);
    while cpu.pc != 0xffff {
        assert!(cpu.steps < 2000);
        let at = usize::from(cpu.pc);
        let op = cpu.memory[at];
        let next = cpu.memory[at + 1];
        let cycles = match (op, next) {
            (0x08, _) => {
                std::mem::swap(&mut a, &mut cpu.a);
                std::mem::swap(&mut f, &mut cpu.f);
                cpu.pc += 1;
                4
            }
            (0xef | 0xf7, _) => {
                push(cpu, cpu.pc + 1);
                cpu.pc = u16::from(op & 0x38);
                11
            }
            (0xed, 0xb1) => {
                let byte = cpu.memory[usize::from(cpu.hl())];
                let diff = cpu.a.wrapping_sub(byte);
                cpu.set_hl(cpu.hl().wrapping_add(1));
                cpu.set_bc(cpu.bc().wrapping_sub(1));
                cpu.f = (cpu.f & C) | N | (diff & S);
                if diff == 0 {
                    cpu.f |= Z;
                }
                if (cpu.a ^ byte ^ diff) & 16 != 0 {
                    cpu.f |= H;
                }
                if cpu.bc() != 0 {
                    cpu.f |= PV;
                }
                if cpu.bc() != 0 && diff != 0 {
                    21
                } else {
                    cpu.pc += 2;
                    16
                }
            }
            (0xdd, 0xcb) => {
                let index = usize::from(
                    cpu.ix
                        .wrapping_add_signed(i16::from(cpu.memory[at + 2] as i8)),
                );
                cpu.pc += 4;
                match cpu.memory[at + 3] {
                    0x46 => {
                        cpu.f = (cpu.f & C) | H;
                        if cpu.memory[index] & 1 == 0 {
                            cpu.f |= Z | PV;
                        }
                        20
                    }
                    0xbe => {
                        cpu.memory[index] &= 0x7f;
                        23
                    }
                    0xfe => {
                        cpu.memory[index] |= 0x80;
                        23
                    }
                    other => panic!("unexpected indexed bit operation {other:02x} at {at:04x}"),
                }
            }
            (0xdd, 0xe5) => {
                push(cpu, cpu.ix);
                cpu.pc += 2;
                15
            }
            (0xdd, 0xe1) => {
                let sp = usize::from(cpu.sp);
                cpu.ix = u16::from_le_bytes([cpu.memory[sp], cpu.memory[sp + 1]]);
                cpu.sp += 2;
                cpu.pc += 2;
                14
            }
            (0xdd, 0x19) => {
                let sum = u32::from(cpu.ix) + u32::from(cpu.de());
                cpu.f &= S | Z | PV;
                if (cpu.ix & 4095) + (cpu.de() & 4095) > 4095 {
                    cpu.f |= H;
                }
                if sum > 65535 {
                    cpu.f |= C;
                }
                cpu.ix = sum as u16;
                cpu.pc += 2;
                15
            }
            _ => {
                cpu.step().unwrap_or_else(|e| panic!("{e} at {at:04x}"));
                continue;
            }
        };
        if let Some(hits) = cpu.profile_hits.as_mut() {
            hits[at] += 1;
        }
        cpu.steps += 1;
        cpu.cycles += cycles;
    }
    assert_eq!(cpu.sp, 0xfffe);
}

// A row fixture uses the board's rotated layout. Column 255 fills the
// entire row. Any other value describes a single tile under one foot.
pub fn terrain(memory: &mut [u8], header: &[u8]) {
    memory.fill(0);
    let row = usize::from(header[3]);
    for col in 0..32 {
        if header[5] == 255 || header[5] == col {
            memory[usize::from(col) * 32 + row] = header[4];
        }
    }
}

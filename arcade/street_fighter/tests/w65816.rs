//! Execute a cc8b near call in native mode, with the bank-zero storage
//! described in the linked image. No firmware or video hardware is used.
use m65c816::{flags, Bus, Cpu};
use std::ops::Range;

pub struct Machine {
    pub memory: Vec<u8>,
    pub ports: Option<[u16; 2]>,
    pub writes: Vec<(u16, u8)>,
    code: Range<usize>,
    ram: Range<usize>,
    direct: Range<usize>,
}

impl Bus for Machine {
    fn read(&mut self, address: u32) -> u8 {
        self.memory[address as usize]
    }

    fn write(&mut self, address: u32, value: u8) {
        let at = address as usize;
        assert!(
            self.ram.contains(&at) || self.direct.contains(&at) || (0x100..0x200).contains(&at),
            "unexpected 65816 write to ${at:06x}"
        );
        if self
            .ports
            .is_some_and(|addresses| addresses.contains(&(at as u16)))
        {
            self.writes.push((at as u16, value));
        }
        self.memory[at] = value;
    }
}

impl Machine {
    pub fn new(image: &[u8], code: Range<usize>, ram: Range<usize>, direct: Range<usize>) -> Self {
        let mut memory = vec![0; 65536];
        memory[code.start..code.start + image.len()].copy_from_slice(image);
        Self {
            memory,
            ports: None,
            writes: Vec::new(),
            code,
            ram,
            direct,
        }
    }

    pub fn call(&mut self, address: u16) -> (usize, u64) {
        const EXIT: u16 = 0xfffe;
        self.writes.clear();
        let mut cpu = Cpu::new();
        let widths = flags::MEMORY | flags::INDEX;
        cpu.regs.e = false;
        cpu.regs.p = widths | flags::IRQ_DISABLE;
        cpu.regs.pc = address;
        // Supply the saved PC of a near JSR and nonzero scratch registers.
        cpu.regs.s = 0x1fd;
        self.memory[0x1fe..0x200].copy_from_slice(&(EXIT - 1).to_le_bytes());
        cpu.regs.a = 0x5aa5;
        cpu.regs.x = 0x55;
        cpu.regs.y = 0xaa;
        for steps in 1..=100_000 {
            let pc = cpu.regs.pc24() as usize;
            assert!(self.code.contains(&pc), "escaped 65816 code at ${pc:06x}");
            cpu.step(self);
            if cpu.regs.pc == EXIT {
                assert_eq!(self.memory[pc], 0x60, "expected RTS");
                assert_eq!(cpu.regs.s, 0x1ff);
                assert!(!cpu.regs.e);
                assert_eq!((cpu.regs.d, cpu.regs.dbr, cpu.regs.pbr), (0, 0, 0));
                assert_eq!(cpu.regs.p & (widths | flags::DECIMAL), widths);
                return (steps, cpu.cycles);
            }
        }
        panic!("no return from ${address:04x}");
    }
}

#!/usr/bin/env python3
"""Execute the bootstrap LZ4 decoder as native 65C02 instructions.

Requires ca65/ld65 and py65==1.2.0. The native reader fixture switches banked
input and restores the output bank on every byte, including $BFFF crossings.
Independent format vectors and generated command streams provide expected bytes;
no translation of the assembly algorithm is used as the expected result.
"""
from pathlib import Path
import json
import os
import random
import subprocess
import unittest

from py65.devices.mpu65c02 import MPU

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / 'build/x16-unpack-lz'
RETURN = 0x0200
ERROR = 0x0201

READER = r'''.setcpu "65C02"
.segment "READER"
.export x16_unpack_getbyte, x16_unpack_error
x16_unpack_error = $0201
; $22/$23 input address, $24 input bank, $25 saved byte, $26/$27 size.
x16_unpack_getbyte:
    lda $26
    ora $27
    beq exhausted
    lda $00
    pha
    lda $24
    sta $00
    lda ($22)
    sta $25
    inc $22
    bne not_page
    inc $23
not_page:
    lda $23
    cmp #$c0
    bne not_bank
    lda #$a0
    sta $23
    inc $24
not_bank:
    pla
    sta $00
    lda $26
    bne :+
    dec $27
:   dec $26
    lda $25
    rts
exhausted:
    jmp x16_unpack_error
'''


def extension(length):
    """LZ4 length representation, independent of any match-search algorithm."""
    if length < 15:
        return b''
    quotient, remainder = divmod(length-15, 255)
    return bytes([255])*quotient + bytes([remainder])


def command(literals, match_length=0, distance=0):
    match_code = max(0, match_length-4)
    result = bytes([(min(len(literals),15)<<4) | min(match_code,15)])
    result += extension(len(literals)) + literals
    if match_length:
        assert 4 <= match_length and 1 <= distance <= 65535
        result += distance.to_bytes(2,'little') + extension(match_code)
    return result


class BankMemory:
    def __init__(self, code, reader):
        self.ram = bytearray([0xCD])*65536
        self.banks = [bytearray([0xCD])*8192 for _ in range(64)]
        self.ram[0x0400:0x0400+len(code)] = code
        self.ram[0xE000:0xE000+len(reader)] = reader
        self.ram[0] = 1
        self.writes = []
        self.bank_switches = []

    def __getitem__(self, address):
        address &= 65535
        if 0xA000 <= address < 0xC000:
            return self.banks[self.ram[0]][address-0xA000]
        return self.ram[address]

    def __setitem__(self, address, value):
        address &= 65535
        value &= 255
        bank = self.ram[0] if 0xA000 <= address < 0xC000 else None
        self.writes.append((address,bank,value))
        if address == 0:
            self.bank_switches.append(value)
        if bank is None:
            self.ram[address] = value
        else:
            self.banks[bank][address-0xA000] = value

    def bytes(self, address, length):
        return bytes(self[(address+i)&65535] for i in range(length))


class NativeUnpackTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        BUILD.mkdir(parents=True,exist_ok=True)
        (BUILD/'reader.s').write_text(READER)
        reader_name = str(BUILD/'reader.bin').replace('\\','\\\\').replace('"','\\"')
        (BUILD/'unpack.cfg').write_text(
            'MEMORY { BOOT:start=$0400,size=$0400,file=%O; '
            f'READ:start=$E000,size=$1000,file="{reader_name}"; }}\n'
            'SEGMENTS { BOOTSTRAP:load=BOOT,type=ro; READER:load=READ,type=ro; }\n')
        subprocess.run(['ca65',str(HERE/'unpack_lz.s'),'-o',str(BUILD/'unpack.o'),
                        '-l',str(BUILD/'unpack.lst')],check=True)
        subprocess.run(['ca65',str(BUILD/'reader.s'),'-o',str(BUILD/'reader.o')],check=True)
        subprocess.run(['ld65','-C',str(BUILD/'unpack.cfg'),'-o',str(BUILD/'unpack.bin'),
                        '-Ln',str(BUILD/'unpack.lbl'),str(BUILD/'unpack.o'),str(BUILD/'reader.o')],check=True)
        cls.code=(BUILD/'unpack.bin').read_bytes()
        cls.reader=(BUILD/'reader.bin').read_bytes()
        cls.total_output=0
        cls.total_cases=0
        cls.max_cycles=0

    @classmethod
    def tearDownClass(cls):
        print(f'\nLZ bootstrap: {len(cls.code)} bytes, {cls.total_cases} native cases, '
              f'{cls.total_output} output bytes, peak {cls.max_cycles} cycles')

    def decode(self, packed, expected=None, *, output_size=None, destination=0x2000,
               input_address=0xA000, reject=False):
        if output_size is None:
            output_size=len(expected)
        self.assertLessEqual(output_size,65535)
        self.assertLessEqual(len(packed),65535)
        m=BankMemory(self.code,self.reader)
        input_bank=8
        for i,value in enumerate(packed):
            offset=input_address-0xA000+i
            m.banks[input_bank+offset//8192][offset%8192]=value
        initial_banks=[bytes(bank) for bank in m.banks]
        m.ram[0x22:0x28]=(input_address.to_bytes(2,'little') + bytes([input_bank,0]) +
                           len(packed).to_bytes(2,'little'))
        m.ram[0x30:0x34]=destination.to_bytes(2,'little')+output_size.to_bytes(2,'little')
        m.ram[0x34:0x40]=bytes([0x73])*12
        initial_ram=bytes(m.ram)
        cpu=MPU(memory=m)
        cpu.pc=0x0400;cpu.sp=255;cpu.p=(cpu.p & ~8)|4
        cpu.stPushWord(RETURN-1)
        steps=0
        while cpu.pc not in (RETURN,ERROR):
            cpu.step();steps+=1
            if steps>4_000_000:
                self.fail('Native decoder did not terminate')
        self.assertEqual(cpu.pc,ERROR if reject else RETURN)
        self.assertEqual(m[0],1,'Reader must restore output bank')
        self.assertEqual(cpu.p & 12,4,'Decoder must retain I=1 and D=0')
        if not reject:
            self.assertEqual(m.bytes(destination,output_size),expected)
            self.assertEqual(m.bytes(0x30,2),((destination+output_size)&65535).to_bytes(2,'little'))
            self.assertEqual(m.bytes(0x32,2),b'\0\0')
            self.assertEqual(m.bytes(0x26,2),b'\0\0','Valid vectors consume their complete blocks')
            self.assertEqual(cpu.sp,255)
        # Every write must stay in output, designated ZP, reader scratch, bank
        # select or stack. An error may leave a valid decoded prefix, never an
        # out-of-bounds write from the malformed run.
        output_addresses={(destination+i)&65535 for i in range(output_size)}
        for address,bank,_ in m.writes:
            output_write=address in output_addresses and (bank is None or bank==1)
            scratch=bank is None and (address==0 or 0x22<=address<0x28 or
                                      0x30<=address<0x40 or 0x100<=address<0x200)
            self.assertTrue(output_write or scratch,f'Unauthorized write {bank}:{address:04x}')
        self.assertEqual(bytes(m.ram[0x0400:0x0800]),initial_ram[0x0400:0x0800])
        self.assertEqual(bytes(m.ram[0xE000:0xF000]),initial_ram[0xE000:0xF000])
        for bank in range(2,64):
            self.assertEqual(bytes(m.banks[bank]),initial_banks[bank],f'Input/guard bank {bank} changed')
        self.assertLessEqual(len(self.code),256,'Decoder must fit the shared bootstrap allowance')
        type(self).total_cases+=1
        type(self).total_output+=0 if reject else output_size
        type(self).max_cycles=max(type(self).max_cycles,cpu.processorCycles)
        return m,cpu.processorCycles

    def test_independent_known_vectors(self):
        for packed,raw in [(b'',b''),(bytes.fromhex('10410100'),b'A'*5),
                           (bytes.fromhex('2461620200'),b'ab'*5),
                           (bytes.fromhex('1f5a010000'),b'Z'*20),
                           (bytes.fromhex('1f5a0100ff00'),b'Z'*275)]:
            with self.subTest(raw_length=len(raw)):self.decode(packed,raw)

    def test_literal_lengths_and_output_page_crossing(self):
        for n in [0,1,14,15,16,254,255,256,269,270,271,510,1024,8192]:
            raw=bytes((i*23+i//256)&255 for i in range(n))
            with self.subTest(n=n):
                self.decode(command(raw) if n else b'',raw,destination=0x20F9)

    def test_match_length_extensions_and_overlapping_copy(self):
        for prefix in [b'Z',b'ab',bytes(range(15))]:
            for n in [4,18,19,20,254,255,256,273,274,275,529,530,8192]:
                raw=(prefix*((len(prefix)+n+len(prefix)-1)//len(prefix)))[:len(prefix)+n]
                with self.subTest(period=len(prefix),length=n):
                    self.decode(command(prefix,n,len(prefix)),raw)

    def test_offset_low_high_and_bank_window_boundaries(self):
        for offset in [1,2,255,256,257,4095,4096,8191,8192,32767]:
            prefix=bytes((i*17+i//251)&255 for i in range(offset))
            n=5
            raw=prefix+bytes(prefix[i%len(prefix)] for i in range(n))
            with self.subTest(offset=offset):self.decode(command(prefix,n,offset),raw)

    def test_compressed_input_bank_crossings(self):
        raw=b'ab'*400
        packed=command(b'ab',len(raw)-2,2)
        for address in range(0xBFF8,0xC000):
            with self.subTest(address=hex(address)):
                m,_=self.decode(packed,raw,input_address=address,destination=0xA000)
                if len(packed)>0xC000-address:self.assertIn(9,m.bank_switches)

    def test_multiple_tokens_and_empty_literal_runs(self):
        packed=command(b'ABC',4,3)+command(b'',19,2)+command(b'xyz')
        first=bytearray(b'ABC')
        for _ in range(4):first.append(first[-3])
        for _ in range(19):first.append(first[-2])
        first.extend(b'xyz')
        self.decode(packed,bytes(first))

    def test_truncated_tokens_runs_offsets_and_extensions_trap(self):
        cases=[(b'',1),(b'\xF0',15),(b'\xF0\xFF',300),(b'\x50abcd',5),
               (b'\x10A',5),(b'\x10A\x01',5),(b'\x1FA\x01\0',25),
               (b'\x1FA\x01\0\xFF',300)]
        for packed,size in cases:
            with self.subTest(packed=packed):self.decode(packed,output_size=size,reject=True)

    def test_zero_backward_before_start_and_oversized_runs_trap(self):
        cases=[(b'\x00\x01\0',4),(b'\x10A\0\0',5),(b'\x10A\x02\0',5),
               (b'\x10A\xFF\xFF',5),(b'\x50abcde',4),
               (command(b'A',5,1),5),(command(b'AB',4,2),5)]
        for packed,size in cases:
            with self.subTest(packed=packed):self.decode(packed,output_size=size,reject=True)

    def test_literal_and_match_word_length_overflow_trap(self):
        self.decode(b'\xF0'+extension(65536),output_size=65535,reject=True)
        self.decode(b'\x1FA\x01\0'+extension(65535),output_size=65535,reject=True)
        self.decode(b'\x1FA\x01\0'+extension(65536),output_size=65535,reject=True)

    def test_seeded_command_sequences(self):
        rng=random.Random(0x16C02)
        for case in range(50):
            expected=bytearray();packed=bytearray()
            for _ in range(rng.randrange(2,15)):
                literals=bytes(rng.randrange(256) for _ in range(rng.randrange(0,30)))
                if not expected and not literals:literals=b'\0'
                expected.extend(literals)
                length=rng.randrange(4,550)
                offset=rng.randrange(1,len(expected)+1)
                packed.extend(command(literals,length,offset))
                for _ in range(length):expected.append(expected[-offset])
            if case&1:
                tail=b'final';packed.extend(command(tail));expected.extend(tail)
            with self.subTest(case=case):self.decode(bytes(packed),bytes(expected))

    def test_actual_rust_encoded_game_blocks_when_available(self):
        # `make x16-test` builds this manifest first, so this checks the actual
        # current Rust streams rather than a developer's optional old fixtures.
        source=Path(os.environ.get('X16_BUILD', ROOT/'build/arcade-x16'))
        if not (source/'single.json').exists():
            self.skipTest('Run make x16 to include actual Rust-encoded game blocks')
        archive=(source/'packed.bin').read_bytes()
        for record in json.loads((source/'single.json').read_text())['records']:
            start=record['compressed_offset']
            packed=archive[start:start+record['compressed_bytes']]
            raw=(source/record['file']).read_bytes()[2:]
            with self.subTest(block=record['file']):
                self.decode(packed,raw,destination=0x0801)


if __name__=='__main__':
    unittest.main(verbosity=2)

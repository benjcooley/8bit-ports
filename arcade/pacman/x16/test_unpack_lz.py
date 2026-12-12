#!/usr/bin/env python3
"""Execute the bootstrap bitstream decoder as native 65C02 instructions.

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
BUILD = Path(os.environ.get('X16_TEST_BUILD', ROOT / 'build/x16-unpack-lz'))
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


class Stream:
    """Test-only writer. Raw bytes bypass an interleaved stream of control bits."""
    def __init__(self):
        self.packed = bytearray()
        self.position = 0

    def bits(self, digits):
        for digit in digits:
            if self.position == 0:
                self.slot = len(self.packed)
                self.packed.append(0)
            self.packed[self.slot] |= int(digit) << (7-self.position)
            self.position = (self.position+1)%8

    def command(self, literals, match_length=0, distance=0):
        for value in literals:
            self.bits('0')
            self.packed.append(value)
        if match_length:
            offset = distance - 1
            if distance <= 32:
                self.bits(f'100{offset:05b}')
            elif distance <= 256:
                self.bits('101')
                self.packed.append(offset)
            elif distance <= 2048:
                self.bits(f'110{offset>>8:03b}')
                self.packed.append(offset & 255)
            else:
                self.bits('111')
                self.packed.extend(offset.to_bytes(2, 'big'))
            for digit in bin(match_length-1)[3:]:
                self.bits('0' + digit)
            self.bits('1')


def command(*args):
    s = Stream()
    s.command(*args)
    return bytes(s.packed)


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
        labels = (BUILD/'unpack.lbl').read_text().splitlines()
        cls.entry = next(int(row.split()[1], 16) for row in labels
                         if row.endswith(' .x16_unpack_lz'))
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
        cpu.pc=self.entry;cpu.sp=255;cpu.p=(cpu.p & ~8)|4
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
        for packed,raw in [(b'',b''),(bytes.fromhex('0041'),b'A'),
                           (bytes.fromhex('404140'),b'A'*3),
                           (bytes.fromhex('404104'),b'A'*6),
                           (bytes.fromhex('20616260'),b'ab'*2),
                           (bytes.fromhex('584100'),b'A'*3),
                           (bytes.fromhex('614100'),b'A'*3),
                           (bytes.fromhex('78410000'),b'A'*3)]:
            with self.subTest(raw_length=len(raw)):self.decode(packed,raw)

    def test_literal_lengths_and_output_page_crossing(self):
        for n in [0,1,7,8,9,15,16,17,254,255,256,257,510,1024,8192]:
            raw=bytes((i*23+i//256)&255 for i in range(n))
            with self.subTest(n=n):
                self.decode(command(raw) if n else b'',raw,destination=0x20F9)

    def test_match_length_extensions_and_overlapping_copy(self):
        for prefix in [b'Z',b'ab',bytes(range(15))]:
            for n in [2,3,4,5,8,9,16,17,254,255,256,257,258,512,513,8192]:
                raw=(prefix*((len(prefix)+n+len(prefix)-1)//len(prefix)))[:len(prefix)+n]
                with self.subTest(period=len(prefix),length=n):
                    self.decode(command(prefix,n,len(prefix)),raw)

    def test_offset_low_high_and_bank_window_boundaries(self):
        for offset in [1,2,31,32,33,255,256,257,2047,2048,2049,4095,4096,8191,8192,32767]:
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
        stream=Stream()
        stream.command(b'ABC',4,3)
        stream.command(b'',19,2)
        stream.command(b'xyz')
        packed=bytes(stream.packed)
        first=bytearray(b'ABC')
        for _ in range(4):first.append(first[-3])
        for _ in range(19):first.append(first[-2])
        first.extend(b'xyz')
        self.decode(packed,bytes(first))

    def test_truncated_literal_control_distance_and_length_trap(self):
        stream=Stream()
        stream.command(bytes(range(33)),7,33)
        stream.command(bytes(range(226)),2050,257)
        stream.command(b'',400,2049)
        size=33+7+226+2050+400
        for length in [*range(42),*range(len(stream.packed)-12,len(stream.packed))]:
            with self.subTest(length=length):
                self.decode(stream.packed[:length],output_size=size,reject=True)

    def test_zero_backward_before_start_and_oversized_runs_trap(self):
        for distance in [1,2,32,33,256,257,2048,2049,65535,65536]:
            with self.subTest(distance=distance):
                self.decode(command(b'' if distance==1 else b'A',4,distance),
                            output_size=5,reject=True)
        for prefix,length in [(b'A',5),(b'AB',4),(b'CD',300)]:
            self.decode(command(prefix,length,1),output_size=5,reject=True)

    def test_word_length_overflow_trap(self):
        for n in [65536,65537,131073]:
            self.decode(command(b'A',n,1),output_size=10,reject=True)

    def test_seeded_command_sequences(self):
        rng=random.Random(0x16C02)
        for case in range(50):
            expected=bytearray();stream=Stream()
            for _ in range(rng.randrange(2,15)):
                literals=bytes(rng.randrange(256) for _ in range(rng.randrange(0,30)))
                if not expected and not literals:literals=b'\0'
                expected.extend(literals)
                length=rng.randrange(2,550)
                offset=rng.randrange(1,len(expected)+1)
                stream.command(literals,length,offset)
                for _ in range(length):expected.append(expected[-offset])
            if case&1:
                tail=b'final';stream.command(tail);expected.extend(tail)
            with self.subTest(case=case):self.decode(bytes(stream.packed),bytes(expected))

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

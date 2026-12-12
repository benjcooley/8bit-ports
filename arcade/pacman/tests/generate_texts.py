#!/usr/bin/env python3
"""Extract message bytes actually sampled by the original draw/erase routine.

The complete source banks are independently hash-verified before extraction.
No font or translated output is used to invent message or palette bytes.
"""
import argparse
import json
from pathlib import Path
from verified_reference import verified_program_bytes


def extract():
    source = verified_program_bytes()
    offsets, data, records = [], bytearray(), []
    for index in range(55):
        pointer = int.from_bytes(source[0x36A5 + index * 2:0x36A7 + index * 2], 'little')
        if index in (0x18, 0x19, 0x1A):
            assert pointer == index - 0x17
            offsets.append(65535)
            continue
        assert 0x3713 <= pointer < 0x4000
        terminator = source.index(0x2F, pointer + 2)
        length = terminator - pointer - 2
        assert 1 <= length <= 255
        normal = terminator + 1
        normal_end = normal + (1 if source[normal] & 128 else length)
        erase = source.index(0x2F, normal) + 1
        # CPIR starts with BC=(length+1)<<8. At these scan lengths B becomes
        # exactly length, including the original borrow from its zero C byte.
        assert 1 <= erase - normal <= 256
        erase_end = erase + (1 if source[erase] & 128 else length)
        end = max(normal_end, erase_end)
        assert end <= len(source)
        offsets.append(len(data))
        data.extend(source[pointer:end])
        records.append(dict(index=index, address=pointer, end=end,
                            glyphs=length, normal_palette=normal,
                            erase_palette=erase,
                            bytes=source[pointer:end].hex()))
    text = ('/* All52 original text records in the55-entry $36A5 table.\n'
            ' * Complete program-bank CRC32/SHA1 checks establish their bytes.\n'
            ' * Entries$18..$1A contain nontext pointers$0001/$0002/$0003.\n'
            ' * Raw palette extents include original cross-record reads. */\n'
            '#define ARCADE_MESSAGE_COUNT 55u\n'
            'static const uint16_t arcade_message_offsets[55] = {\n    ' +
            ','.join(str(value) + 'u' for value in offsets) + '\n};\n'
            'static const uint8_t arcade_message_data[' + str(len(data)) + '] = {\n')
    for start in range(0, len(data), 16):
        text += '    ' + ','.join(f'0x{value:02x}u' for value in data[start:start + 16]) + ',\n'
    text += '};\n'
    return text, records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    text, records = extract()
    args.output.write_text(text)
    args.output.with_suffix('.json').write_text(json.dumps(records, indent=2) + '\n')
    print('Extracted', len(records), 'original draw/erase records into', args.output)


if __name__ == '__main__':
    main()

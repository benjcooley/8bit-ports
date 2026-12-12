"""Validate the Z80 size report with synthetic images and the checked-in map."""
import io
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from z80_sizes import HERE, compare, linked, ranges, replay_costs


class SizeReportTests(unittest.TestCase):
    def test_map_is_disjoint_and_uses_listing_boundaries(self):
        path = HERE.parent / 'pacman_arcade.asm'
        listing = path.read_text() if path.is_file() else None
        with (HERE / 'z80_ranges.tsv').open() as f:
            groups = list(ranges(listing, f))
        self.assertEqual(sum(n for _, _, n, _ in groups), 11329)
        self.assertEqual(sum(len(names) for names, *_ in groups), 158)

    def test_map_without_local_listing_checks_bounds_and_overlap(self):
        data = 'rom_inclusive\tfunctions\tscope\n0000-0001\ta\tx\n'
        self.assertEqual(list(ranges(None, io.StringIO(data)))[0][2], 2)
        for bad in ('0001-0002', '3FFF-4000', '0002-0000'):
            with self.assertRaises(ValueError):
                list(ranges(None, io.StringIO(data + bad + '\tb\ty\n')))

    def test_rejects_overlap_split_instruction_and_reused_function(self):
        listing = '; $0000  00\n; $0001  01 00 01\n; $0004  c9'
        for bad in ('0000-0003\tb', '0002-0003\tb', '0001-0003\ta'):
            data = 'rom_inclusive\tfunctions\tscope\n0000-0000\ta\tx\n' + bad + '\ty\n'
            with self.assertRaises(ValueError):
                list(ranges(listing, io.StringIO(data)))

    def test_replay_matches_active_clocks_without_counting_test_wrapper(self):
        with TemporaryDirectory() as work:
            path = Path(work)
            (path / 'cycles.csv').write_text(
                'action,mode_before,state_before,t_states\n1,3,3,101\n1,3,2,205\n1,3,3,99\n')
            costs = path / 'hot-functions.csv'
            costs.write_text('function,code_bytes,self_cycles,target\n'
                             'arcade_run,4,120,z80\nplayable_action,3,20,z80\n'
                             '__eb_z80_outline_1,17,25,z80\n__eb_z80_outline_3,12,35,z80\n')
            groups = [dict(members=[dict(name=name)]) for name in
                      ('arcade_run', '__eb_z80_outlined_total', 'arcade_absent')]
            self.assertEqual(replay_costs(path, groups), dict(frames=2, total=200, unmatched=20))
            self.assertEqual([r['clocks'] for r in groups], [120, 60, None])
            for source, replacement in [('120', '119'), ('z80', '6502'), ('playable_action', 'arcade_run')]:
                original = costs.read_text()
                costs.write_text(original.replace(source, replacement))
                with self.assertRaises(ValueError):
                    replay_costs(path, groups)
                costs.write_text(original)

    def test_x16_build_is_never_a_z80_comparison_input(self):
        with TemporaryDirectory() as work:
            image = Path(work) / 'arcade.bin'
            image.write_bytes(bytes(24))
            image.with_suffix('.json').write_text(json.dumps(
                dict(rom_origin=0x1000, code_bytes=22, rom_bytes=24, target='nmos6502')))
            with self.assertRaisesRegex(ValueError, 'Wrong target'):
                linked(image)

    def test_table_belongs_to_owner_and_helpers_count_once(self):
        with TemporaryDirectory() as work:
            image = Path(work) / 'arcade.bin'
            image.write_bytes(bytes(24))
            image.with_suffix('.json').write_text(json.dumps(
                dict(rom_origin=0x1000, code_bytes=22, rom_bytes=24, target='z80')))
            labels = [('__cc8b_code_start', 0), ('__eb_fn_arcade_first', 0),
                      ('__eb_label_arcade_first_b2', 1), ('__eb_fn_arcade_last', 5),
                      ('__eb_z80_w2u', 8), ('__eb_z80_w2u_skip', 10),
                      ('__eb_z80_switch_table_arcade_first_0', 12),
                      ('__eb_z80_outline_0', 16), ('__eb_z80_outline_1', 19),
                      ('__cc8b_code_end', 22)]
            image.with_suffix('.lbl').write_text(''.join(
                f'al {0x1000+addr:06X} .{name}\n' for name, addr in reversed(labels)))
            functions, metadata = linked(image)
            self.assertEqual(functions['arcade_first'].size, 9)
            self.assertEqual(functions['arcade_last'].size, 3)
            self.assertEqual(functions['__eb_z80_outlined_total'].size, 6)
            rows = compare({'balanced': (functions, metadata)},
                           [(['arcade_first', 'arcade_last'], '0000-0007', 8, 'pair')])
            self.assertEqual([r['balanced'] for r in rows], [12, 10])
            self.assertIsNone(rows[1]['original'])
            image.write_bytes(bytes(23))
            with self.assertRaises(ValueError):
                linked(image)


if __name__ == '__main__':
    unittest.main()

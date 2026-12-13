#!/usr/bin/env python3
"""Compare linked core functions with disjoint, reviewed spans in the Z80 listing."""
import argparse
import csv
from dataclasses import dataclass
from typing import Optional
import json
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
ORIGINAL = 0x4000
VIDEO_ACCESSORS = {f'arcade_platform_{plane}_{op}'
                   for plane in ('video', 'color') for op in ('read', 'write')}


@dataclass
class Function:
    address: Optional[int]
    body: int
    table: int = 0

    @property
    def size(self):
        return self.body + self.table


def linked(image):
    """Use actual symbol deltas. Labels inside a function are not boundaries."""
    manifest = json.loads(image.with_suffix('.json').read_text())
    if manifest['target'] != 'z80' or image.stat().st_size != manifest['rom_bytes']:
        raise ValueError(f'Wrong target or image size for {image}')
    labels = {}
    for line in image.with_suffix('.lbl').read_text().splitlines():
        kind, address, name = line.split()
        if kind == 'al':
            labels[name.removeprefix('.')] = int(address, 16)
    start, end = labels['__cc8b_code_start'], labels['__cc8b_code_end']
    if start != manifest['rom_origin'] or end - start != manifest['code_bytes']:
        raise ValueError(f'Linker bounds disagree with {image}')
    entries = sorted((addr, name) for name, addr in labels.items() if
                     name.startswith(('__eb_fn_', '__eb_z80_switch_table_', '__eb_z80_outline_'))
                     or name == '__eb_z80_rotate_left32_at'
                     or re.fullmatch('__eb_z80_[mdw][124][su]|__eb_contract_fail', name))
    functions, tables = {}, []
    for (addr, name), (after, _) in zip(entries, entries[1:] + [(end, '')]):
        if not start <= addr < after <= end:
            raise ValueError(f'Unexpected CODE boundary for {name} in {image}')
        if name.startswith('__eb_z80_switch_table_'):
            owner, _ = name.removeprefix('__eb_z80_switch_table_').rsplit('_', 1)
            tables.append((owner, after - addr))
        else:
            functions[name.removeprefix('__eb_fn_')] = Function(addr, after - addr)
    for name, size in tables:
        functions[name].table += size
    if sum(f.size for f in functions.values()) != manifest['code_bytes']:
        raise ValueError(f'Unaccounted CODE bytes for {image}')
    # Serial numbers are local to a build. Comparing helper 7 in two
    # different builds would compare unrelated instruction sequences.
    helpers = [name for name in functions if name.startswith('__eb_z80_outline_')]
    if helpers:
        functions['__eb_z80_outlined_total'] = Function(
            None, sum(functions.pop(name).body for name in helpers))
    return functions, manifest


def ranges(listing, mapping):
    # Endpoints may fall on inline RST arguments, state tables or shared tails.
    # Counting until the next public label would misattribute these bytes.
    boundaries = {int(s, 16) for s in re.findall(r'; \$([0-9a-fA-F]{4})\b', listing or "")}
    boundaries.add(ORIGINAL)
    occupied, seen = set(), set()
    for row in csv.DictReader(mapping, delimiter='\t'):
        names = ['arcade_' + name for name in row['functions'].split(',')]
        if len(set(names)) != len(names) or seen.intersection(names):
            raise ValueError(f'Duplicate function in {names}')
        seen.update(names)
        count = 0
        for span in row['rom_inclusive'].split(','):
            start, last = [int(s, 16) for s in span.split('-')]
            if not 0 <= start <= last < ORIGINAL:
                raise ValueError(f'Invalid source span {span}')
            if listing is not None and (start not in boundaries or last + 1 not in boundaries):
                raise ValueError(f'Invalid source span {span}')
            addresses = range(start, last + 1)
            if not occupied.isdisjoint(addresses):
                raise ValueError(f'Overlapping source span {span}')
            occupied.update(addresses)
            count += len(addresses)
        yield names, row['rom_inclusive'], count, row['scope']


def compare(images, groups):
    current = images['balanced'][0]
    all_names = set().union(*(functions for functions, _ in images.values()))
    result = []

    def add(names, spans, rom, scope):
        members = []
        for name in names:
            item = current.get(name)
            member = dict(name=name, address=f'${item.address:04X}' if item and item.address is not None else '',
                          body=item.body if item else 0, table=item.table if item else 0)
            for key, (functions, _) in images.items():
                member[key] = functions[name].size if name in functions else 0
            members.append(member)
        totals = {k: sum(m[k] for m in members) for k in images}
        result.append(dict(ranges=spans, original=rom, scope=scope, members=members, **totals))

    for names, spans, rom, scope in groups:
        if not all_names.intersection(names):
            raise ValueError(f'No linked function matches {names}. Check the release roots and map.')
        add(names, spans, rom, scope)
        all_names.difference_update(names)
    shared = sorted(n for n in all_names if n.startswith('__eb_'))
    for name in sorted(all_names.difference(shared)):
        if name in VIDEO_ACCESSORS:
            scope = 'Portable tile and color RAM access. No X16 driver is linked.'
        elif name == 'arcade_start_one_player':
            scope = 'Optional direct start that bypasses the coin and start sequence.'
        else:
            scope = 'No separate original routine attributed'
        add([name], '', None, scope)
    if shared:
        add(shared, '', None, 'Shared compiler helpers, counted once')
    for key, (_, manifest) in images.items():
        if sum(r[key] for r in result) != manifest['code_bytes']:
            raise ValueError(f'{key} CODE totals do not reconcile')
    return result


def replay_costs(folder, rows):
    """Join on function names. The replay harness has its own linked addresses."""
    frames = clocks = 0
    with (folder / 'cycles.csv').open() as file:
        for row in csv.DictReader(file):
            if (row['action'], row['mode_before'], row['state_before']) == ('1', '3', '3'):
                frames += 1
                clocks += int(row['t_states'])
    costs = {}
    with (folder / 'hot-functions.csv').open() as file:
        for row in csv.DictReader(file):
            name, cycles = row['function'], int(row['self_cycles'])
            if row['target'] != 'z80' or cycles < 0 or name in costs:
                raise ValueError(f'Invalid Z80 cost row for {name}')
            costs[name] = cycles
    if not frames or not clocks or sum(costs.values()) != clocks:
        raise ValueError('Replay needs matching Z80 active-play and function clock counts')
    # Helper numbers have no meaning across links. Aggregate them once, and
    # keep fixture-only symbols (such as playable_action) out of game rows.
    helpers = [name for name in costs if name.startswith('__eb_z80_outline_')]
    if helpers:
        costs['__eb_z80_outlined_total'] = sum(costs.pop(name) for name in helpers)
    covered = 0
    for row in rows:
        times = []
        for member in row['members']:
            member['clocks'] = costs.get(member['name'])
            if member['clocks'] is not None:
                times.append(member['clocks'])
        row['clocks'] = sum(times) if times else None
        covered += sum(times)
    return dict(frames=frames, total=clocks, unmatched=clocks-covered)


def save(folder, images, rows, replay=None):
    # This subtotal is a breakdown of linked bytes. Calls still belong to
    # their callers. Removing these bodies would require a different link.
    accessors = {k: sum(f.size for name, f in functions.items() if name in VIDEO_ACCESSORS)
                 for k, (functions, _) in images.items()}
    data = {'images': {k: m for k, (_, m) in images.items()}, 'rows': rows,
            'rom': ORIGINAL, 'accessors': accessors, 'replay': replay}
    clock_headers = ['self_t_states', 'active_frames'] if replay else []

    def clock_cells(row):
        return [row['clocks'], replay['frames']] if replay else []

    template = (HERE / 'z80_sizes.html').read_text()
    output = folder / 'z80-sizes.html'
    output.write_text(template.replace('/*REPORT*/', json.dumps(data).replace('<', r'\u003c')))
    with (folder / 'z80-sizes.csv').open('w', newline='') as file:
        writer = csv.writer(file)
        writer.writerow(['functions', 'rom_inclusive', 'rom_bytes', *images,
                         'balanced_minus_rom', 'size_minus_rom', 'scope', *clock_headers])
        for row in rows:
            rom = row['original']
            writer.writerow([','.join(m['name'] for m in row['members']), row['ranges'], rom,
                             *(row[k] for k in images),
                             row['balanced'] - rom if rom and row['balanced'] else None,
                             row['size'] - rom if rom and row['size'] else None,
                             row['scope'], *clock_cells(row)])
    with (folder / 'z80-functions.csv').open('w', newline='') as file:
        writer = csv.writer(file)
        writer.writerow(['name', 'balanced_start', 'body', 'table', *images, 'rom_group', *clock_headers])
        for row in rows:
            for m in row['members']:
                writer.writerow([m['name'], m['address'], m['body'], m['table'],
                                 *(m[k] for k in images), row['ranges'], *clock_cells(m)])
    mapped = [r for r in rows if r['original'] and r['balanced']]
    count = sum(bool(m['address']) for r in mapped for m in r['members'])
    for label, size in accessors.items():
        total = images[label][1]['code_bytes']
        print(f"{label}: {total:,} CODE, including {size} portable video access bytes. "
              f"{total-size:,} excluding those bodies. No X16 driver.")
    print(f"{count} mapped functions, "
          f"{sum(r['original'] for r in mapped):,} unique source bytes")
    for r in sorted(mapped, key=lambda r: r['original'] - r['balanced'])[:12]:
        print(f"{r['original']:5} -> {r['balanced']:5} ({r['balanced']-r['original']:+5})  "
              + ', '.join(m['name'] for m in r['members']))
    print(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path, help='directory containing arcade.bin and arcade-size.bin')
    parser.add_argument('--balanced', default='arcade.bin', help='profiled image name inside build')
    parser.add_argument('--before', type=Path, help='previous balanced .bin with .lbl and .json')
    parser.add_argument('--replay', type=Path, help='Z80 active-play directory with cycles.csv and hot-functions.csv')
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    images = dict(balanced=linked(args.build / args.balanced), size=linked(args.build / 'arcade-size.bin'))
    if args.before:
        images['before'] = linked(args.before)
    # Generated disassemblies stay local. The committed ranges are enough
    # to reproduce a report in a fresh checkout. Check boundaries as well
    # whenever the annotated listing is present.
    path = HERE.parent / 'pacman_arcade.asm'
    listing = path.read_text() if path.is_file() else None
    if listing is None:
        print('Using the reviewed ranges without a local listing for boundary checks.')
    with (HERE / 'z80_ranges.tsv').open() as mapping:
        rows = compare(images, ranges(listing, mapping))
    folder = args.output or args.build
    folder.mkdir(parents=True, exist_ok=True)
    replay = replay_costs(args.replay, rows) if args.replay else None
    save(folder, images, rows, replay)


if __name__ == '__main__':
    main()

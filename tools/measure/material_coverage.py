"""Match recorded material signatures against an actual generated program bank.

The report shows the generic vertex field widths that would be worth trying
at build time. Only the complete key, including slot and mask, counts as a
hit. Never copy recorded shader text or buffers into the project.
"""
import argparse
import csv
from pathlib import Path
import re


def candidate(key):
    """A recipe for the build tool, never evidence of a signature hit."""
    mode, *fields = key.split('|')
    if mode not in ('history', 'live') or fields[-1:] != ['']:
        return None
    fields.pop()
    if not fields or len(fields) > 128:
        return None
    used = [0] * 32
    color, widths = '', {}
    for i, field in enumerate(fields):
        match = re.fullmatch(r'(TEXCOORD([0-9]{1,3})|COLOR0|SV_Position):float([1-4]):([0-9]{1,2}):([0-9]{1,2})', field)
        if not match:
            return None
        name, number, width, slot, mask = match.groups()
        slot, mask = int(slot), int(mask)
        bits = (1 << int(width)) - 1
        if (mask > 15 or slot >= len(used) or mask & used[slot] or
                mask not in (bits, bits << 1, bits << 2, bits << 3)):
            return None
        used[slot] |= mask
        if i == len(fields) - 1:
            if name != 'SV_Position' or width != '4':
                return None
        elif name == 'COLOR0' and not i and not slot and mask == bits:
            color = 'c' + width
        elif number is not None and int(number) not in widths:
            widths[int(number)] = width
        else:
            return None
    if not (color or widths) or set(widths) != set(range(len(widths))):
        return None
    return mode[0] + color + ''.join(widths[i] for i in range(len(widths)))


def proposals(keys, bank):
    """Collect new shape declarations, omitting already-tried packing variants."""
    def shapes(seq):
        return {shape[1:] for key in seq if (shape := candidate(key))}
    return sorted(shapes(keys) - shapes(bank))


def write_proposals(path, shapes):
    # Exclusive creation keeps a second run from replacing a reviewed proposal.
    if any(not re.fullmatch(r'(?:c[1-4])?[1-4]*', s) or not s for s in shapes):
        raise ValueError('Invalid recipe')
    with path.open('x', encoding='ascii', newline='\n') as f:
        for start in range(0, len(shapes), 8):
            f.write('    ' + ', '.join(f'"{s}"' for s in shapes[start:start + 8]) + ',\n')


def read_bank(path):
    with path.open(encoding='utf-8') as f:
        entries = [line.split('"')[1] for line in f if line.startswith('{"')]
    if not entries or sorted(set(entries)) != entries:
        raise ValueError('Need the sorted, generated MaterialPrograms.h')
    return set(entries)


def report(path, bank):
    seen = set()
    with path.open(encoding='utf-8-sig', newline='') as f:
        for row in csv.DictReader(f):
            if int(row['lost']) or not row['layout']:
                raise ValueError('Cannot establish coverage for an incomplete layout log')
            seen.add(row['layout'])
    if not seen:
        raise ValueError('No complete layouts')
    misses = seen - bank
    print(f'{len(seen)-len(misses)}/{len(seen)} unique interface keys in bank')
    shapes = [candidate(key) for key in misses]
    if misses:
        print(sum(s is None for s in shapes), 'not representable as simple vertex inputs')
        print('Candidate widths for both modes:', ' '.join(sorted({k[1:] for k in shapes if k})))
    return misses


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('bank', type=Path)
    parser.add_argument('layouts', type=Path, nargs='+')
    parser.add_argument('--propose', type=Path, help='Write new synthetic declarations to a new text file')
    opts = parser.parse_args()
    keys = read_bank(opts.bank)
    uncovered = set()
    for path in opts.layouts:
        uncovered.update(report(path, keys))
    if opts.propose:
        shapes = proposals(uncovered, keys)
        write_proposals(opts.propose, shapes)
        print(f'{len(shapes)} new declarations proposed. Rebuild and check exact coverage before use.')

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
    mode, *fields = key.split('|')
    if mode not in ('history', 'live') or fields[-1:] != ['']:
        return None
    fields.pop()
    if not fields or not re.fullmatch(r'SV_Position:float4:\d+:15', fields.pop()):
        return None
    color = ''
    if fields:
        tint = re.fullmatch(r'COLOR0:float([1-4]):0:(\d+)', fields[0])
        if tint and int(tint[2]) == (1 << int(tint[1])) - 1:
            color = 'c' + tint[1]
            fields.pop(0)
    widths = {}
    for field in fields:
        match = re.fullmatch(r'TEXCOORD(\d+):float([1-4]):\d+:\d+', field)
        if not match or int(match[1]) in widths:
            return None
        widths[int(match[1])] = match[2]
    if set(widths) != set(range(len(widths))):
        return None
    return mode[0] + color + ''.join(widths[i] for i in range(len(widths)))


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
    opts = parser.parse_args()
    keys = read_bank(opts.bank)
    for path in opts.layouts:
        report(path, keys)

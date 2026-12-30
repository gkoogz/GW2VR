"""One 50 GB decimal allowance for the entire reference, including derived copies.

Ordinary intake and publisher use the same reservation check. This does not replace
BenchLab or protect against a separate user writing files outside the named roots.
"""
from __future__ import annotations
from contextlib import contextmanager
from pathlib import Path
from dataclasses import dataclass
import argparse
import json
import os
import shutil
import stat
import subprocess
import sys

SOURCE = Path(__file__).resolve().parents[1]
LOCAL = SOURCE / '.local'
BINDING = LOCAL / 'roots.json'
CEILING = 50_000_000_000
DATA_CAP = 100_000_000_000
FLOOR = 100 * (1 << 30)


def check_size(used, growth):
    if (type(used) is not int or type(growth) is not int or used < 0 or growth < 0
            or used + growth > CEILING):
        raise ValueError(f'Reference cap {CEILING:,} bytes. Used {used!r}, requested {growth!r}. No write allowed.')
    return CEILING-used-growth


def plain(st):
    return not (stat.S_ISLNK(st.st_mode) or getattr(st, 'st_file_attributes', 0) &
                getattr(stat, 'FILE_ATTRIBUTE_REPARSE_POINT', 0x400))


def regular(dirpath):
    p = Path(os.path.abspath(dirpath))
    if not p.is_dir() or p.resolve(strict=True) != p or not plain(p.lstat()):
        raise ValueError(f'Expected an existing ordinary directory: {p}')
    return p


def account(path):
    """Count apparent bytes. Hard links charged per directory entry, sparse files at full length."""
    stack, n, size = [regular(path)], 0, 0
    while stack:
        with os.scandir(stack.pop()) as batch:
            for f in batch:
                st = f.stat(follow_symlinks=False)
                if not plain(st):
                    raise ValueError(f'Redirected item in counted storage: {f.path}')
                if stat.S_ISDIR(st.st_mode):
                    stack.append(f.path)
                elif stat.S_ISREG(st.st_mode):
                    size += st.st_size
                    n += 1
                else:
                    raise ValueError(f'Unsupported item in counted storage: {f.path}')
    return dict(files=n, bytes=size)


def history():
    """Conservative. Charge the unpacked size once per distinct Git blob under reference/."""
    def git(*args, data=None):
        return subprocess.run(['git', '-C', str(SOURCE.parent), *args],
                              input=data, stdout=subprocess.PIPE, check=True).stdout
    ids = git('rev-list', '--objects', '--no-object-names', '--all', 'HEAD', '--', 'reference')
    info = git('cat-file', '--batch-check=%(objecttype) %(objectsize)', data=ids)
    n = total = 0
    for row in info.splitlines():
        kind, size = row.split()
        if kind == b'blob':
            n += 1
            total += int(size)
        elif kind not in {b'commit',b'tag',b'tree'}:
            raise ValueError('Missing historical object. Retry in a complete local checkout.')
    return dict(files=n, bytes=total)


def roots(payload=None):
    if payload is None:
        if not BINDING.exists():
            raise ValueError('Bind local output and scratch first. See reference/README.md.')
        if not plain(BINDING.lstat()):
            raise ValueError('Redirected root manifest')
        payload = json.loads(BINDING.read_text('utf-8'))
    if set(payload) != {'output','scratch','retained'} or not isinstance(payload['retained'], list):
        raise ValueError('Reference root manifest schema')
    data = {'source': SOURCE, 'output':regular(payload['output']), 'scratch':regular(payload['scratch'])}
    for i,p in enumerate(payload['retained']):
        data[f'retained{i+1}'] = regular(p)
    for name, path in data.items():
        for other,q in data.items():
            if name != other and path.is_relative_to(q):
                raise ValueError(f'Overlapping document roots {name} and {other}')
        if name!='source' and path.is_relative_to(SOURCE.parent):
            raise ValueError('Keep exports and evidence outside the code checkout')
        if os.name == 'nt' and path.drive.casefold() == 'd:' and not path.is_relative_to(Path('D:/GW2VR')):
            raise ValueError('All D: storage belongs below the shared GW2VR root')
    return data


def snapshot(mapping=None):
    if mapping is None:
        mapping = roots()
    entries = {k:account(p) for k,p in mapping.items()}
    entries['gitBlobs'] = history()
    used = sum(d['bytes'] for d in entries.values())
    return dict(policy='ref-size-1', cap=CEILING, used=used, left=check_size(used,0), entries=entries)


def disk_guard(mapping, reservations):
    # A reservation is peak additional occupancy including partial files and coexisting versions.
    requested = {}
    for k,n in reservations.items():
        check_size(0,n)
        root = mapping[k]
        dev = os.stat(root).st_dev
        group = requested.setdefault(dev, [root,0])
        group[1] += n
    for path,n in requested.values():
        free = shutil.disk_usage(path).free
        if free<n:
            raise ValueError('Insufficient free bytes for this publication')
        if os.name == 'nt' and path.drive.casefold() == 'd:':
            if account('D:/GW2VR')['bytes'] + n >= DATA_CAP or free-n < FLOOR:
                raise ValueError('Smaller shared working-data limit applies on D:')
        elif os.name == 'nt' and path.drive.casefold() == 'c:' and free-n<4*(1<<30):
            raise ValueError('Insufficient headroom for a report on the system volume')


def preflight(mapping, reservations):
    result = snapshot(mapping)
    result['afterReserve'] = check_size(result['used'], sum(reservations.values()))
    disk_guard(mapping, reservations)
    return result


@contextmanager
def exclusive():
    LOCAL.mkdir(exist_ok=True)
    regular(LOCAL)
    lock = LOCAL/'publish.lock'
    if lock.exists() and (not plain(lock.lstat()) or lock.stat().st_nlink!=1):
        raise ValueError('Expected a plain reference lock')
    with lock.open('a+b') as fp:
        try:
            if os.name=='nt':
                import msvcrt
                msvcrt.locking(fp.fileno(),msvcrt.LK_NBLCK,1)
            else:
                import fcntl
                fcntl.flock(fp.fileno(),fcntl.LOCK_EX|fcntl.LOCK_NB)
        except OSError as exc:
            raise ValueError('Another reference writer holds the budget') from exc
        yield


@dataclass
class Allocation:
    paths: dict
    remaining: dict
    before: dict

    def debit(self, slot, n):
        check_size(0,n)
        if n > self.remaining.get(slot,0):
            raise ValueError(f'Increase {slot} reservation after reviewing the byte forecast')
        self.remaining[slot] -= n

    def write(self, slot, relative, blob):
        """Atomic replacement. Peak includes the existing object until the rename succeeds."""
        blob = blob if isinstance(blob,bytes) else blob.encode('utf8')
        self.debit(slot,len(blob))
        rel = Path(relative)
        if rel.is_absolute() or rel.drive or not rel.parts or '..' in rel.parts or ':' in str(rel):
            raise ValueError('Use a path relative to the registered root')
        path = self.paths[slot] / rel
        if not path.resolve().is_relative_to(self.paths[slot]):
            raise ValueError('Publication path escapes the registered root')
        path.parent.mkdir(parents=True,exist_ok=True)
        regular(path.parent)
        if path.exists() and (not plain(path.lstat()) or path.stat().st_nlink!=1 or not path.is_file()):
            raise ValueError(f'Unexpected output type for {path.name}')
        tmp = path.with_name(path.name+f'.{os.getpid()}.tmp')
        with tmp.open('xb') as fp:
            fp.write(blob)
            fp.flush()
            os.fsync(fp.fileno())
        os.replace(tmp,path)
        return path


@contextmanager
def reserve(**planned):
    with exclusive():
        mapping = roots()
        before = preflight(mapping,planned)
        allocation = Allocation(mapping,dict(planned),before)
        try:
            yield allocation
        finally:
            after = snapshot(mapping)
            for slot,budget in planned.items():
                if after['entries'][slot]['bytes'] > before['entries'][slot]['bytes'] + budget:
                    raise ValueError(f'Unexpected growth in {slot}. Review other writers before resuming.')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    cmd = parser.add_subparsers(dest='mode',required=True)
    bind = cmd.add_parser('bind',help='Register existing local report and scratch directories once')
    bind.add_argument('--output',required=True,type=Path)
    bind.add_argument('--scratch',required=True,type=Path)
    bind.add_argument('--retained',action='append',type=Path,default=[])
    add = cmd.add_parser('retain',help='Permanently include an additional evidence directory')
    add.add_argument('directory',type=Path)
    audit = cmd.add_parser('audit',help='Count bytes with optional peak additional space')
    for k in ('source','output','scratch'):
        audit.add_argument('--'+k,type=int,default=0)
    cmd.add_parser('source',help='Portable subset. Current reference/ plus historical file versions only.')
    args = parser.parse_args(argv)
    if args.mode=='source':
        result = snapshot({'source':SOURCE})
        result['scope']='source and git only'
    elif args.mode=='audit':
        result = preflight(roots(), {k:getattr(args,k) for k in ['source','output','scratch'] if getattr(args,k)})
    else:
        with exclusive():
            if args.mode=='bind':
                if BINDING.exists():
                    raise ValueError('Already registered. Use retain for additional evidence roots.')
                payload = {'output':str(regular(args.output)), 'scratch':str(regular(args.scratch)),
                           'retained':[str(regular(p)) for p in args.retained]}
            else:
                roots()
                payload = json.loads(BINDING.read_text('utf-8'))
                payload['retained'].append(str(regular(args.directory)))
            mapping = roots(payload)
            new = json.dumps(payload,indent=2).encode('utf-8')
            allocation = Allocation(mapping,{'source':len(new)},preflight(mapping,{'source':len(new)}))
            allocation.write('source','.local/roots.json',new)
            result = snapshot()
    print(json.dumps(result,sort_keys=True))


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, KeyError, subprocess.SubprocessError) as e:
        sys.exit(f'Stopped. {e}')

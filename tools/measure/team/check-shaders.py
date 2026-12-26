"""Validate every baked shader, including table completeness, without loading a driver."""
import argparse
from pathlib import Path
import re
import struct
import sys


def expected():
    # A truncated header might still contain several perfectly intact blobs.
    src=(Path(__file__).resolve().parents[2]/'BakeStereo.cpp').read_text(encoding='utf-8')
    manifest=[]
    for part in src.split('pass("')[1:]:
        group=part.split('"',1)[0]
        for profile,names in re.findall(r'\{"([a-z]+_\d_\d)",\{([^}]+)\}\}',part):
            manifest.extend((group,entry,profile) for entry in re.findall(r'"(\w+)"',names))
    if not manifest:
        raise ValueError('No entries in the compiler manifest')
    return manifest


def programs(header):
    text=header.read_text(encoding='ascii')
    rows=[]
    for part in text.split('inline Microsoft::WRL::ComPtr<ID3DBlob> ')[1:]:
        group=part.partition('(')[0]
        for name,profile,values in re.findall(
                r'if\(!std::strcmp\(name,"(\w+)"\) && !std::strcmp\(profile,"(\w+)"\)\) \{\s*'
                r'static constexpr unsigned char bytes\[\]=\{([\d,\s]+)\};',part):
            label=(group,name,profile)
            blob=bytes(map(int,values.strip().rstrip(',').split(',')))
            if len(blob)<32 or blob[:4]!=b'DXBC' or struct.unpack_from('<I',blob,24)[0]!=len(blob):
                raise ValueError(f'{label} has an invalid DXBC length')
            count=struct.unpack_from('<I',blob,28)[0]
            if not count or 32+4*count>len(blob):
                raise ValueError(f'{label} has an invalid chunk count')
            for offset, in struct.iter_unpack('<I',blob[32:32+4*count]):
                if (offset<32+4*count or offset+8>len(blob) or
                    offset+8+struct.unpack_from('<I',blob,offset+4)[0]>len(blob)):
                    raise ValueError(f'{label} has a chunk outside the program')
            rows.append((label,blob))
    if [label for label,_ in rows]!=expected():
        raise ValueError(f'Expected the {len(expected())} programs from BakeStereo.cpp in order, found {len(rows)}')
    return rows


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('paths',type=Path,nargs='+',help='Build folder or FixedStereoShaders.h')
    parser.add_argument('--same',action='store_true',help='Require all given builds to use identical programs')
    args=parser.parse_args()
    prior=None
    for path in args.paths:
        header=path/'fixed/Release/FixedStereoShaders.h' if path.is_dir() else path
        try:
            rows=programs(header)
            if args.same and prior and prior!=rows:
                raise ValueError('Shader bytes differ between builds')
            prior=rows
            print(f'{header}: {len(rows)} complete programs, {sum(len(blob) for _,blob in rows)} bytes')
        except (ValueError,OSError) as e:
            sys.exit(f'{header}: {e}')
    if args.same and len(args.paths)>1:
        print('All programs are byte-identical across builds.')


if __name__=='__main__':
    main()

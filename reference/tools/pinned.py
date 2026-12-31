"""Read the reviewed day-zero Python scorers without importing the live bench.

Only fixed source blobs at B are eligible. Read no code, paths or version selectors
from an archive. Save and restore the interpreter's import table, including disabled
modules. Use from single-threaded analysis tools before opening any private input.
"""
from types import ModuleType, SimpleNamespace
import sys
from corpus import PINS, ROOT, sha, texts

B = "1f54beb65b37309e134f6fb4b8daa6fb43e720fc"
# Dependency order. Hash after normalizing CRLF to LF as in the original verifier.
SCORERS = {
    "MotionTiming": "45d399a56eb121ecac4967d5ea3a64834c49d91d3efc67d1f05d45634e1c1069",
    "IntakeTiming": "b9f9f40a8920d76adcb132475c4fdd15ab73b07066bdaf30549a4ec4b4f2e871",
    "SessionEvidence": "761b695848ee9fbb4674bfbb3eef931a0d323b099fcbf5211cd22a73cbdf6d70",
    "BenchPlan": "b049ca3858983bf04f42fa916a52204533faa0dc183a0ef8748dde3ff9d1790a",
    "BenchLab": "c5023361d3b336b0905def5000404c62f4de106d459dae73b757ed37d9bc3721",
    "BenchPlayerScore": "cf3fc2f963dec664ffd8574d116f781e32184168677f4a0bf42fcf5c8993475e",
}


def _scorers():
    if PINS['B']['revision'] != B:
        raise ValueError('Unexpected B revision')
    blobs = texts('B')
    checked = {}
    for name, expected in SCORERS.items():
        file = f'tools/{name}.py'
        src = blobs[file].replace(b'\r\n', b'\n')
        if sha(src) != expected:
            raise ValueError(f'B scorer digest mismatch for {file}')
        checked[name] = (str(ROOT/file), src)
    return checked


def original():
    checked = _scorers()
    loaded = SimpleNamespace()
    missing = object()
    prior = {n:sys.modules.get(n,missing) for n in checked}
    try:
        for name, (path, src) in checked.items():
            mod = sys.modules[name] = ModuleType(name)
            mod.__file__ = path
            exec(compile(src, 'B:tools/'+name+'.py', 'exec', dont_inherit=True), mod.__dict__)
            setattr(loaded, name, mod)
    finally:
        for name, previous in prior.items():
            if previous is missing:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = previous
    return loaded

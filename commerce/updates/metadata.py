"""Read one GW2VR setup VERSIONINFO from reviewed bytes. Never load the image."""
import struct


def _require(ok):
    if not ok:
        raise ValueError("Invalid or unexpected setup metadata")


def _version_resource(image):
    """Follow the x64 executable's resource directory, not a byte-string search."""
    _require(image[:2] == b"MZ")
    pe, = struct.unpack_from("<I", image, 60)
    magic, machine, sections, size, flags = struct.unpack_from("<4sHH12xHH", image, pe)
    _require(pe >= 64 and magic == b"PE\0\0" and machine == 0x8664 and 1 <= sections <= 96)
    _require(flags & 0x2002 == 2)  # executable image, no DLL flag
    optional = pe + 24
    _require(size >= 136 and struct.unpack_from("<H", image, optional)[0] == 0x20B)
    _require(struct.unpack_from("<H", image, optional + 68)[0] == 2)  # Windows GUI
    _require(3 <= struct.unpack_from("<I", image, optional + 108)[0] <= (size - 112) // 8)
    rva, length = struct.unpack_from("<II", image, optional + 128)
    table = optional + size
    _require(rva and length and table + 40 * sections <= len(image))
    resources = None
    for i in range(sections):
        virtual, address, raw, pos = struct.unpack_from("<4I", image, table + i * 40 + 8)
        if not (address < rva + length and rva < address + max(virtual, raw)):
            continue
        offset = rva - address
        _require(resources is None and 0 <= offset and offset + length <= min(raw, virtual))
        _require(table + 40 * sections <= pos and pos + raw <= len(image))
        resources = memoryview(image)[pos + offset:pos + offset + length]
    _require(resources is not None)

    # RT_VERSION, resource 1, exactly one language. A second version or
    # language would let different consumers see different release data.
    directory = 0
    for level, wanted in enumerate((16, 1, None)):
        names, count = struct.unpack_from("<HH", resources, directory + 12)
        _require(names == 0 and 1 <= count <= 256 and (level == 0 or count == 1))
        matches = []
        for i in range(count):
            name, entry = struct.unpack_from("<II", resources, directory + 16 + 8 * i)
            _require(name <= 65535)
            if wanted is None or name == wanted:
                matches.append(entry)
        _require(len(matches) == 1 and matches[0] >> 31 == int(level < 2))
        directory = matches[0] & 0x7FFFFFFF
    start, n, _, reserved = struct.unpack_from("<4I", resources, directory)
    start -= rva
    _require(not reserved and 0 < n <= 65535 and 0 <= start <= len(resources) - n)
    return bytes(resources[start:start + n])


def _blocks(data):
    """Yield sibling blocks. Both UTF-16 values and nested blocks are DWORD-aligned."""
    cursor = 0
    while cursor < len(data):
        size, count, kind = struct.unpack_from("<3H", data, cursor)
        end = cursor + size
        _require(size >= 8 and end <= len(data) and kind in (0, 1))
        key = cursor + 6
        stop = key
        while stop + 2 <= end and data[stop:stop + 2] != b"\0\0":
            stop += 2
        _require(key < stop and stop + 2 <= end)
        value = (stop + 2 + 3) & ~3
        after = value + count * (1 + kind)
        _require(after <= end)
        yield (data[key:stop].decode("utf-16-le"), kind,
               data[value:after], data[((after + 3) & ~3):end])
        cursor = (end + 3) & ~3


def _fields(data, expected):
    """Match the complete generated block, including missing or duplicate keys."""
    remaining = set(expected)
    for name, kind, value, children in _blocks(data):
        _require(name in remaining)
        remaining.remove(name)
        field = expected[name]
        if isinstance(field, dict):
            _require(not value)
            _fields(children, field)
        elif isinstance(field, str):
            _require(kind == 1 and not children and value == (field + "\0").encode("utf-16-le"))
        else:
            _require(kind == 0 and not children and value == field)
    _require(not remaining)


def check_setup(image, version):
    """Require the production metadata emitted by installer/Embed.cmake."""
    try:
        (name, kind, value, children), = _blocks(_version_resource(image))
        _require(name == "VS_VERSION_INFO" and kind == 0)
        fixed = struct.unpack("<13I", value)
        a, b, c, d = map(int, version.split("."))
        _require(fixed[:2] == (0xFEEF04BD, 0x10000))
        _require(fixed[2:6] == ((a << 16) | b, (c << 16) | d) * 2)
        _require(fixed[7:10] == (0, 0x40004, 1))  # no build flags, NT, application
        _fields(children, {
            "StringFileInfo": {"040904b0": {
                "ProductName": "GW2VR", "FileDescription": "GW2VR Setup",
                "CompanyName": "GW2VR", "OriginalFilename": "GW2VR-Setup.exe",
                "GW2VRSetupKind": "production", "FileVersion": version, "ProductVersion": version,
            }},
            "VarFileInfo": {"Translation": struct.pack("<HH", 0x409, 1200)},
        })
    except struct.error as exc:
        raise ValueError("Malformed setup resource") from exc

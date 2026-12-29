"""Windows RAW delta creation. Never apply a downloaded or untrusted patch here."""
import ctypes as c
import os

MAX_BYTES = 64 * 1024 * 1024
SDK_FILE_LIMIT = 32 * 1024 * 1024
RAW_ONLY = 1
NONE = 0


class _Input(c.Structure):
    _fields_ = [("start", c.c_char_p), ("size", c.c_size_t), ("editable", c.c_int32)]

    @classmethod
    def data(cls, data):
        if not isinstance(data, bytes) or not 0 < len(data) <= MAX_BYTES:
            raise ValueError("Invalid MSDelta input size or type")
        # The structure retains the Python bytes. Sizes are explicit even for
        # embedded NUL bytes and Editable is always FALSE.
        return cls(data, len(data), 0)


class _Output(c.Structure):
    _fields_ = [("start", c.c_void_p), ("size", c.c_size_t)]


class _FileTime(c.Structure):
    _fields_ = [("low", c.c_uint32), ("high", c.c_uint32)]


class _Header(c.Structure):
    _fields_ = [("file_types", c.c_int64), ("file_type", c.c_int64), ("flags", c.c_int64),
                ("target_size", c.c_size_t), ("time", _FileTime), ("hash_algorithm", c.c_uint32),
                ("hash_size", c.c_uint32), ("hash_value", c.c_ubyte * 32)]


class MSDelta:
    def __init__(self):
        if os.name != "nt":
            raise OSError("Windows MSDelta is required")
        # LOAD_LIBRARY_SEARCH_SYSTEM32 keeps the build directory out of DLL search.
        self.dll = c.WinDLL("msdelta.dll", winmode=0x800, use_last_error=True)
        self.dll.CreateDeltaB.argtypes = [
            c.c_int64, c.c_int64, c.c_int64, _Input, _Input, _Input, _Input, _Input,
            c.POINTER(_FileTime), c.c_uint32, c.POINTER(_Output)]
        self.dll.GetDeltaInfoB.argtypes = [_Input, c.POINTER(_Header)]
        self.dll.ApplyDeltaProvidedB.argtypes = [c.c_int64, _Input, _Input, c.c_void_p, c.c_size_t]
        self.dll.DeltaFree.argtypes = [c.c_void_p]
        for function in (self.dll.CreateDeltaB, self.dll.GetDeltaInfoB,
                         self.dll.ApplyDeltaProvidedB, self.dll.DeltaFree):
            function.restype = c.c_int32

    def create(self, source, target):
        """Return a candidate or None when the full installer is preferable."""
        before, after = _Input.data(source), _Input.data(target)
        empty = _Input()
        result = _Output()
        # A fixed FILETIME makes the same binary pair independent of build time.
        # Integrity and authenticity are covered by the signed SHA-256 manifest.
        if not self.dll.CreateDeltaB(RAW_ONLY, NONE, NONE, before, after, empty, empty, empty,
                                     c.byref(_FileTime()), 0, c.byref(result)):
            error = c.get_last_error()
            # The SDK documents a 32 MiB default. Never turn on IGNORE_FILE_SIZE_LIMIT.
            if max(len(source), len(target)) > SDK_FILE_LIMIT and error in (87, 223):
                return None
            raise c.WinError(error)
        try:
            if not result.start or not 0 < result.size <= MAX_BYTES:
                raise ValueError("Invalid MSDelta output")
            if result.size >= len(target):
                return None
            return c.string_at(result.start, result.size)
        finally:
            if result.start and not self.dll.DeltaFree(result.start):
                raise c.WinError(c.get_last_error())

    def apply(self, source, patch, target_size):
        """Check the generated header before allocating exactly the known target size."""
        before, delta = _Input.data(source), _Input.data(patch)
        header = _Header()
        if not self.dll.GetDeltaInfoB(delta, c.byref(header)):
            raise c.WinError(c.get_last_error())
        if (header.file_types != RAW_ONLY or header.file_type != RAW_ONLY or header.flags != NONE
                or header.hash_algorithm or header.hash_size
                or not 0 < target_size <= MAX_BYTES or header.target_size != target_size):
            raise ValueError("Unexpected MSDelta type, flags or target length")
        target = bytearray(target_size)
        buffer = (c.c_ubyte * target_size).from_buffer(target)
        if not self.dll.ApplyDeltaProvidedB(NONE, before, delta, buffer, target_size):
            raise c.WinError(c.get_last_error())
        return target

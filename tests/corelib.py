"""The C core, built as a shared library and called through ctypes.

The package's own way in is the extension module. This one can make an allocation fail, and sees whether all
memory is given back.
"""
import ctypes as C
import os
import shutil
import subprocess
import sysconfig
import tempfile
from functools import cache
from pathlib import Path

from panasm import __version__

CORE_DIRPATH = Path(__file__).parents[1] / "core"
COMMAND_LINE_FILENAMES = {"paio.c", "pamain.c"}
C_FLAGS = ["-std=c89", "-pedantic", "-Wall", "-Wextra", "-Werror"]


class Span(C.Structure):
    _fields_ = [(name, C.c_int) for name in ("file", "line", "start", "end")]


class Diag(C.Structure):
    _fields_ = [("severity", C.c_int), ("span", Span), ("message", C.c_char_p), ("label", C.c_char_p),
                ("notes", C.c_char_p * 4), ("nnotes", C.c_int), ("help", C.c_char_p), ("related", Span),
                ("related_label", C.c_char_p)]


class Listing(C.Structure):
    _fields_ = [("span", Span), ("area", C.c_char_p), ("address", C.c_uint), ("has_address", C.c_int),
                ("op", C.c_char_p),
                ("symbol", C.c_void_p), ("symbol_length", C.c_int), ("data", C.c_void_p), ("length", C.c_uint)]


MEMORY = C.CFUNCTYPE(C.c_void_p, C.c_void_p, C.c_void_p, C.c_size_t)
INCLUDE = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_char_p, C.c_char_p, C.POINTER(C.c_void_p), C.POINTER(C.c_size_t),
                      C.POINTER(C.c_void_p))
DIAGNOSTIC = C.CFUNCTYPE(None, C.c_void_p, C.POINTER(Diag))
LISTING = C.CFUNCTYPE(None, C.c_void_p, C.POINTER(Listing))
WRITE = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_void_p, C.c_size_t)


class Host(C.Structure):
    _fields_ = [("context", C.c_void_p), ("memory", MEMORY), ("include", INCLUDE), ("diagnostic", DIAGNOSTIC),
                ("listing", LISTING)]


class Options(C.Structure):
    _fields_ = [("cpu", C.c_char_p), ("object", C.c_int), ("has_load", C.c_int), ("load", C.c_uint),
                ("errata", C.c_int), ("warnings_as_errors", C.c_int), ("max_errors", C.c_int),
                ("module", C.c_char_p), ("timestamp", C.c_char_p), ("info", C.c_char_p)]


def compiler() -> str | None:
    if os.environ.get("CC"):
        return os.environ["CC"]
    return next((path for name in ("cc", "gcc") if (path := shutil.which(name))), None)


@cache
def can_load_library() -> bool:
    """Whether there is a C compiler, and this Python can load what it makes.

    GitHub's Windows machines for ARM have a gcc for x86-64. Its programs run there, but its libraries cannot be
    loaded into a Python for ARM.
    """
    cc = compiler()
    if cc is None:
        return False
    if sysconfig.get_platform() != "win-arm64":
        return True
    target = subprocess.run([cc, "-dumpmachine"], capture_output=True, text=True, check=True).stdout
    return target.startswith(("aarch64", "arm64"))


@cache
def library():
    """The core as a library, or None if there is no C compiler."""
    cc = compiler()
    if cc is None:
        return None
    dirpath = Path(tempfile.mkdtemp(prefix="panasm-core-"))
    filepath = dirpath / "pacore.so"
    sources = [str(p) for p in sorted(CORE_DIRPATH.glob("*.c")) if p.name not in COMMAND_LINE_FILENAMES]
    position = [] if os.name == "nt" else ["-fPIC"]
    extra = os.environ.get("PANASM_CORE_CFLAGS", "-O1").split()
    subprocess.run([cc, *C_FLAGS, *position, *extra, "-shared", "-o", str(filepath), *sources], check=True)
    lib = C.CDLL(str(filepath))
    lib.pa_new.restype = C.c_void_p
    lib.pa_new.argtypes = [C.POINTER(Host), C.POINTER(Options)]
    lib.pa_file_name.restype = lib.pa_line_text.restype = C.c_char_p
    lib.pa_file_name.argtypes = [C.c_void_p, C.c_int]
    lib.pa_assemble.argtypes = [C.c_void_p, C.c_char_p, C.c_void_p, C.c_size_t]
    lib.pa_define.argtypes = [C.c_void_p, C.c_char_p, C.c_uint, C.c_int]
    lib.pa_output.argtypes = [C.c_void_p, WRITE, C.c_void_p]
    lib.pa_included_from.restype = Span
    lib.pa_included_from.argtypes = [C.c_void_p, C.c_int]
    lib.pa_origin.restype = C.c_uint
    lib.pa_entry.argtypes = [C.c_void_p, C.POINTER(C.c_uint)]
    lib.pa_peak_memory.restype = C.c_size_t
    for name in ("pa_free", "pa_origin", "pa_origin_given", "pa_error_count", "pa_warning_count", "pa_pass_count",
                 "pa_peak_memory"):
        getattr(lib, name).argtypes = [C.c_void_p]
    lib.realloc_ = C.CDLL(None).realloc if os.name != "nt" else C.cdll.msvcrt.realloc
    lib.realloc_.restype = C.c_void_p
    lib.realloc_.argtypes = [C.c_void_p, C.c_size_t]
    lib.free_ = C.CDLL(None).free if os.name != "nt" else C.cdll.msvcrt.free
    lib.free_.argtypes = [C.c_void_p]
    lib.free_.restype = None
    return lib


def text_of(data: bytes | None) -> str:
    return (data or b"").decode("latin-1")


class Run:
    """One assembly in C. `limit` makes allocation number `limit` fail."""

    def __init__(self, text: bytes, name: str = "<input>", *, cpu="32016", object_format=False, load_address=None,
                 errata=True, warnings_as_errors=False, max_errors=50, module="", timestamp="", defines=None,
                 include=None, limit=None):
        lib = library()
        self.diagnostics, self.listing, self.live, self.allocations = [], [], {}, 0
        keep = []  # what C holds pointers to
        failures = []

        def memory(_, block, size):
            if size == 0:
                if block:
                    del self.live[block]
                    lib.free_(block)
                return None
            self.allocations += 1
            if limit is not None and self.allocations >= limit:
                return None
            new = lib.realloc_(block, size)
            if block:
                del self.live[block]
            self.live[new] = size
            return new

        def fetch(_, from_, wanted, text_out, length_out, name_out):
            found, where, data = include(text_of(from_), text_of(wanted))
            name_buffer = C.create_string_buffer(where.encode("latin-1"))
            keep.append(name_buffer)
            name_out[0] = C.addressof(name_buffer)
            if found:
                data_buffer = C.create_string_buffer(data, len(data) or 1)
                keep.append(data_buffer)
                text_out[0], length_out[0] = C.addressof(data_buffer), len(data)
            return int(found)

        def place(span):
            if span.file < 0:
                return None
            return text_of(lib.pa_file_name(state, span.file)), span.line, span.start, span.end

        def diagnostic(_, pointer):
            d = pointer[0]
            try:
                self.diagnostics.append((
                    ("error", "warning", "note")[d.severity], text_of(d.message), place(d.span), text_of(d.label),
                    [text_of(d.notes[i]) for i in range(d.nnotes)], None if d.help is None else text_of(d.help),
                    [(place(d.related), text_of(d.related_label))] if d.related.file >= 0 else []))
            except Exception as exc:  # ctypes would only print it
                failures.append(exc)

        def listing(_, pointer):
            line = pointer[0]
            data = C.string_at(line.data, line.length) if line.data else bytes(line.length)
            self.listing.append((line.span.line, line.address if line.has_address else None, data))

        def write(_, data, length):
            self.image += C.string_at(data, length)
            return 1

        callbacks = MEMORY(memory), INCLUDE(fetch), DIAGNOSTIC(diagnostic), LISTING(listing), WRITE(write)
        host = Host(None, *callbacks[:4])
        options = Options(cpu.encode(), object_format, load_address is not None, load_address or 0, errata,
                          warnings_as_errors, max_errors, module.encode("latin-1"), timestamp.encode("latin-1"),
                          f"panasm {__version__}".encode())
        self.image, self.ok = b"", False
        state = lib.pa_new(C.byref(host), C.byref(options))
        if not state:
            return
        for symbol, value in (defines or {}).items():
            encoded = symbol.encode("latin-1")
            keep.append(encoded)
            if not lib.pa_define(state, encoded, value & 0xFFFFFFFF, value < 0):
                lib.pa_free(state)
                return
        buffer = C.create_string_buffer(text, len(text) or 1)
        self.ok = bool(lib.pa_assemble(state, name.encode("latin-1"), C.addressof(buffer), len(text)))
        self.origin, self.origin_given = lib.pa_origin(state), bool(lib.pa_origin_given(state))
        entry = C.c_uint()
        self.entry = entry.value if lib.pa_entry(state, C.byref(entry)) else None
        self.passes, self.peak = lib.pa_pass_count(state), lib.pa_peak_memory(state)
        if self.ok:
            self.ok = bool(lib.pa_output(state, callbacks[4], None))
        lib.pa_free(state)
        assert not failures, failures

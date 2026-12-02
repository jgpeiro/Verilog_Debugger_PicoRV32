"""
vdbg.lcd - renders an LCD mirror frame (display list + gdata from the 'lcd' command) with the C reference
renderer host/raster.c, which is bit-exact with the GPU (tb/tb_gpu). The shared library is built on first use.
SPDX-License-Identifier: MIT
"""
import ctypes
import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = [os.path.join(HERE, 'raster.c'), os.path.normpath(os.path.join(HERE, '..', '..', 'host', 'raster.c'))]
_lib = None


def _load():
    global _lib
    if _lib is not None:
        return _lib
    src = next(p for p in SRC if os.path.exists(p))
    out = os.path.join(os.path.expanduser('~'), '.cache', 'vdbg', 'libraster.so')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    if not os.path.exists(out) or os.path.getmtime(out) < os.path.getmtime(src):
        inc = os.path.dirname(src)
        subprocess.check_call(['cc', '-O2', '-shared', '-fPIC', '-I', inc, '-o', out, src])
    _lib = ctypes.CDLL(out)
    _lib.raster_frame.argtypes = [ctypes.POINTER(ctypes.c_uint32), ctypes.POINTER(ctypes.c_uint32), ctypes.c_uint16,
                                  ctypes.POINTER(ctypes.c_uint16)]
    return _lib


def render(dl, gd, bg=0):
    """Returns 480 x 272 RGB565 pixels (a list of 130560 ints)."""
    lib = _load()
    a = (ctypes.c_uint32 * 1024)(*dl[:1024])
    g = (ctypes.c_uint32 * 2048)(*(list(gd) + [0] * 2048)[:2048])
    fb = (ctypes.c_uint16 * (480 * 272))()
    lib.raster_frame(a, g, bg, fb)
    return list(fb)


def to_rgb888(fb):
    out = bytearray(480 * 272 * 3)
    for i, c in enumerate(fb):
        out[3 * i] = ((c >> 11) & 31) * 255 // 31
        out[3 * i + 1] = ((c >> 5) & 63) * 255 // 63
        out[3 * i + 2] = (c & 31) * 255 // 31
    return bytes(out)

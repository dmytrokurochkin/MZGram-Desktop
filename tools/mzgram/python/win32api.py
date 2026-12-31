"""The one pywin32 function cmake/validate_d3d_compiler.py needs.

build.ps1 puts this folder on PYTHONPATH, so a plain Python is enough
for a local build.
"""
import ctypes
from ctypes import wintypes

_version = ctypes.WinDLL('version', use_last_error=True)


def GetFileVersionInfo(path, block):
    size = _version.GetFileVersionInfoSizeW(path, None)
    if not size:
        raise ctypes.WinError(ctypes.get_last_error())
    data = ctypes.create_string_buffer(size)
    if not _version.GetFileVersionInfoW(path, 0, size, data):
        raise ctypes.WinError(ctypes.get_last_error())
    value = ctypes.c_void_p()
    length = wintypes.UINT()
    if not _version.VerQueryValueW(
            data, block, ctypes.byref(value), ctypes.byref(length)):
        raise ctypes.WinError(ctypes.get_last_error())
    # VS_FIXEDFILEINFO: signature, struct version, file version high and low
    fields = ctypes.cast(value, ctypes.POINTER(wintypes.DWORD))
    return {'FileVersionMS': fields[2], 'FileVersionLS': fields[3]}

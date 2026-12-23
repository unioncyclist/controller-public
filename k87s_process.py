"""Best-effort detection of the vendor HUB so the service can warn about concurrent writers."""
import ctypes as c
from ctypes import wintypes as w

TH32CS_SNAPPROCESS = 0x00000002
MAX_PATH = 260
INVALID_HANDLE_VALUE = c.c_void_p(-1).value


class PROCESSENTRY32W(c.Structure):
    _fields_ = [
        ('dwSize', w.DWORD), ('cntUsage', w.DWORD), ('th32ProcessID', w.DWORD),
        ('th32DefaultHeapID', c.c_size_t), ('th32ModuleID', w.DWORD),
        ('cntThreads', w.DWORD), ('th32ParentProcessID', w.DWORD),
        ('pcPriClassBase', c.c_long), ('dwFlags', w.DWORD),
        ('szExeFile', w.WCHAR * MAX_PATH),
    ]


def process_names():
    if not hasattr(c, 'WinDLL'):
        return []
    kernel = c.WinDLL('kernel32', use_last_error=True)
    kernel.CreateToolhelp32Snapshot.argtypes = [w.DWORD, w.DWORD]
    kernel.CreateToolhelp32Snapshot.restype = w.HANDLE
    kernel.Process32FirstW.argtypes = [w.HANDLE, c.POINTER(PROCESSENTRY32W)]
    kernel.Process32FirstW.restype = w.BOOL
    kernel.Process32NextW.argtypes = [w.HANDLE, c.POINTER(PROCESSENTRY32W)]
    kernel.Process32NextW.restype = w.BOOL
    kernel.CloseHandle.argtypes = [w.HANDLE]
    kernel.CloseHandle.restype = w.BOOL
    snapshot = kernel.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if snapshot == INVALID_HANDLE_VALUE:
        return []
    names = set()
    entry = PROCESSENTRY32W()
    entry.dwSize = c.sizeof(entry)
    try:
        if kernel.Process32FirstW(snapshot, c.byref(entry)):
            while True:
                names.add(entry.szExeFile)
                if not kernel.Process32NextW(snapshot, c.byref(entry)):
                    break
    finally:
        kernel.CloseHandle(snapshot)
    return sorted(names)


def vendor_processes(names=None):
    names = process_names() if names is None else names
    return sorted({name for name in names if 'mchose' in name.lower()})

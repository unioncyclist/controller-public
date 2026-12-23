"""Windows native HID discovery and bounded overlapped I/O. No driver changes."""
import ctypes as c
from ctypes import wintypes as w
import time

class GUID(c.Structure):
    _fields_ = [('Data1',w.DWORD),('Data2',w.WORD),('Data3',w.WORD),('Data4',c.c_ubyte*8)]

class Interface(c.Structure):
    _fields_ = [('cbSize',w.DWORD),('guid',GUID),('flags',w.DWORD),('reserved',c.c_size_t)]

class Attributes(c.Structure):
    _fields_ = [('Size',w.DWORD),('VendorID',w.WORD),('ProductID',w.WORD),('VersionNumber',w.WORD)]

class Overlapped(c.Structure):
    _fields_ = [('Internal',c.c_size_t),('InternalHigh',c.c_size_t),('Offset',w.DWORD),('OffsetHigh',w.DWORD),('hEvent',w.HANDLE)]

hid = c.WinDLL('hid',use_last_error=True)
setup = c.WinDLL('setupapi',use_last_error=True)
kernel = c.WinDLL('kernel32',use_last_error=True)

def bind(lib,name,args,result):
    f=getattr(lib,name); f.argtypes=args; f.restype=result; return f

bind(hid,'HidD_GetHidGuid',[c.POINTER(GUID)],None)
bind(hid,'HidD_GetAttributes',[w.HANDLE,c.POINTER(Attributes)],c.c_ubyte)
bind(hid,'HidD_GetPreparsedData',[w.HANDLE,c.POINTER(c.c_void_p)],c.c_ubyte)
bind(hid,'HidD_FreePreparsedData',[c.c_void_p],c.c_ubyte)
bind(hid,'HidP_GetCaps',[c.c_void_p,c.c_void_p],c.c_long)
bind(hid,'HidD_GetProductString',[w.HANDLE,c.c_void_p,w.ULONG],c.c_ubyte)
bind(hid,'HidD_GetManufacturerString',[w.HANDLE,c.c_void_p,w.ULONG],c.c_ubyte)
bind(hid,'HidD_FlushQueue',[w.HANDLE],c.c_ubyte)
bind(setup,'SetupDiGetClassDevsW',[c.POINTER(GUID),w.LPCWSTR,w.HWND,w.DWORD],w.HANDLE)
bind(setup,'SetupDiEnumDeviceInterfaces',[w.HANDLE,c.c_void_p,c.POINTER(GUID),w.DWORD,c.POINTER(Interface)],w.BOOL)
bind(setup,'SetupDiGetDeviceInterfaceDetailW',[w.HANDLE,c.POINTER(Interface),c.c_void_p,w.DWORD,c.POINTER(w.DWORD),c.c_void_p],w.BOOL)
bind(setup,'SetupDiDestroyDeviceInfoList',[w.HANDLE],w.BOOL)
bind(kernel,'CreateFileW',[w.LPCWSTR,w.DWORD,w.DWORD,c.c_void_p,w.DWORD,w.DWORD,w.HANDLE],w.HANDLE)
bind(kernel,'CloseHandle',[w.HANDLE],w.BOOL)
bind(kernel,'CreateEventW',[c.c_void_p,w.BOOL,w.BOOL,w.LPCWSTR],w.HANDLE)
bind(kernel,'WaitForSingleObject',[w.HANDLE,w.DWORD],w.DWORD)
bind(kernel,'ReadFile',[w.HANDLE,c.c_void_p,w.DWORD,c.POINTER(w.DWORD),c.POINTER(Overlapped)],w.BOOL)
bind(kernel,'WriteFile',[w.HANDLE,c.c_void_p,w.DWORD,c.POINTER(w.DWORD),c.POINTER(Overlapped)],w.BOOL)
bind(kernel,'GetOverlappedResult',[w.HANDLE,c.POINTER(Overlapped),c.POINTER(w.DWORD),w.BOOL],w.BOOL)
bind(kernel,'CancelIoEx',[w.HANDLE,c.POINTER(Overlapped)],w.BOOL)
INVALID = c.c_void_p(-1).value


def discover():
    guid=GUID(); hid.HidD_GetHidGuid(c.byref(guid))
    info=setup.SetupDiGetClassDevsW(c.byref(guid),None,None,0x12)
    if info == INVALID: raise c.WinError(c.get_last_error())
    devices=[]
    try:
        index=0
        while True:
            interface=Interface(); interface.cbSize=c.sizeof(interface)
            if not setup.SetupDiEnumDeviceInterfaces(info,None,c.byref(guid),index,c.byref(interface)):
                error=c.get_last_error()
                if error==259: break
                raise c.WinError(error)
            index+=1
            required=w.DWORD()
            setup.SetupDiGetDeviceInterfaceDetailW(info,c.byref(interface),None,0,c.byref(required),None)
            detail=c.create_string_buffer(required.value)
            c.cast(detail,c.POINTER(w.DWORD))[0]=8 if c.sizeof(c.c_void_p)==8 else 6
            if not setup.SetupDiGetDeviceInterfaceDetailW(info,c.byref(interface),detail,required.value,None,None):
                raise c.WinError(c.get_last_error())
            path=c.wstring_at(c.addressof(detail)+4)
            if 'vid_3837&pid_200e' not in path.lower(): continue
            handle=kernel.CreateFileW(path,0,3,None,3,0,None)
            if handle==INVALID: raise c.WinError(c.get_last_error())
            try:
                attrs=Attributes(); attrs.Size=c.sizeof(attrs)
                if not hid.HidD_GetAttributes(handle,c.byref(attrs)): raise c.WinError(c.get_last_error())
                if (attrs.VendorID,attrs.ProductID)!=(0x3837,0x200e): continue
                pp=c.c_void_p()
                if not hid.HidD_GetPreparsedData(handle,c.byref(pp)): raise c.WinError(c.get_last_error())
                caps=(w.USHORT*32)()
                try:
                    if hid.HidP_GetCaps(pp,caps)!=0x110000: raise RuntimeError('HidP_GetCaps failed')
                finally: hid.HidD_FreePreparsedData(pp)
                product=c.create_unicode_buffer(256); maker=c.create_unicode_buffer(256)
                hid.HidD_GetProductString(handle,product,c.sizeof(product))
                hid.HidD_GetManufacturerString(handle,maker,c.sizeof(maker))
                devices.append(dict(path=path,vid=attrs.VendorID,pid=attrs.ProductID,
                    product=product.value,manufacturer=maker.value,usage=caps[0],usage_page=caps[1],
                    input_length=caps[2],output_length=caps[3],feature_length=caps[4]))
            finally: kernel.CloseHandle(handle)
    finally: setup.SetupDiDestroyDeviceInfoList(info)
    return devices


def select_control(devices):
    matches=[d for d in devices if (d['vid'],d['pid'])==(0x3837,0x200e)
             and 'vid_3837&pid_200e&mi_01' in d['path'].lower()
             and (d['usage_page'],d['usage'])==(1,0)
             and d['input_length']==65 and d['output_length']==65]
    if len(matches)!=1:
        raise RuntimeError(f'Expected exactly one verified control MI_01 with 65-byte reports, found {len(matches)}; no commands sent')
    return matches[0]


class Device:
    def __init__(self,device):
        self.info=device
        self.handle=kernel.CreateFileW(device['path'],0xc0000000,3,None,3,0x40000000,None)
        if self.handle==INVALID: raise c.WinError(c.get_last_error())

    def __enter__(self): return self
    def __exit__(self,*args): kernel.CloseHandle(self.handle)

    def _io(self,write,data=None,timeout_ms=2000):
        size=65
        buffer=c.create_string_buffer(b'\0'+data,size) if write else c.create_string_buffer(size)
        event=kernel.CreateEventW(None,True,False,None)
        if not event: raise c.WinError(c.get_last_error())
        ov=Overlapped(); ov.hEvent=event
        n=w.DWORD()
        pending=False
        try:
            ok=(kernel.WriteFile if write else kernel.ReadFile)(self.handle,buffer,size,c.byref(n),c.byref(ov))
            if not ok:
                error=c.get_last_error()
                if error!=997: raise c.WinError(error)
                pending=True
                wait=kernel.WaitForSingleObject(event,timeout_ms)
                if wait!=0:
                    raise TimeoutError('HID I/O timed out' if wait==258 else f'HID wait failed: {wait}')
                if not kernel.GetOverlappedResult(self.handle,c.byref(ov),c.byref(n),False):
                    raise c.WinError(c.get_last_error())
                pending=False
            if n.value!=size: raise RuntimeError(f'Unexpected HID report size: {n.value}')
            if not write and buffer.raw[0]!=0: raise ValueError('Unexpected HID report ID')
            return buffer.raw[1:]
        finally:
            if pending:
                kernel.CancelIoEx(self.handle,c.byref(ov))
                kernel.GetOverlappedResult(self.handle,c.byref(ov),c.byref(n),True)
            kernel.CloseHandle(event)

    def exchange(self,packet):
        if len(packet)!=64 or packet[0]!=0x55 or packet[1] not in (5,6) or packet[4]!=0x38 \
           or packet[5] not in (0,8) or packet[6:8]!=b'\0\0':
            raise ValueError('Only known main-config read/write commands are permitted')
        if packet[2]!=0 or packet[3]!=(sum(packet[4:]) & 255):
            raise ValueError('Invalid outgoing status/checksum')
        if not hid.HidD_FlushQueue(self.handle): raise c.WinError(c.get_last_error())
        self._io(True,packet)
        deadline=time.monotonic()+2
        while time.monotonic()<deadline:
            reply=self._io(False,timeout_ms=max(1,int((deadline-time.monotonic())*1000)))
            if reply[0]!=0xaa: continue  # asynchronous A3 events are not acknowledgements
            if reply[1]!=packet[1] or reply[4:8]!=packet[4:8]: continue
            if reply[2]!=0 or reply[3]!=(sum(reply[4:]) & 255):
                raise ValueError('HID reply status/checksum mismatch')
            if packet[1]==6 and reply[8:]!=packet[8:]:
                raise ValueError('Write acknowledgement does not match payload')
            return reply
        raise TimeoutError('No matching acknowledgement')

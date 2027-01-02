"""Read-only DXGI adapter enumeration. No D3D device or compute context is created."""

import ctypes
import uuid


def luid_text(high, low):
    return f'0x{high & 0xffffffff:08X}_0x{low & 0xffffffff:08X}'


def adapters():
    from ctypes import wintypes as w

    class Guid(ctypes.Structure):
        _fields_ = [('data1', w.DWORD), ('data2', w.WORD), ('data3', w.WORD),
                    ('data4', ctypes.c_ubyte * 8)]

    class Luid(ctypes.Structure):
        _fields_ = [('low', w.DWORD), ('high', w.LONG)]

    class Desc(ctypes.Structure):
        _fields_ = [('description', w.WCHAR * 128), ('vendor', w.UINT), ('device', w.UINT),
                    ('subsystem', w.UINT), ('revision', w.UINT), ('dedicated_video', ctypes.c_size_t),
                    ('dedicated_system', ctypes.c_size_t), ('shared_system', ctypes.c_size_t),
                    ('luid', Luid), ('flags', w.UINT)]

    def method(pointer, index, result, *args):
        table = ctypes.cast(pointer, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
        return ctypes.WINFUNCTYPE(result, ctypes.c_void_p, *args)(table[index])

    def release(pointer):
        method(pointer, 2, w.ULONG)(pointer)

    dxgi = ctypes.WinDLL('dxgi.dll', winmode=0x00000800)  # LOAD_LIBRARY_SEARCH_SYSTEM32
    create = dxgi.CreateDXGIFactory1
    create.argtypes = [ctypes.POINTER(Guid), ctypes.POINTER(ctypes.c_void_p)]
    create.restype = w.LONG
    iid = Guid.from_buffer_copy(uuid.UUID('770aae78-f26f-4dba-a829-253c83d1b387').bytes_le)
    factory = ctypes.c_void_p()
    hr = create(ctypes.byref(iid), ctypes.byref(factory))
    if hr < 0 or not factory.value:
        raise OSError(f'CreateDXGIFactory1: 0x{hr & 0xffffffff:08x}')
    found = []
    try:
        enum = method(factory, 12, w.LONG, w.UINT, ctypes.POINTER(ctypes.c_void_p))
        for index in range(64):
            adapter = ctypes.c_void_p()
            hr = enum(factory, index, ctypes.byref(adapter))
            if hr & 0xffffffff == 0x887a0002:  # DXGI_ERROR_NOT_FOUND
                return found
            if hr < 0 or not adapter.value:
                raise OSError(f'EnumAdapters1: 0x{hr & 0xffffffff:08x}')
            try:
                desc = Desc()
                hr = method(adapter, 10, w.LONG, ctypes.POINTER(Desc))(adapter, ctypes.byref(desc))
                if hr < 0:
                    raise OSError(f'GetDesc1: 0x{hr & 0xffffffff:08x}')
                found.append({'name': desc.description, 'vendor': desc.vendor, 'device': desc.device,
                              'flags': desc.flags, 'luid': luid_text(desc.luid.high, desc.luid.low)})
            finally:
                release(adapter)
        raise OSError('DXGI adapter enumeration exceeded its bound')
    finally:
        release(factory)


def target_luid(name, found):
    matches = [a for a in found if a['vendor'] == 0x10de and not (a['flags'] & 2)
               and a['name'].casefold() == name.casefold()]
    if len(matches) != 1:
        raise ValueError('NVIDIA device does not map to one DXGI adapter')
    return matches[0]['luid'].lower()

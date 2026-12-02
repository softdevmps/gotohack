import ctypes
k = ctypes.windll.kernel32
k.OpenFileMappingW.restype = ctypes.c_void_p
k.OpenEventW.restype = ctypes.c_void_p

for name in ["Global\\GsMonShm", "GsMonShm", "Local\\GsMonShm"]:
    h = k.OpenFileMappingW(0xF001F, False, name)
    err = k.GetLastError()
    print(f"  SHM '{name}': handle={h}, err={err}")
    if h: k.CloseHandle(h)

for name in ["Global\\GsMonReq", "GsMonReq", "Global\\GsMonResp", "GsMonResp"]:
    h = k.OpenEventW(0x1F0003, False, name)
    err = k.GetLastError()
    print(f"  EVT '{name}': handle={h}, err={err}")
    if h: k.CloseHandle(h)

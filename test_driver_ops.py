"""Test vmread driver operations directly (no DLL injection).
Verifies if the driver can actually read/write memory on Win11.
Run while Delta Force is open."""

import ctypes
import ctypes.wintypes
import struct
import sys
import os

kernel32 = ctypes.windll.kernel32

SHM_NAME     = "Global\\GsMonShm"
EVT_REQ      = "Global\\GsMonReq"
EVT_RESP     = "Global\\GsMonResp"
SHM_SIZE     = 0x10000
SHM_MAGIC    = 0x474F4C44
SHM_DATA_OFF = 0x100

CMD_VM_READ  = 1
CMD_VM_BASE  = 2
CMD_VM_WRITE = 3
CMD_VM_ALLOC = 4
CMD_VM_FREE  = 5
CMD_VM_PROTECT = 6
CMD_VM_THREAD = 7

STS_IDLE  = 0
STS_DONE  = 2
STS_ERROR = 3

kernel32.OpenFileMappingW.restype  = ctypes.c_void_p
kernel32.MapViewOfFile.restype     = ctypes.c_void_p
kernel32.MapViewOfFile.argtypes    = [ctypes.c_void_p, ctypes.wintypes.DWORD,
                                       ctypes.wintypes.DWORD, ctypes.wintypes.DWORD,
                                       ctypes.c_size_t]
kernel32.OpenEventW.restype        = ctypes.c_void_p
kernel32.SetEvent.argtypes         = [ctypes.c_void_p]
kernel32.WaitForSingleObject.restype  = ctypes.wintypes.DWORD
kernel32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.wintypes.DWORD]

def find_game_pid():
    TH32CS_SNAPPROCESS = 0x2
    kernel32.CreateToolhelp32Snapshot.restype = ctypes.c_void_p
    class PE32(ctypes.Structure):
        _fields_ = [("dwSize", ctypes.wintypes.DWORD), ("cntUsage", ctypes.wintypes.DWORD),
                     ("th32ProcessID", ctypes.wintypes.DWORD),
                     ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
                     ("th32ModuleID", ctypes.wintypes.DWORD),
                     ("cntThreads", ctypes.wintypes.DWORD),
                     ("th32ParentProcessID", ctypes.wintypes.DWORD),
                     ("pcPriClassBase", ctypes.c_long),
                     ("dwFlags", ctypes.wintypes.DWORD),
                     ("szExeFile", ctypes.c_wchar * 260)]
    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    pe = PE32(); pe.dwSize = ctypes.sizeof(pe)
    if not kernel32.Process32FirstW(snap, ctypes.byref(pe)):
        kernel32.CloseHandle(snap); return 0
    target = "deltaforceclient-win64-shipping.exe"
    while True:
        if pe.szExeFile.lower() == target:
            pid = pe.th32ProcessID; kernel32.CloseHandle(snap); return pid
        if not kernel32.Process32NextW(snap, ctypes.byref(pe)): break
    kernel32.CloseHandle(snap); return 0

def main():
    print("=" * 50)
    print("  VMREAD DRIVER OPERATIONS TEST")
    print("=" * 50)

    # 1. Connect to SHM
    print("\n[1] Connecting to driver SHM...")
    hMap = kernel32.OpenFileMappingW(0xF001F, False, SHM_NAME)
    if not hMap:
        print(f"  [-] Cannot open SHM (err={kernel32.GetLastError()})")
        print("  [-] Driver not loaded? Run load_driver.bat first")
        return
    shm_ptr = kernel32.MapViewOfFile(hMap, 0xF001F, 0, 0, SHM_SIZE)
    if not shm_ptr:
        print("  [-] MapViewOfFile failed"); return

    magic = ctypes.c_uint32.from_address(shm_ptr).value
    print(f"  SHM magic: {magic:#x} (expected {SHM_MAGIC:#x}) -> {'OK' if magic == SHM_MAGIC else 'MISMATCH!'}")

    evt_req = kernel32.OpenEventW(0x1F0003, False, EVT_REQ)
    evt_resp = kernel32.OpenEventW(0x1F0003, False, EVT_RESP)
    print(f"  Events: req={evt_req}, resp={evt_resp}")

    if not evt_req or not evt_resp:
        print("  [-] Events not available"); return

    def w32(off, val): ctypes.c_uint32.from_address(shm_ptr + off).value = val
    def w64(off, val): ctypes.c_uint64.from_address(shm_ptr + off).value = val
    def r32(off): return ctypes.c_uint32.from_address(shm_ptr + off).value
    def r64(off): return ctypes.c_uint64.from_address(shm_ptr + off).value

    def send_cmd(cmd, pid=0, addr=0, size=0, prot=0, param=0):
        w32(0x04, cmd)
        w32(0x08, STS_IDLE)
        w32(0x0C, pid)
        w64(0x10, addr)
        w32(0x18, size)
        w64(0x20, param)
        w32(0x2C, prot)
        kernel32.SetEvent(evt_req)
        wait_result = kernel32.WaitForSingleObject(evt_resp, 5000)
        status = r32(0x08)
        return status, wait_result

    # 2. Find game
    print("\n[2] Finding game process...")
    pid = find_game_pid()
    if not pid:
        print("  [-] Delta Force not running")
        return
    print(f"  [+] PID: {pid}")

    # 3. Test CMD_VM_BASE
    print("\n[3] Testing VM_BASE (get module base)...")
    status, wait = send_cmd(CMD_VM_BASE, pid=pid)
    base = r64(0x20)
    img_size = r32(0x28)
    print(f"  Status: {status} (2=DONE, 3=ERROR), wait: {wait} (0=signaled, 258=timeout)")
    print(f"  Base: {base:#x}, ImageSize: {img_size:#x}")
    if status == STS_DONE and base > 0x10000:
        print("  [+] VM_BASE: OK!")
    else:
        print("  [-] VM_BASE: FAILED")
        if status == STS_ERROR:
            print("  [-] Driver returned ERROR — likely Win11 incompatibility")
        if wait == 258:
            print("  [-] TIMEOUT — driver not responding to commands")
        return

    # 4. Test CMD_VM_READ
    print("\n[4] Testing VM_READ (read PE header from game)...")
    status, wait = send_cmd(CMD_VM_READ, pid=pid, addr=base, size=0x100)
    print(f"  Status: {status}, wait: {wait}")
    if status == STS_DONE:
        data = (ctypes.c_ubyte * 0x100).from_address(shm_ptr + SHM_DATA_OFF)
        mz = bytes(data[:2])
        print(f"  First 2 bytes: {mz} (expected b'MZ')")
        if mz == b'MZ':
            print("  [+] VM_READ: OK! Successfully read game memory")
            e_lfanew = struct.unpack_from('<I', bytes(data), 0x3C)[0]
            print(f"  PE header offset: {e_lfanew:#x}")
        else:
            print("  [-] VM_READ: Got data but it's not a valid PE header")
            print(f"  First 16 bytes: {bytes(data[:16]).hex()}")
    else:
        print("  [-] VM_READ: FAILED")
        if status == STS_ERROR:
            print("  [-] Driver cannot read game memory — this is the problem!")
            print("  [-] MmCopyVirtualMemory likely failing on Win11")

    # 5. Test CMD_VM_ALLOC
    print("\n[5] Testing VM_ALLOC (allocate memory in game)...")
    status, wait = send_cmd(CMD_VM_ALLOC, pid=pid, size=0x1000, prot=0x40)
    alloc_addr = r64(0x20)
    print(f"  Status: {status}, wait: {wait}")
    print(f"  Allocated at: {alloc_addr:#x}")
    if status == STS_DONE and alloc_addr > 0x10000:
        print("  [+] VM_ALLOC: OK!")
        # Free it
        send_cmd(CMD_VM_FREE, pid=pid, addr=alloc_addr)
        print("  [+] Freed test allocation")
    else:
        print("  [-] VM_ALLOC: FAILED")

    # 6. Summary
    print("\n" + "=" * 50)
    print("  SUMMARY")
    print("=" * 50)
    if status == STS_DONE:
        print("  Driver operations WORK on Win11!")
        print("  The crash is likely inside the DLL itself,")
        print("  not a driver compatibility issue.")
    else:
        print("  Driver operations FAIL on Win11!")
        print("  Puky is right — the driver needs to be")
        print("  rewritten/fixed for Win11 compatibility.")

    kernel32.UnmapViewOfFile(shm_ptr)
    kernel32.CloseHandle(hMap)
    if evt_req: kernel32.CloseHandle(evt_req)
    if evt_resp: kernel32.CloseHandle(evt_resp)

if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(f"[-] Error: {e}")
        import traceback; traceback.print_exc()
    input("\nPress Enter to exit...")

"""Kernel-assisted DLL injector for ESP overlay.

Uses the vmread kernel driver for all operations:
- Memory allocation via kernel (bypasses usermode hooks)
- Memory write via kernel (MmCopyVirtualMemory)
- Thread creation via kernel (RtlCreateUserThread)
- ACE anti-cheat cannot intercept any of these

Usage:
    python inject.py                    # auto-detect Delta Force PID
    python inject.py --pid 12345        # explicit PID
    python inject.py --dll custom.dll   # custom DLL path
"""
import argparse
import ctypes
import ctypes.wintypes
import os
import struct
import subprocess
import sys
import time

kernel32 = ctypes.windll.kernel32

# ── SHM protocol constants (must match vmread.h) ──

SHM_NAME     = "Global\\GsMonShm"
EVT_REQ      = "Global\\GsMonReq"
EVT_RESP     = "Global\\GsMonResp"
SHM_SIZE     = 0x10000
SHM_MAGIC    = 0x474F4C44
SHM_DATA_OFF = 0x100
SHM_MAX_DATA = SHM_SIZE - SHM_DATA_OFF

CMD_NONE     = 0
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

PAGE_READWRITE         = 0x04
PAGE_EXECUTE_READ      = 0x20
PAGE_EXECUTE_READWRITE = 0x40

IMAGE_REL_BASED_DIR64   = 10
IMAGE_REL_BASED_HIGHLOW = 3
IMAGE_ORDINAL_FLAG64    = 0x8000000000000000

SECTION_MEM_EXECUTE = 0x20000000
SECTION_MEM_READ    = 0x40000000
SECTION_MEM_WRITE   = 0x80000000


kernel32.OpenFileMappingW.restype  = ctypes.c_void_p
kernel32.MapViewOfFile.restype     = ctypes.c_void_p
kernel32.MapViewOfFile.argtypes    = [ctypes.c_void_p, ctypes.wintypes.DWORD,
                                       ctypes.wintypes.DWORD, ctypes.wintypes.DWORD,
                                       ctypes.c_size_t]
kernel32.UnmapViewOfFile.argtypes  = [ctypes.c_void_p]
kernel32.OpenEventW.restype        = ctypes.c_void_p
kernel32.SetEvent.argtypes         = [ctypes.c_void_p]
kernel32.WaitForSingleObject.restype  = ctypes.wintypes.DWORD
kernel32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.wintypes.DWORD]

FILE_MAP_ALL_ACCESS = 0xF001F


class KernelBridge:
    """Communicates with the vmread kernel driver via shared memory."""

    def __init__(self):
        # Open kernel-created shared memory via Win32 API
        hMap = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, SHM_NAME)
        if not hMap:
            err = kernel32.GetLastError()
            raise RuntimeError(f"Cannot open SHM '{SHM_NAME}' (error={err}, driver not loaded?)")

        self.shm_handle = hMap
        self.shm_ptr = kernel32.MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, SHM_SIZE)
        if not self.shm_ptr:
            raise RuntimeError("MapViewOfFile failed")

        # Read magic via ctypes
        magic = ctypes.c_uint32.from_address(self.shm_ptr).value
        if magic != SHM_MAGIC:
            raise RuntimeError(f"SHM magic mismatch: {magic:#x} (expected {SHM_MAGIC:#x})")

        self.evt_req  = kernel32.OpenEventW(0x1F0003, False, EVT_REQ)
        self.evt_resp = kernel32.OpenEventW(0x1F0003, False, EVT_RESP)
        if not self.evt_req or not self.evt_resp:
            raise RuntimeError("Cannot open driver events (driver not loaded?)")

        # Wrap pointer as a ctypes array for easy read/write
        self.shm = (ctypes.c_ubyte * SHM_SIZE).from_address(self.shm_ptr)

    def _write_u32(self, off, val):
        ctypes.c_uint32.from_address(self.shm_ptr + off).value = val

    def _write_u64(self, off, val):
        ctypes.c_uint64.from_address(self.shm_ptr + off).value = val

    def _read_u32(self, off):
        return ctypes.c_uint32.from_address(self.shm_ptr + off).value

    def _read_u64(self, off):
        return ctypes.c_uint64.from_address(self.shm_ptr + off).value

    def _send(self, cmd, pid=0, addr=0, size=0, prot=0, param=0, data=None):
        self._write_u32(0x04, cmd)
        self._write_u32(0x08, STS_IDLE)
        self._write_u32(0x0C, pid)
        self._write_u64(0x10, addr)
        self._write_u32(0x18, size)
        self._write_u64(0x20, param)
        self._write_u32(0x2C, prot)
        if data:
            ctypes.memmove(self.shm_ptr + SHM_DATA_OFF, data, len(data))

        kernel32.SetEvent(self.evt_req)
        kernel32.WaitForSingleObject(self.evt_resp, 10000)

        return self._read_u32(0x08) == STS_DONE

    def read(self, pid, addr, size):
        if size > SHM_MAX_DATA:
            raise ValueError(f"Read too large: {size}")
        if self._send(CMD_VM_READ, pid=pid, addr=addr, size=size):
            buf = (ctypes.c_ubyte * size)()
            ctypes.memmove(buf, self.shm_ptr + SHM_DATA_OFF, size)
            return bytes(buf)
        return None

    def write(self, pid, addr, data):
        if len(data) > SHM_MAX_DATA:
            off = 0
            while off < len(data):
                chunk = data[off:off + SHM_MAX_DATA]
                if not self._send(CMD_VM_WRITE, pid=pid, addr=addr + off,
                                   size=len(chunk), data=chunk):
                    return False
                off += len(chunk)
            return True
        return self._send(CMD_VM_WRITE, pid=pid, addr=addr, size=len(data), data=data)

    def alloc(self, pid, size, prot=PAGE_EXECUTE_READWRITE):
        if self._send(CMD_VM_ALLOC, pid=pid, size=size, prot=prot):
            return self._read_u64(0x20)
        return 0

    def free(self, pid, addr):
        return self._send(CMD_VM_FREE, pid=pid, addr=addr)

    def protect(self, pid, addr, size, prot):
        return self._send(CMD_VM_PROTECT, pid=pid, addr=addr, size=size, prot=prot)

    def create_thread(self, pid, start_addr, param=0):
        return self._send(CMD_VM_THREAD, pid=pid, addr=start_addr, param=param)

    def get_base(self, pid):
        if self._send(CMD_VM_BASE, pid=pid):
            return self._read_u64(0x20), self._read_u32(0x28)
        return 0, 0

    def close(self):
        if self.shm_ptr:
            kernel32.UnmapViewOfFile(self.shm_ptr)
        if self.shm_handle:
            kernel32.CloseHandle(self.shm_handle)
        if self.evt_req:  kernel32.CloseHandle(self.evt_req)
        if self.evt_resp: kernel32.CloseHandle(self.evt_resp)


def _enum_processes():
    TH32CS_SNAPPROCESS = 0x2
    kernel32.CreateToolhelp32Snapshot.restype = ctypes.c_void_p

    class PROCESSENTRY32W(ctypes.Structure):
        _fields_ = [
            ("dwSize", ctypes.wintypes.DWORD),
            ("cntUsage", ctypes.wintypes.DWORD),
            ("th32ProcessID", ctypes.wintypes.DWORD),
            ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
            ("th32ModuleID", ctypes.wintypes.DWORD),
            ("cntThreads", ctypes.wintypes.DWORD),
            ("th32ParentProcessID", ctypes.wintypes.DWORD),
            ("pcPriClassBase", ctypes.c_long),
            ("dwFlags", ctypes.wintypes.DWORD),
            ("szExeFile", ctypes.c_wchar * 260),
        ]

    snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    if snap is None or snap == ctypes.c_void_p(-1).value:
        return
    pe = PROCESSENTRY32W()
    pe.dwSize = ctypes.sizeof(pe)
    if not kernel32.Process32FirstW(snap, ctypes.byref(pe)):
        kernel32.CloseHandle(snap)
        return
    while True:
        yield pe.szExeFile.lower(), pe.th32ProcessID
        pe.dwSize = ctypes.sizeof(pe)
        if not kernel32.Process32NextW(snap, ctypes.byref(pe)):
            break
    kernel32.CloseHandle(snap)


def find_game_pid():
    for name, pid in _enum_processes():
        if name == "deltaforceclient-win64-shipping.exe":
            return pid
    return 0


def _get_window_title(pid):
    """Get the main window title for a process."""
    user32 = ctypes.windll.user32
    result = []
    def _cb(hwnd, _):
        tid_pid = ctypes.wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(tid_pid))
        if tid_pid.value == pid and user32.IsWindowVisible(hwnd):
            length = user32.GetWindowTextLengthW(hwnd)
            if length > 0:
                buf = ctypes.create_unicode_buffer(length + 1)
                user32.GetWindowTextW(hwnd, buf, length + 1)
                result.append(buf.value)
        return True
    WNDENUMPROC = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    user32.EnumWindows(WNDENUMPROC(_cb), 0)
    return result


def find_discord_pid():
    overlay_pid = 0
    browser_pid = 0
    renderer_pid = 0
    renderer_ws = 0
    fallback_pid = 0

    k32 = ctypes.windll.kernel32
    k32.OpenProcess.restype = ctypes.c_void_p

    cmdlines = {}
    try:
        out = subprocess.check_output(
            'wmic process where "name=\'discord.exe\'" get processid,commandline /format:list',
            stderr=subprocess.DEVNULL, text=True, timeout=10, shell=True
        )
        cmdline = ""
        for line in out.splitlines():
            line = line.strip()
            if line.startswith("CommandLine="):
                cmdline = line[12:]
            elif line.startswith("ProcessId="):
                pid = int(line[10:])
                cmdlines[pid] = cmdline
                cmdline = ""
    except Exception:
        pass

    for name, pid in _enum_processes():
        if name != "discord.exe":
            continue
        if not fallback_pid:
            fallback_pid = pid

        titles = _get_window_title(pid)
        for t in titles:
            if "overlay" in t.lower():
                overlay_pid = pid
                break

        cmd = cmdlines.get(pid, "")
        if cmd and "--type=" not in cmd:
            browser_pid = pid
        elif "--type=renderer" in cmd:
            hproc = k32.OpenProcess(0x0400 | 0x0010, False, pid)
            if hproc:
                class PMC(ctypes.Structure):
                    _fields_ = [("cb", ctypes.c_uint32), ("PageFaultCount", ctypes.c_uint32),
                                ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                                ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                                ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                                ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t)]
                pmc = PMC()
                pmc.cb = ctypes.sizeof(pmc)
                psapi = ctypes.windll.psapi
                if psapi.GetProcessMemoryInfo(ctypes.c_void_p(hproc), ctypes.byref(pmc), pmc.cb):
                    ws = pmc.WorkingSetSize
                    if ws > renderer_ws:
                        renderer_ws = ws
                        renderer_pid = pid
                k32.CloseHandle(ctypes.c_void_p(hproc))

    # Renderer is safest target (isolated process, won't crash Discord)
    if renderer_pid:
        print(f"  [*] Discord renderer: PID {renderer_pid} ({renderer_ws // (1024*1024)}MB)", flush=True)
        return renderer_pid
    if overlay_pid:
        print(f"  [*] Discord overlay owner: PID {overlay_pid}", flush=True)
        return overlay_pid
    if browser_pid:
        print(f"  [*] Discord browser: PID {browser_pid}", flush=True)
        return browser_pid
    if fallback_pid:
        print(f"  [*] Discord process (fallback): PID {fallback_pid}", flush=True)
    return fallback_pid


class PE:
    """Minimal PE parser."""

    def __init__(self, data: bytes):
        self.data = data
        if struct.unpack_from("<H", data, 0)[0] != 0x5A4D:
            raise ValueError("Not a valid PE file")

        self.e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
        if struct.unpack_from("<I", data, self.e_lfanew)[0] != 0x00004550:
            raise ValueError("Invalid NT signature")

        fh_off = self.e_lfanew + 4
        self.num_sections = struct.unpack_from("<H", data, fh_off + 2)[0]
        self.opt_hdr_size = struct.unpack_from("<H", data, fh_off + 16)[0]

        oh_off = fh_off + 20
        if struct.unpack_from("<H", data, oh_off)[0] != 0x20B:
            raise ValueError("Only PE32+ (x64) supported")

        self.image_base    = struct.unpack_from("<Q", data, oh_off + 24)[0]
        self.section_align = struct.unpack_from("<I", data, oh_off + 32)[0]
        self.size_of_image = struct.unpack_from("<I", data, oh_off + 56)[0]
        self.size_of_hdrs  = struct.unpack_from("<I", data, oh_off + 60)[0]
        self.entry_rva     = struct.unpack_from("<I", data, oh_off + 16)[0]

        dd_off = oh_off + 112
        self.import_rva, self.import_size = struct.unpack_from("<II", data, dd_off + 8)
        self.except_rva, self.except_size = struct.unpack_from("<II", data, dd_off + 24)
        self.reloc_rva, self.reloc_size   = struct.unpack_from("<II", data, dd_off + 40)

        sec_off = oh_off + self.opt_hdr_size
        self.sections = []
        for i in range(self.num_sections):
            s = sec_off + i * 40
            name = data[s:s+8].rstrip(b'\x00').decode('ascii', errors='replace')
            vsize, vrva, raw_size, raw_ptr = struct.unpack_from("<IIII", data, s + 8)
            chars = struct.unpack_from("<I", data, s + 36)[0]
            self.sections.append({
                'name': name, 'vsize': vsize, 'vrva': vrva,
                'raw_size': raw_size, 'raw_ptr': raw_ptr, 'chars': chars
            })


def _section_prot(chars):
    r = chars & SECTION_MEM_READ
    w = chars & SECTION_MEM_WRITE
    x = chars & SECTION_MEM_EXECUTE
    if x and w:   return PAGE_EXECUTE_READWRITE
    if x:         return PAGE_EXECUTE_READ
    if w:         return PAGE_READWRITE
    return PAGE_READWRITE


def _process_relocations(image, pe, delta):
    if not pe.reloc_rva or delta == 0:
        return
    off = pe.reloc_rva
    count = 0
    while off < pe.reloc_rva + pe.reloc_size:
        block_rva = struct.unpack_from('<I', image, off)[0]
        block_size = struct.unpack_from('<I', image, off + 4)[0]
        if block_size == 0:
            break
        num_entries = (block_size - 8) // 2
        for i in range(num_entries):
            entry = struct.unpack_from('<H', image, off + 8 + i * 2)[0]
            etype = entry >> 12
            eoff = entry & 0xFFF
            if etype == IMAGE_REL_BASED_DIR64:
                rva = block_rva + eoff
                val = struct.unpack_from('<Q', image, rva)[0]
                struct.pack_into('<Q', image, rva, val + delta)
                count += 1
            elif etype == IMAGE_REL_BASED_HIGHLOW:
                rva = block_rva + eoff
                val = struct.unpack_from('<I', image, rva)[0]
                struct.pack_into('<I', image, rva, (val + delta) & 0xFFFFFFFF)
                count += 1
        off += block_size
    print(f"    Relocations: {count} entries, delta={delta:#x}")


def _find_code_cave(min_size=16):
    kernel32.GetModuleHandleA.restype = ctypes.c_void_p
    for mod_name in [b"kernel32.dll", b"ntdll.dll", b"kernelbase.dll"]:
        mod = kernel32.GetModuleHandleA(mod_name)
        if not mod:
            continue
        e_lfanew = struct.unpack_from('<I',
            bytes((ctypes.c_ubyte * 4).from_address(mod + 0x3C)), 0)[0]
        hdr = bytes((ctypes.c_ubyte * 0x400).from_address(mod + e_lfanew))
        num_sec = struct.unpack_from('<H', hdr, 6)[0]
        opt_sz = struct.unpack_from('<H', hdr, 20)[0]
        for si in range(num_sec):
            s = 24 + opt_sz + si * 40
            name = hdr[s:s+8].rstrip(b'\x00')
            vsize, vrva = struct.unpack_from('<II', hdr, s + 8)
            chars = struct.unpack_from('<I', hdr, s + 36)[0]
            if not (chars & SECTION_MEM_EXECUTE):
                continue
            scan_addr = mod + vrva
            scan_data = bytes((ctypes.c_ubyte * vsize).from_address(scan_addr))
            best_start = best_len = run_start = run_len = 0
            for j, b in enumerate(scan_data):
                if b in (0xCC, 0x00):
                    if run_len == 0: run_start = j
                    run_len += 1
                    if run_len > best_len:
                        best_start, best_len = run_start, run_len
                else:
                    run_len = 0
            if best_len >= min_size:
                addr = scan_addr + best_start
                orig = scan_data[best_start:best_start + min_size]
                mod_str = mod_name.decode()
                print(f"    Cave in {mod_str} .{name.decode()}: {best_len} bytes at {addr:#x}")
                return addr, bytes(orig), mod_str
    return None, None, None


def _get_remote_module_base(kb, pid, name):
    """Get module base from remote process by reading PEB."""
    # For kernel32.dll and other system DLLs, they're at the same address
    # across processes (ASLR randomized once at boot)
    kernel32.GetModuleHandleA.restype = ctypes.c_void_p
    local = kernel32.GetModuleHandleA(name.encode())
    return local if local else 0


def _resolve_imports_local(image, pe, alloc):
    """Resolve imports using local module addresses.
    System DLLs are at the same address in all processes (ASLR per-boot)."""
    if not pe.import_rva:
        return True

    kernel32.GetModuleHandleA.restype = ctypes.c_void_p
    kernel32.LoadLibraryA.restype = ctypes.c_void_p
    kernel32.GetProcAddress.restype = ctypes.c_void_p
    kernel32.GetProcAddress.argtypes = [ctypes.c_void_p, ctypes.c_char_p]

    imp_off = pe.import_rva
    while True:
        ilt_rva = struct.unpack_from("<I", image, imp_off)[0]
        name_rva = struct.unpack_from("<I", image, imp_off + 12)[0]
        iat_rva = struct.unpack_from("<I", image, imp_off + 16)[0]
        if name_rva == 0:
            break

        dll_name = bytes(image[name_rva:]).split(b'\x00')[0].decode('ascii')
        local_mod = kernel32.GetModuleHandleA(dll_name.encode())
        if not local_mod:
            local_mod = kernel32.LoadLibraryA(dll_name.encode())
        if not local_mod:
            print(f"[!] Cannot resolve module: {dll_name}")
            imp_off += 20
            continue

        thunk_off = iat_rva
        orig_off = ilt_rva if ilt_rva else iat_rva
        func_count = 0
        while True:
            thunk_val = struct.unpack_from("<Q", image, orig_off)[0]
            if thunk_val == 0:
                break
            if thunk_val & IMAGE_ORDINAL_FLAG64:
                ordinal = thunk_val & 0xFFFF
                func_addr = kernel32.GetProcAddress(ctypes.c_void_p(local_mod),
                                                     ctypes.c_char_p(ordinal))
            else:
                hint_rva = thunk_val & 0x7FFFFFFF
                func_name = bytes(image[hint_rva + 2:]).split(b'\x00')[0].decode('ascii')
                func_addr = kernel32.GetProcAddress(local_mod, func_name.encode())

            if func_addr:
                struct.pack_into("<Q", image, thunk_off, func_addr)
                func_count += 1

            thunk_off += 8
            orig_off += 8

        print(f"    import {dll_name:30s} -> {func_count} functions")
        imp_off += 20

    return True


def _write_to_process(kb, pid, addr, data):
    """Write data to target process - kernel first, WPM fallback."""
    if kb.write(pid, addr, data):
        return True
    kernel32.OpenProcess.restype = ctypes.c_void_p
    kernel32.WriteProcessMemory.restype = ctypes.c_bool
    kernel32.WriteProcessMemory.argtypes = [ctypes.c_void_p, ctypes.c_void_p,
                                              ctypes.c_char_p, ctypes.c_size_t,
                                              ctypes.POINTER(ctypes.c_size_t)]
    hProc = kernel32.OpenProcess(0x1F0FFF, False, pid)
    if not hProc:
        return False
    buf = bytes(data) if isinstance(data, (bytearray,)) else data
    written = ctypes.c_size_t(0)
    ok = kernel32.WriteProcessMemory(hProc, ctypes.c_void_p(addr), buf, len(buf),
                                       ctypes.byref(written))
    kernel32.CloseHandle(hProc)
    return ok


def _alloc_in_process(kb, pid, size, prot=PAGE_EXECUTE_READWRITE):
    """Alloc in target process - kernel first, VirtualAllocEx fallback."""
    addr = kb.alloc(pid, size, prot)
    if addr:
        return addr
    kernel32.OpenProcess.restype = ctypes.c_void_p
    kernel32.VirtualAllocEx.restype = ctypes.c_void_p
    kernel32.VirtualAllocEx.argtypes = [ctypes.c_void_p, ctypes.c_void_p,
                                         ctypes.c_size_t, ctypes.wintypes.DWORD,
                                         ctypes.wintypes.DWORD]
    hProc = kernel32.OpenProcess(0x1F0FFF, False, pid)
    if not hProc:
        return 0
    addr = kernel32.VirtualAllocEx(hProc, None, size, 0x3000, prot)
    kernel32.CloseHandle(hProc)
    return addr or 0


def kernel_inject(pid, dll_path):
    dll_path = os.path.abspath(dll_path)
    if not os.path.isfile(dll_path):
        print(f"[-] DLL not found: {dll_path}")
        return False

    for f in [r"C:\Users\Puky\Desktop\esp_dllmain.txt",
              r"C:\Users\Puky\Desktop\esp_inject.log"]:
        try: os.remove(f)
        except OSError: pass

    try:
        kb = KernelBridge()
        print("[+] Kernel driver connected")
    except Exception as e:
        print(f"[-] {e}")
        return False

    # ── 1. Read and parse PE ──
    with open(dll_path, 'rb') as f:
        raw = f.read()
    pe = PE(raw)
    print(f"[*] PE: ImageBase={pe.image_base:#x} SizeOfImage={pe.size_of_image:#x} Entry={pe.entry_rva:#x}")
    print(f"    Sections: {len(pe.sections)}  Imports: {pe.import_rva:#x}  Relocs: {pe.reloc_rva:#x}  Exceptions: {pe.except_rva:#x}")

    # ── 2. Allocate image in target process ──
    image_alloc = _alloc_in_process(kb, pid, pe.size_of_image, PAGE_EXECUTE_READWRITE)
    if not image_alloc:
        print("[-] Image alloc failed"); kb.close(); return False
    print(f"[+] Image allocated at {image_alloc:#x}")

    # ── 3. Build image in local buffer ──
    image = bytearray(pe.size_of_image)
    image[:pe.size_of_hdrs] = raw[:pe.size_of_hdrs]
    for sec in pe.sections:
        copy_sz = min(sec['raw_size'], sec['vsize'])
        if copy_sz > 0 and sec['raw_ptr'] > 0:
            image[sec['vrva']:sec['vrva'] + copy_sz] = raw[sec['raw_ptr']:sec['raw_ptr'] + copy_sz]
        print(f"    section {sec['name']:8s}  RVA={sec['vrva']:#08x}  VSize={sec['vsize']:#x}  RawSize={sec['raw_size']:#x}")

    # ── 4. Process relocations ──
    delta = image_alloc - pe.image_base
    _process_relocations(image, pe, delta)

    # ── 5. Resolve imports ──
    print("[*] Resolving imports...")
    if not _resolve_imports_local(image, pe, image_alloc):
        print("[-] Import resolution failed"); kb.close(); return False

    # ── 6. Write image to target process ──
    print("[*] Writing image to target process...")
    if not _write_to_process(kb, pid, image_alloc, bytes(image)):
        print("[-] Image write failed"); kb.close(); return False
    print(f"[+] Image written ({len(image)} bytes)")

    # ── 7. Set proper section protections ──
    for sec in pe.sections:
        prot = _section_prot(sec['chars'])
        kb.protect(pid, image_alloc + sec['vrva'], sec['vsize'], prot)

    # ── 8. Find code cave for 14-byte trampoline ──
    cave_addr, cave_orig, cave_mod = _find_code_cave(16)
    if not cave_addr:
        print("[-] No code cave found"); kb.close(); return False
    print(f"[+] Code cave at {cave_addr:#x} in {cave_mod}")

    # ── 9. Allocate flag for signaling ──
    flag_alloc = _alloc_in_process(kb, pid, 16, PAGE_READWRITE)
    if not flag_alloc:
        print("[-] Flag alloc failed"); kb.close(); return False
    _write_to_process(kb, pid, flag_alloc, b'\x00' * 16)

    # ── 10. Build DllMain shellcode ──
    entry_addr = image_alloc + pe.entry_rva
    kernel32.GetModuleHandleA.restype = ctypes.c_void_p
    kernel32.GetProcAddress.restype = ctypes.c_void_p
    kernel32.GetProcAddress.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    ntdll_mod = kernel32.GetModuleHandleA(b"ntdll.dll")
    rtl_add_ft = kernel32.GetProcAddress(ntdll_mod, b"RtlAddFunctionTable") if ntdll_mod else 0

    sc = bytearray()
    sc += b'\x48\x83\xEC\x28'                               # sub rsp, 0x28

    # Signal "thread alive"
    sc += b'\x48\xB8' + struct.pack('<Q', flag_alloc)        # mov rax, flag
    sc += b'\xC7\x00\xAA\xAA\x00\x00'                       # mov dword [rax], 0xAAAA

    # Register exception handlers: RtlAddFunctionTable(pdata, count, base)
    if pe.except_rva and pe.except_size and rtl_add_ft:
        pdata_addr = image_alloc + pe.except_rva
        num_funcs = pe.except_size // 12
        sc += b'\x48\xB9' + struct.pack('<Q', pdata_addr)    # mov rcx, pdata
        sc += b'\xBA' + struct.pack('<I', num_funcs)          # mov edx, count
        sc += b'\x49\xB8' + struct.pack('<Q', image_alloc)   # mov r8, base
        sc += b'\x48\xB8' + struct.pack('<Q', rtl_add_ft)    # mov rax, RtlAddFunctionTable
        sc += b'\xFF\xD0'                                     # call rax

    # Call DllMain(hinstDLL, DLL_PROCESS_ATTACH, NULL)
    sc += b'\x48\xB9' + struct.pack('<Q', image_alloc)       # mov rcx, hinstDLL
    sc += b'\x48\xC7\xC2\x01\x00\x00\x00'                   # mov rdx, 1
    sc += b'\x4D\x31\xC0'                                     # xor r8, r8
    sc += b'\x48\xB8' + struct.pack('<Q', entry_addr)         # mov rax, DllMain
    sc += b'\xFF\xD0'                                         # call rax

    # Signal "DllMain returned"
    sc += b'\x48\xB8' + struct.pack('<Q', flag_alloc)        # mov rax, flag
    sc += b'\xC7\x00\x01\x00\x00\x00'                       # mov dword [rax], 1
    sc += b'\x48\x83\xC4\x28'                                # add rsp, 0x28
    sc += b'\xC3'                                             # ret

    print(f"[*] Shellcode: {len(sc)} bytes, entry={entry_addr:#x}")

    # ── 11. Allocate shellcode + write trampoline to code cave ──
    sc_alloc = _alloc_in_process(kb, pid, len(sc) + 64, PAGE_EXECUTE_READWRITE)
    if not sc_alloc:
        print("[-] Shellcode alloc failed"); kb.close(); return False
    _write_to_process(kb, pid, sc_alloc, bytes(sc))
    print(f"[*] Shellcode at {sc_alloc:#x}")

    # 14-byte trampoline: JMP qword ptr [rip+0] ; dq sc_alloc
    trampoline = b'\xFF\x25\x00\x00\x00\x00' + struct.pack('<Q', sc_alloc)
    cave_page = cave_addr & ~0xFFF
    kb.protect(pid, cave_page, 0x1000, PAGE_EXECUTE_READWRITE)
    _write_to_process(kb, pid, cave_addr, trampoline)
    kb.protect(pid, cave_page, 0x1000, PAGE_EXECUTE_READ)
    print(f"[*] Trampoline written to code cave -> {sc_alloc:#x}")

    # ── 12. Create thread from code cave (module address -> passes ACE check) ──
    print(f"[*] Creating thread at {cave_addr:#x} ({cave_mod} range)")
    thread_ok = kb.create_thread(pid, cave_addr, 0)
    if not thread_ok:
        print("[!] Kernel thread creation failed, trying CreateRemoteThread...")
        kernel32.OpenProcess.restype = ctypes.c_void_p
        kernel32.CreateRemoteThread.restype = ctypes.c_void_p
        kernel32.CreateRemoteThread.argtypes = [ctypes.c_void_p, ctypes.c_void_p,
                                                  ctypes.c_size_t, ctypes.c_void_p,
                                                  ctypes.c_void_p, ctypes.wintypes.DWORD,
                                                  ctypes.POINTER(ctypes.wintypes.DWORD)]
        hProc = kernel32.OpenProcess(0x1F0FFF, False, pid)
        if hProc:
            tid = ctypes.wintypes.DWORD(0)
            hThread = kernel32.CreateRemoteThread(hProc, None, 0, ctypes.c_void_p(cave_addr),
                                                    None, 0, ctypes.byref(tid))
            kernel32.CloseHandle(hProc)
            if hThread:
                kernel32.CloseHandle(hThread)
                thread_ok = True
                print(f"[+] Thread created via CRT (tid={tid.value})")
        if not thread_ok:
            print("[-] Thread creation failed"); kb.close(); return False
    else:
        print("[+] Thread created")

    # ── 13. Poll for completion ──
    def _read_flag():
        data = kb.read(pid, flag_alloc, 16)
        if data:
            return data
        kernel32.OpenProcess.restype = ctypes.c_void_p
        kernel32.ReadProcessMemory.restype = ctypes.c_bool
        kernel32.ReadProcessMemory.argtypes = [ctypes.c_void_p, ctypes.c_void_p,
                                                 ctypes.c_char_p, ctypes.c_size_t,
                                                 ctypes.POINTER(ctypes.c_size_t)]
        hProc = kernel32.OpenProcess(0x1F0FFF, False, pid)
        if not hProc:
            return None
        buf = ctypes.create_string_buffer(16)
        read_sz = ctypes.c_size_t(0)
        ok = kernel32.ReadProcessMemory(hProc, ctypes.c_void_p(flag_alloc), buf, 16,
                                          ctypes.byref(read_sz))
        kernel32.CloseHandle(hProc)
        return bytes(buf) if ok else None

    marker = r"C:\Users\Puky\Desktop\esp_dllmain.txt"
    log_file = r"C:\Users\Puky\Desktop\esp_inject.log"
    thread_alive = False
    success = False
    for i in range(100):
        time.sleep(0.2)
        flag_data = _read_flag()
        if not flag_data:
            continue
        flag_val = struct.unpack_from('<I', flag_data, 0)[0]
        if flag_val == 0xAAAA and not thread_alive:
            thread_alive = True
            print("[*] Thread is ALIVE — DllMain executing...")
        if flag_val == 1:
            print("[+] DllMain returned successfully!")
            success = True
            break
        if os.path.isfile(marker):
            print("[+] DllMain marker found!")
            success = True
            break

    if not success:
        flag_data = _read_flag()
        flag_val = struct.unpack_from('<I', flag_data, 0)[0] if flag_data else 0
        if flag_val == 0:
            print("[-] Thread NEVER ran (flag=0) — ACE killed thread")
        elif flag_val == 0xAAAA:
            print("[-] DllMain CRASHED or hung (flag=0xAAAA)")
        else:
            print(f"[-] Unknown flag: {flag_val:#x}")

    # ── 14. Restore code cave ──
    kb.protect(pid, cave_page, 0x1000, PAGE_EXECUTE_READWRITE)
    _write_to_process(kb, pid, cave_addr, cave_orig)
    kb.protect(pid, cave_page, 0x1000, PAGE_EXECUTE_READ)

    if os.path.isfile(log_file):
        print(f"[+] ESP log exists")
    if os.path.isfile(marker):
        print(f"[+] DllMain marker confirmed")

    # Cleanup
    kb.free(pid, flag_alloc)
    kb.free(pid, sc_alloc)
    kb.close()
    return success


def main():
    parser = argparse.ArgumentParser(description="Kernel-assisted DLL Injector")
    parser.add_argument("--pid", type=int, default=0)
    parser.add_argument("--dll", default="gotohack_dec.dll")
    parser.add_argument("--target", choices=["discord", "game"], default="discord")
    args = parser.parse_args()

    if args.pid:
        pid = args.pid
    elif args.target == "discord":
        pid = find_discord_pid()
        if not pid:
            print("[-] Discord not found — make sure Discord is running")
            sys.exit(1)
    else:
        pid = find_game_pid()
        if not pid:
            print("[-] Delta Force process not found")
            sys.exit(1)

    print(f"[*] Target: {args.target} (PID {pid})")
    print(f"[*] DLL: {os.path.abspath(args.dll)}")
    print(f"[*] Method: Manual map (kernel SHM)")
    print()

    if kernel_inject(pid, args.dll):
        print()
        print("[+] ESP overlay active — Discord overlay mode")
    else:
        print()
        print("[-] Injection failed")
        sys.exit(1)


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(f"[-] Error: {e}")
    input("\nPress Enter to exit...")

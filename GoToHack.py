"""GoToHack Loader — carga driver, inyecta ESP, limpia rastros.

Uso:
    GoToHack.bat              (wrapper, ejecuta esto como admin)
    python GoToHack.py        (directo)
    python GoToHack.py --skip-driver   (si el driver ya esta cargado)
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

# ── SHM protocol (must match vmread.h) ──

SHM_NAME     = "Global\\GsMonShm"
EVT_REQ      = "Global\\GsMonReq"
EVT_RESP     = "Global\\GsMonResp"
SHM_SIZE     = 0x10000
SHM_MAGIC    = 0x474F4C44
SHM_DATA_OFF = 0x100
SHM_MAX_DATA = SHM_SIZE - SHM_DATA_OFF

CMD_NONE       = 0
CMD_VM_READ    = 1
CMD_VM_BASE    = 2
CMD_VM_WRITE   = 3
CMD_VM_ALLOC   = 4
CMD_VM_FREE    = 5
CMD_VM_PROTECT = 6
CMD_VM_THREAD  = 7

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

FILE_MAP_ALL_ACCESS = 0xF001F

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


def is_admin():
    try:
        return ctypes.windll.shell32.IsUserAnAdmin()
    except Exception:
        return False


# ══════════════════════════════════════════════════════
# STEP 1: Driver loading
# ══════════════════════════════════════════════════════

def driver_already_loaded():
    hMap = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, SHM_NAME)
    if hMap:
        kernel32.CloseHandle(hMap)
        return True
    return False


def load_driver():
    base_dir = os.path.dirname(os.path.abspath(__file__))
    kdmapper = os.path.join(base_dir, "driver", "kdmapper.exe")
    vmread   = os.path.join(base_dir, "driver", "vmread.sys")

    if not os.path.isfile(kdmapper):
        print(f"[-] kdmapper.exe no encontrado en {kdmapper}")
        return False
    if not os.path.isfile(vmread):
        print(f"[-] vmread.sys no encontrado en {vmread}")
        return False

    print("[*] Cargando driver vmread...")
    try:
        result = subprocess.run(
            [kdmapper, vmread],
            capture_output=True, text=True, timeout=30
        )
        if result.returncode == 0:
            print("[+] Driver cargado OK")
            time.sleep(1)
            return True
        else:
            print(f"[-] kdmapper fallo (exit={result.returncode})")
            if result.stdout.strip():
                for line in result.stdout.strip().splitlines()[-3:]:
                    print(f"    {line}")
            return False
    except subprocess.TimeoutExpired:
        print("[-] kdmapper timeout (30s)")
        return False
    except Exception as e:
        print(f"[-] Error ejecutando kdmapper: {e}")
        return False


# ══════════════════════════════════════════════════════
# STEP 2: Find game process
# ══════════════════════════════════════════════════════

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


def wait_for_game(timeout=300):
    print("[*] Esperando Delta Force...", end="", flush=True)
    start = time.time()
    while time.time() - start < timeout:
        pid = find_game_pid()
        if pid:
            print(f" PID {pid}")
            return pid
        print(".", end="", flush=True)
        time.sleep(3)
    print(" timeout")
    return 0


# ══════════════════════════════════════════════════════
# STEP 3: Kernel bridge + injection
# ══════════════════════════════════════════════════════

class KernelBridge:
    def __init__(self):
        hMap = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, SHM_NAME)
        if not hMap:
            raise RuntimeError(f"No se puede abrir SHM (driver no cargado?)")
        self.shm_handle = hMap
        self.shm_ptr = kernel32.MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, SHM_SIZE)
        if not self.shm_ptr:
            raise RuntimeError("MapViewOfFile fallo")
        magic = ctypes.c_uint32.from_address(self.shm_ptr).value
        if magic != SHM_MAGIC:
            raise RuntimeError(f"SHM magic incorrecto: {magic:#x}")
        self.evt_req  = kernel32.OpenEventW(0x1F0003, False, EVT_REQ)
        self.evt_resp = kernel32.OpenEventW(0x1F0003, False, EVT_RESP)
        if not self.evt_req or not self.evt_resp:
            raise RuntimeError("No se pueden abrir eventos del driver")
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
            raise ValueError(f"Read demasiado grande: {size}")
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

    def close(self):
        if self.shm_ptr:
            kernel32.UnmapViewOfFile(self.shm_ptr)
        if self.shm_handle:
            kernel32.CloseHandle(self.shm_handle)
        if self.evt_req:  kernel32.CloseHandle(self.evt_req)
        if self.evt_resp: kernel32.CloseHandle(self.evt_resp)


class PE:
    def __init__(self, data: bytes):
        self.data = data
        if struct.unpack_from("<H", data, 0)[0] != 0x5A4D:
            raise ValueError("No es un PE valido")
        self.e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
        if struct.unpack_from("<I", data, self.e_lfanew)[0] != 0x00004550:
            raise ValueError("Firma NT invalida")
        fh_off = self.e_lfanew + 4
        self.num_sections = struct.unpack_from("<H", data, fh_off + 2)[0]
        self.opt_hdr_size = struct.unpack_from("<H", data, fh_off + 16)[0]
        oh_off = fh_off + 20
        if struct.unpack_from("<H", data, oh_off)[0] != 0x20B:
            raise ValueError("Solo PE32+ (x64)")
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
    x = chars & SECTION_MEM_EXECUTE
    w = chars & SECTION_MEM_WRITE
    if x and w:   return PAGE_EXECUTE_READWRITE
    if x:         return PAGE_EXECUTE_READ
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
    print(f"    Relocations: {count}")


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
                return addr, bytes(orig), mod_name.decode()
    return None, None, None


def _write_to_process(kb, pid, addr, data):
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
    written = ctypes.c_size_t(0)
    ok = kernel32.WriteProcessMemory(hProc, ctypes.c_void_p(addr),
                                       bytes(data), len(data), ctypes.byref(written))
    kernel32.CloseHandle(hProc)
    return ok


def _alloc_in_process(kb, pid, size, prot=PAGE_EXECUTE_READWRITE):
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


def _resolve_imports_local(image, pe, alloc):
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
            print(f"[!] No se pudo resolver: {dll_name}")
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
        print(f"    {dll_name:30s} -> {func_count} funciones")
        imp_off += 20
    return True


# ══════════════════════════════════════════════════════
# STEP 3b: Manual map injection
# ══════════════════════════════════════════════════════

def inject_dll(pid, dll_path):
    dll_path = os.path.abspath(dll_path)
    if not os.path.isfile(dll_path):
        print(f"[-] DLL no encontrada: {dll_path}")
        return False

    for f in [os.path.expanduser("~\\Desktop\\esp_dllmain.txt"),
              os.path.expanduser("~\\Desktop\\esp_inject.log")]:
        try: os.remove(f)
        except OSError: pass

    try:
        kb = KernelBridge()
        print("[+] Driver conectado")
    except Exception as e:
        print(f"[-] {e}")
        return False

    with open(dll_path, 'rb') as f:
        raw = f.read()
    pe = PE(raw)
    print(f"[*] PE: Size={pe.size_of_image:#x} Entry={pe.entry_rva:#x} Secciones={len(pe.sections)}")

    image_alloc = _alloc_in_process(kb, pid, pe.size_of_image, PAGE_EXECUTE_READWRITE)
    if not image_alloc:
        print("[-] Alloc fallo"); kb.close(); return False
    print(f"[+] Imagen en {image_alloc:#x}")

    image = bytearray(pe.size_of_image)
    image[:pe.size_of_hdrs] = raw[:pe.size_of_hdrs]
    for sec in pe.sections:
        copy_sz = min(sec['raw_size'], sec['vsize'])
        if copy_sz > 0 and sec['raw_ptr'] > 0:
            image[sec['vrva']:sec['vrva'] + copy_sz] = raw[sec['raw_ptr']:sec['raw_ptr'] + copy_sz]

    delta = image_alloc - pe.image_base
    _process_relocations(image, pe, delta)

    print("[*] Resolviendo imports...")
    if not _resolve_imports_local(image, pe, image_alloc):
        print("[-] Imports fallaron"); kb.close(); return False

    print("[*] Escribiendo imagen...")
    if not _write_to_process(kb, pid, image_alloc, bytes(image)):
        print("[-] Write fallo"); kb.close(); return False
    print(f"[+] Imagen escrita ({len(image)} bytes)")

    for sec in pe.sections:
        kb.protect(pid, image_alloc + sec['vrva'], sec['vsize'], _section_prot(sec['chars']))

    cave_addr, cave_orig, cave_mod = _find_code_cave(16)
    if not cave_addr:
        print("[-] No se encontro code cave"); kb.close(); return False
    print(f"[+] Code cave en {cave_mod}")

    flag_alloc = _alloc_in_process(kb, pid, 16, PAGE_READWRITE)
    if not flag_alloc:
        print("[-] Flag alloc fallo"); kb.close(); return False
    _write_to_process(kb, pid, flag_alloc, b'\x00' * 16)

    entry_addr = image_alloc + pe.entry_rva
    kernel32.GetModuleHandleA.restype = ctypes.c_void_p
    kernel32.GetProcAddress.restype = ctypes.c_void_p
    kernel32.GetProcAddress.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    ntdll_mod = kernel32.GetModuleHandleA(b"ntdll.dll")
    rtl_add_ft = kernel32.GetProcAddress(ntdll_mod, b"RtlAddFunctionTable") if ntdll_mod else 0

    sc = bytearray()
    sc += b'\x48\x83\xEC\x28'
    sc += b'\x48\xB8' + struct.pack('<Q', flag_alloc)
    sc += b'\xC7\x00\xAA\xAA\x00\x00'

    if pe.except_rva and pe.except_size and rtl_add_ft:
        pdata_addr = image_alloc + pe.except_rva
        num_funcs = pe.except_size // 12
        sc += b'\x48\xB9' + struct.pack('<Q', pdata_addr)
        sc += b'\xBA' + struct.pack('<I', num_funcs)
        sc += b'\x49\xB8' + struct.pack('<Q', image_alloc)
        sc += b'\x48\xB8' + struct.pack('<Q', rtl_add_ft)
        sc += b'\xFF\xD0'

    sc += b'\x48\xB9' + struct.pack('<Q', image_alloc)
    sc += b'\x48\xC7\xC2\x01\x00\x00\x00'
    sc += b'\x4D\x31\xC0'
    sc += b'\x48\xB8' + struct.pack('<Q', entry_addr)
    sc += b'\xFF\xD0'

    sc += b'\x48\xB8' + struct.pack('<Q', flag_alloc)
    sc += b'\xC7\x00\x01\x00\x00\x00'
    sc += b'\x48\x83\xC4\x28'
    sc += b'\xC3'

    sc_alloc = _alloc_in_process(kb, pid, len(sc) + 64, PAGE_EXECUTE_READWRITE)
    if not sc_alloc:
        print("[-] Shellcode alloc fallo"); kb.close(); return False
    _write_to_process(kb, pid, sc_alloc, bytes(sc))

    trampoline = b'\xFF\x25\x00\x00\x00\x00' + struct.pack('<Q', sc_alloc)
    cave_page = cave_addr & ~0xFFF
    kb.protect(pid, cave_page, 0x1000, PAGE_EXECUTE_READWRITE)
    _write_to_process(kb, pid, cave_addr, trampoline)
    kb.protect(pid, cave_page, 0x1000, PAGE_EXECUTE_READ)

    print(f"[*] Creando thread...")
    thread_ok = kb.create_thread(pid, cave_addr, 0)
    if not thread_ok:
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
        if not thread_ok:
            print("[-] Thread creation fallo"); kb.close(); return False
    print("[+] Thread creado")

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

    log_file = os.path.expanduser("~\\Desktop\\esp_inject.log")
    success = False
    for i in range(100):
        time.sleep(0.2)
        flag_data = _read_flag()
        if not flag_data:
            continue
        flag_val = struct.unpack_from('<I', flag_data, 0)[0]
        if flag_val == 1:
            print("[+] DllMain retorno OK")
            success = True
            break
        if os.path.isfile(log_file):
            success = True
            break

    if not success:
        flag_data = _read_flag()
        flag_val = struct.unpack_from('<I', flag_data, 0)[0] if flag_data else 0
        if flag_val == 0:
            print("[-] Thread nunca ejecuto (ACE lo mato?)")
        elif flag_val == 0xAAAA:
            print("[-] DllMain crasheo o colgo")
        else:
            print(f"[-] Flag desconocido: {flag_val:#x}")

    kb.protect(pid, cave_page, 0x1000, PAGE_EXECUTE_READWRITE)
    _write_to_process(kb, pid, cave_addr, cave_orig)
    kb.protect(pid, cave_page, 0x1000, PAGE_EXECUTE_READ)

    kb.free(pid, flag_alloc)
    kb.free(pid, sc_alloc)
    kb.close()
    return success


# ══════════════════════════════════════════════════════
# MAIN
# ══════════════════════════════════════════════════════

def main():
    parser = argparse.ArgumentParser(description="GoToHack Loader")
    parser.add_argument("--skip-driver", action="store_true", help="No cargar driver (ya esta cargado)")
    parser.add_argument("--dll", default=None, help="DLL custom (default: gotohack.dll o esp_inject.dll)")
    parser.add_argument("--pid", type=int, default=0, help="PID del juego (default: auto-detect)")
    parser.add_argument("--no-wait", action="store_true", help="No esperar al juego, fallar si no esta")
    args = parser.parse_args()

    print()
    print("  ╔═══════════════════════════════════╗")
    print("  ║         GoToHack Loader           ║")
    print("  ╚═══════════════════════════════════╝")
    print()

    if not is_admin():
        print("[-] Necesitas ejecutar como ADMINISTRADOR")
        print("    Click derecho -> Ejecutar como administrador")
        input("\nPresiona Enter para salir...")
        sys.exit(1)

    # ── 1. Driver ──
    if not args.skip_driver:
        if driver_already_loaded():
            print("[+] Driver ya esta cargado")
        else:
            if not load_driver():
                input("\nPresiona Enter para salir...")
                sys.exit(1)
    else:
        print("[*] Saltando carga de driver (--skip-driver)")

    if not driver_already_loaded():
        print("[-] Driver no disponible despues de cargar")
        input("\nPresiona Enter para salir...")
        sys.exit(1)

    # ── 2. Find game ──
    if args.pid:
        pid = args.pid
        print(f"[*] Usando PID manual: {pid}")
    else:
        pid = find_game_pid()
        if not pid:
            if args.no_wait:
                print("[-] Delta Force no encontrado")
                input("\nPresiona Enter para salir...")
                sys.exit(1)
            pid = wait_for_game()
            if not pid:
                print("[-] Delta Force no aparecio (timeout)")
                input("\nPresiona Enter para salir...")
                sys.exit(1)
        else:
            print(f"[+] Delta Force encontrado: PID {pid}")

    # ── 3. Find DLL ──
    base_dir = os.path.dirname(os.path.abspath(__file__))
    if args.dll:
        dll_path = args.dll
    else:
        for name in ["gotohack.dll", "esp_inject.dll"]:
            candidate = os.path.join(base_dir, name)
            if os.path.isfile(candidate):
                dll_path = candidate
                break
        else:
            print("[-] No se encontro gotohack.dll ni esp_inject.dll")
            print("    Ejecuta build.bat primero para compilar")
            input("\nPresiona Enter para salir...")
            sys.exit(1)

    print(f"[*] DLL: {os.path.basename(dll_path)}")
    print()

    # ── 4. Inject ──
    if inject_dll(pid, dll_path):
        print()
        print("[+] GoToHack activo!")
        log_file = os.path.expanduser("~\\Desktop\\esp_inject.log")
        if os.path.isfile(log_file):
            print(f"[+] Log: {log_file}")
    else:
        print()
        print("[-] Inyeccion fallo")

    input("\nPresiona Enter para salir...")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\n[*] Cancelado")
    except Exception as e:
        print(f"\n[-] Error: {e}")
        import traceback
        traceback.print_exc()
        input("\nPresiona Enter para salir...")

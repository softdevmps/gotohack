"""Analyze esp_inject.dll PE for TLS, security cookie, CFG, and other features
that could cause crashes in manually mapped DLLs."""
import struct
import sys
import os

def main():
    dll = os.path.join(os.path.dirname(os.path.abspath(__file__)), "esp_inject.dll")
    with open(dll, 'rb') as f:
        data = f.read()

    print(f"DLL: {dll} ({len(data)} bytes)")

    # DOS header
    e_lfanew = struct.unpack_from('<I', data, 0x3C)[0]
    print(f"PE header at: {e_lfanew:#x}")

    # File header
    fh = e_lfanew + 4
    machine = struct.unpack_from('<H', data, fh)[0]
    num_sections = struct.unpack_from('<H', data, fh + 2)[0]
    characteristics = struct.unpack_from('<H', data, fh + 18)[0]
    print(f"Machine: {machine:#x} ({'x64' if machine == 0x8664 else 'x86' if machine == 0x14C else '?'})")
    print(f"Sections: {num_sections}")
    print(f"Characteristics: {characteristics:#x}")
    if characteristics & 0x2000: print("  -> DLL")
    if characteristics & 0x0020: print("  -> LARGE_ADDRESS_AWARE")

    # Optional header
    oh = fh + 20
    oh_magic = struct.unpack_from('<H', data, oh)[0]
    print(f"\nOptional header magic: {oh_magic:#x} ({'PE32+' if oh_magic == 0x20B else 'PE32'})")

    entry_rva = struct.unpack_from('<I', data, oh + 16)[0]
    image_base = struct.unpack_from('<Q', data, oh + 24)[0]
    size_of_image = struct.unpack_from('<I', data, oh + 56)[0]
    dll_chars = struct.unpack_from('<H', data, oh + 70)[0]
    num_dd = struct.unpack_from('<I', data, oh + 108)[0]

    print(f"Entry RVA: {entry_rva:#x}")
    print(f"ImageBase: {image_base:#x}")
    print(f"SizeOfImage: {size_of_image:#x}")
    print(f"DllCharacteristics: {dll_chars:#x}")
    if dll_chars & 0x0020: print("  -> HIGH_ENTROPY_VA")
    if dll_chars & 0x0040: print("  -> DYNAMIC_BASE (ASLR)")
    if dll_chars & 0x0100: print("  -> NX_COMPAT (DEP)")
    if dll_chars & 0x0400: print("  -> NO_SEH")
    if dll_chars & 0x4000: print("  -> GUARD_CF (Control Flow Guard!)")
    print(f"Data directories: {num_dd}")

    # Data directories
    dd_off = oh + 112
    DD_NAMES = {
        0: "Export", 1: "Import", 2: "Resource", 3: "Exception",
        4: "Security", 5: "BaseReloc", 6: "Debug", 7: "Architecture",
        8: "GlobalPtr", 9: "TLS", 10: "LoadConfig", 11: "BoundImport",
        12: "IAT", 13: "DelayImport", 14: "CLR", 15: "Reserved"
    }

    print(f"\n{'Directory':<15} {'RVA':>10} {'Size':>10}")
    print("-" * 37)
    critical_findings = []
    for i in range(min(num_dd, 16)):
        rva = struct.unpack_from('<I', data, dd_off + i * 8)[0]
        size = struct.unpack_from('<I', data, dd_off + i * 8 + 4)[0]
        name = DD_NAMES.get(i, f"Dir{i}")
        if rva or size:
            print(f"{name:<15} {rva:#10x} {size:#10x}")
            if i == 9 and rva:
                critical_findings.append("TLS DIRECTORY EXISTS — manual mapping may not initialize TLS!")
            if i == 10 and rva:
                critical_findings.append(f"LoadConfig at RVA {rva:#x}")

    # Check TLS directory in detail
    tls_rva = struct.unpack_from('<I', data, dd_off + 9 * 8)[0]
    tls_size = struct.unpack_from('<I', data, dd_off + 9 * 8 + 4)[0]
    if tls_rva:
        print(f"\n=== TLS DIRECTORY (CRITICAL!) ===")
        # Find file offset for this RVA
        tls_fo = rva_to_fo(data, e_lfanew, tls_rva)
        if tls_fo:
            tls_start = struct.unpack_from('<Q', data, tls_fo)[0]
            tls_end = struct.unpack_from('<Q', data, tls_fo + 8)[0]
            tls_index = struct.unpack_from('<Q', data, tls_fo + 16)[0]
            tls_callbacks = struct.unpack_from('<Q', data, tls_fo + 24)[0]
            print(f"  StartAddressOfRawData: {tls_start:#x}")
            print(f"  EndAddressOfRawData:   {tls_end:#x}")
            print(f"  AddressOfIndex:        {tls_index:#x}")
            print(f"  AddressOfCallBacks:    {tls_callbacks:#x}")
            print(f"  TLS data size:         {tls_end - tls_start} bytes")
            if tls_callbacks:
                print("  ** HAS TLS CALLBACKS — these won't fire for manual map! **")
    else:
        print(f"\n[+] No TLS directory — TLS is not the issue")

    # Check Load Config
    lc_rva = struct.unpack_from('<I', data, dd_off + 10 * 8)[0]
    lc_size = struct.unpack_from('<I', data, dd_off + 10 * 8 + 4)[0]
    if lc_rva:
        print(f"\n=== LOAD CONFIG ===")
        lc_fo = rva_to_fo(data, e_lfanew, lc_rva)
        if lc_fo:
            lc_struct_size = struct.unpack_from('<I', data, lc_fo)[0]
            print(f"  Structure size: {lc_struct_size:#x}")
            if lc_struct_size >= 0x70:
                security_cookie = struct.unpack_from('<Q', data, lc_fo + 0x58)[0]
                print(f"  SecurityCookie VA: {security_cookie:#x}")
                if security_cookie:
                    cookie_rva = security_cookie - image_base
                    print(f"  SecurityCookie RVA: {cookie_rva:#x}")
                    critical_findings.append(f"Has security cookie at RVA {cookie_rva:#x}")
            if lc_struct_size >= 0x94:
                guard_cf_check = struct.unpack_from('<Q', data, lc_fo + 0x70)[0]
                guard_cf_dispatch = struct.unpack_from('<Q', data, lc_fo + 0x78)[0]
                guard_cf_table = struct.unpack_from('<Q', data, lc_fo + 0x80)[0]
                guard_cf_count = struct.unpack_from('<Q', data, lc_fo + 0x88)[0]
                guard_flags = struct.unpack_from('<I', data, lc_fo + 0x90)[0]
                print(f"  GuardCFCheckFunction:    {guard_cf_check:#x}")
                print(f"  GuardCFDispatchFunction: {guard_cf_dispatch:#x}")
                print(f"  GuardCFFunctionTable:    {guard_cf_table:#x}")
                print(f"  GuardCFFunctionCount:    {guard_cf_count}")
                print(f"  GuardFlags:              {guard_flags:#x}")
                if guard_flags & 0x100:
                    critical_findings.append("CF_INSTRUMENTED — CFG is active!")
                if guard_flags & 0x200:
                    critical_findings.append("CFW_INSTRUMENTED")
                if guard_flags & 0x400:
                    critical_findings.append("CF_FUNCTION_TABLE_PRESENT")
                if guard_cf_check:
                    cf_check_rva = guard_cf_check - image_base
                    print(f"  CFG check function RVA: {cf_check_rva:#x}")
                    critical_findings.append(f"CFG CHECK at RVA {cf_check_rva:#x} — indirect calls go through CFG validation!")

    # Sections
    print(f"\n=== SECTIONS ===")
    sec_off = oh + struct.unpack_from('<H', data, fh + 16)[0]
    for i in range(num_sections):
        s = sec_off + i * 40
        name = data[s:s+8].rstrip(b'\x00').decode('ascii', errors='replace')
        vsize = struct.unpack_from('<I', data, s + 8)[0]
        vrva = struct.unpack_from('<I', data, s + 12)[0]
        raw_size = struct.unpack_from('<I', data, s + 16)[0]
        chars = struct.unpack_from('<I', data, s + 36)[0]
        flags = []
        if chars & 0x20000000: flags.append("EXEC")
        if chars & 0x40000000: flags.append("READ")
        if chars & 0x80000000: flags.append("WRITE")
        print(f"  {name:8s} RVA={vrva:#08x} VSize={vsize:#08x} Raw={raw_size:#08x} {' '.join(flags)}")

    # Summary
    print(f"\n{'='*50}")
    print("CRITICAL FINDINGS:")
    print('='*50)
    if critical_findings:
        for f in critical_findings:
            print(f"  [!] {f}")
    else:
        print("  None found — crash cause may be in CRT init")

    # Check for _DllMainCRTStartup at entry point
    entry_fo = rva_to_fo(data, e_lfanew, entry_rva)
    if entry_fo:
        entry_bytes = data[entry_fo:entry_fo+32]
        print(f"\nEntry point bytes ({entry_rva:#x}):")
        print(f"  {entry_bytes.hex()}")
        # Typical MSVC _DllMainCRTStartup starts with: 48 89 5C 24 or 40 53 48 83 EC
        if entry_bytes[:4] == b'\x48\x89\x5c\x24':
            print("  Looks like standard MSVC _DllMainCRTStartup")
        elif entry_bytes[:2] == b'\x40\x53':
            print("  Looks like MSVC function prologue (push rbx)")


def rva_to_fo(data, e_lfanew, rva):
    """Convert RVA to file offset."""
    fh = e_lfanew + 4
    num_sec = struct.unpack_from('<H', data, fh + 2)[0]
    opt_sz = struct.unpack_from('<H', data, fh + 16)[0]
    sec_off = fh + 20 + opt_sz
    for i in range(num_sec):
        s = sec_off + i * 40
        vrva = struct.unpack_from('<I', data, s + 12)[0]
        vsize = struct.unpack_from('<I', data, s + 8)[0]
        raw_ptr = struct.unpack_from('<I', data, s + 20)[0]
        if vrva <= rva < vrva + vsize:
            return raw_ptr + (rva - vrva)
    return None


if __name__ == "__main__":
    main()

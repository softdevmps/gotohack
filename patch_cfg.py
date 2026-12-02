"""Patch esp_inject.dll to disable CFG (Control Flow Guard).
CFG causes crashes in manually mapped DLLs because the module isn't registered
with the CFG system, so indirect calls through __guard_check_icall_fptr fail.

Fix: replace the CFG check function pointer with a pointer to a RET instruction."""
import struct
import os
import sys

def rva_to_fo(data, e_lfanew, rva):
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

def main():
    dll_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "esp_inject.dll")
    with open(dll_path, 'rb') as f:
        data = bytearray(f.read())

    e_lfanew = struct.unpack_from('<I', data, 0x3C)[0]
    oh = e_lfanew + 4 + 20
    image_base = struct.unpack_from('<Q', data, oh + 24)[0]
    dd_off = oh + 112

    # Read LoadConfig
    lc_rva = struct.unpack_from('<I', data, dd_off + 10 * 8)[0]
    lc_fo = rva_to_fo(data, e_lfanew, lc_rva)

    # Read GuardCFCheckFunction pointer location
    guard_cf_check_va = struct.unpack_from('<Q', data, lc_fo + 0x70)[0]
    guard_cf_dispatch_va = struct.unpack_from('<Q', data, lc_fo + 0x78)[0]
    guard_flags = struct.unpack_from('<I', data, lc_fo + 0x90)[0]

    cf_check_rva = guard_cf_check_va - image_base
    cf_dispatch_rva = guard_cf_dispatch_va - image_base if guard_cf_dispatch_va else 0

    print(f"[*] ImageBase: {image_base:#x}")
    print(f"[*] GuardCFCheckFunction ptr at RVA: {cf_check_rva:#x}")
    if cf_dispatch_rva:
        print(f"[*] GuardCFDispatchFunction ptr at RVA: {cf_dispatch_rva:#x}")
    print(f"[*] GuardFlags: {guard_flags:#x}")

    # Read what the CFG check pointer currently points to
    cf_check_fo = rva_to_fo(data, e_lfanew, cf_check_rva)
    current_target_va = struct.unpack_from('<Q', data, cf_check_fo)[0]
    current_target_rva = current_target_va - image_base
    print(f"[*] CFG check ptr value: {current_target_va:#x} (RVA {current_target_rva:#x})")

    # Check if the target is a RET instruction
    target_fo = rva_to_fo(data, e_lfanew, current_target_rva)
    if target_fo:
        target_byte = data[target_fo]
        print(f"[*] Byte at target: {target_byte:#x} ({'RET - already OK!' if target_byte == 0xC3 else 'NOT ret'})")
    else:
        print(f"[*] Target RVA {current_target_rva:#x} not in any section!")

    # Also check dispatch pointer
    if cf_dispatch_rva:
        cf_disp_fo = rva_to_fo(data, e_lfanew, cf_dispatch_rva)
        disp_target_va = struct.unpack_from('<Q', data, cf_disp_fo)[0]
        disp_target_rva = disp_target_va - image_base
        print(f"[*] CFG dispatch ptr value: {disp_target_va:#x} (RVA {disp_target_rva:#x})")
        disp_fo = rva_to_fo(data, e_lfanew, disp_target_rva)
        if disp_fo:
            print(f"[*] Dispatch target bytes: {data[disp_fo:disp_fo+8].hex()}")

    # === PATCH 1: Find RET and JMP RAX stubs in .text ===
    text_rva = 0x1000
    text_fo = rva_to_fo(data, e_lfanew, text_rva)
    text_size = struct.unpack_from('<I', data, e_lfanew + 4 + 20 + struct.unpack_from('<H', data, e_lfanew + 4 + 16)[0] + 8)[0]
    scan_end = text_fo + min(text_size, 0x36a00)

    ret_fo = None
    jmp_rax_fo = None
    for i in range(text_fo, scan_end):
        if ret_fo is None and data[i] == 0xC3:
            ret_fo = i
        if jmp_rax_fo is None and i + 1 < scan_end and data[i] == 0xFF and data[i+1] == 0xE0:
            jmp_rax_fo = i
        if ret_fo is not None and jmp_rax_fo is not None:
            break

    if not ret_fo:
        print("[-] Cannot find a RET instruction in .text!")
        sys.exit(1)

    ret_rva = text_rva + (ret_fo - text_fo)
    ret_va = image_base + ret_rva
    print(f"\n[+] Found RET at RVA {ret_rva:#x}, VA {ret_va:#x}")

    jmp_rax_va = None
    if jmp_rax_fo:
        jmp_rax_rva = text_rva + (jmp_rax_fo - text_fo)
        jmp_rax_va = image_base + jmp_rax_rva
        print(f"[+] Found JMP RAX at RVA {jmp_rax_rva:#x}, VA {jmp_rax_va:#x}")

    patches = 0

    # Patch CFG check pointer -> RET (no-op validation)
    print(f"[*] Patching CFG check ptr: {current_target_va:#x} -> {ret_va:#x}")
    struct.pack_into('<Q', data, cf_check_fo, ret_va)
    patches += 1

    # Patch CFG dispatch pointer -> JMP RAX (no-op dispatch, jumps to target in RAX)
    if cf_dispatch_rva:
        cf_disp_fo = rva_to_fo(data, e_lfanew, cf_dispatch_rva)
        disp_target_va = struct.unpack_from('<Q', data, cf_disp_fo)[0]
        disp_target_rva = disp_target_va - image_base
        disp_fo = rva_to_fo(data, e_lfanew, disp_target_rva)
        if disp_fo and data[disp_fo] == 0xFF and data[disp_fo+1] == 0xE0:
            print(f"[+] CFG dispatch already points to JMP RAX — no patch needed")
        elif jmp_rax_va:
            print(f"[*] Patching CFG dispatch ptr: {disp_target_va:#x} -> {jmp_rax_va:#x}")
            struct.pack_into('<Q', data, cf_disp_fo, jmp_rax_va)
            patches += 1
        else:
            print(f"[!] No JMP RAX found — leaving dispatch as-is")

    # === PATCH 2: Clear GuardFlags to remove CF_INSTRUMENTED ===
    new_flags = guard_flags & ~0x700
    print(f"[*] Patching GuardFlags: {guard_flags:#x} -> {new_flags:#x}")
    struct.pack_into('<I', data, lc_fo + 0x90, new_flags)
    patches += 1

    # Write patched DLL
    with open(dll_path, 'wb') as f:
        f.write(data)

    print(f"\n[+] Applied {patches} patches to {dll_path}")
    print("[+] CFG has been disabled — try injecting again!")

if __name__ == "__main__":
    main()

"""Binary-patch esp_inject.dll to redirect log paths from Puky to a local directory."""
import os
import shutil
import sys

DLL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "esp_inject.dll")
BACKUP = DLL + ".bak"

LOG_DIR = r"C:\t"

REPLACEMENTS = [
    (
        b"C:\\Users\\Puky\\Desktop\\esp_inject.log",
        (LOG_DIR + "\\esp_inject.log").encode("ascii"),
    ),
    (
        b"C:\\Users\\Puky\\Desktop\\esp_dllmain.txt",
        (LOG_DIR + "\\esp_dllmain.txt").encode("ascii"),
    ),
    (
        b"C:\\Users\\Puky\\Desktop\\DriverOrchestrator\\df\\LoaderV2\\injectable\\esp_config.ini",
        (LOG_DIR + "\\esp_config.ini").encode("ascii"),
    ),
]

def main():
    if not os.path.isfile(DLL):
        print(f"[-] DLL not found: {DLL}")
        sys.exit(1)

    # Backup
    if not os.path.isfile(BACKUP):
        shutil.copy2(DLL, BACKUP)
        print(f"[+] Backup: {BACKUP}")
    else:
        print(f"[*] Backup already exists")

    data = bytearray(open(DLL, "rb").read())
    patched = 0

    for old, new in REPLACEMENTS:
        idx = data.find(old)
        if idx < 0:
            print(f"[-] NOT FOUND: {old.decode()}")
            continue

        if len(new) > len(old):
            print(f"[-] New path too long: {new.decode()} ({len(new)} > {len(old)})")
            continue

        # Replace with new path + null terminator, leaving rest untouched
        # The null terminator cuts the string short; bytes after it are part of
        # the next string or padding and are reached by their own pointers.
        for i, b in enumerate(new):
            data[idx + i] = b
        data[idx + len(new)] = 0  # null terminator
        patched += 1
        print(f"[+] Patched at offset {idx}: {old.decode()}")
        print(f"         -> {new.decode()}")

    if patched == 0:
        print("[-] Nothing patched!")
        sys.exit(1)

    open(DLL, "wb").write(data)
    print(f"\n[+] DLL patched ({patched} strings), saved to {DLL}")

    # Create log directory
    os.makedirs(LOG_DIR, exist_ok=True)
    print(f"[+] Created directory: {LOG_DIR}")

if __name__ == "__main__":
    main()

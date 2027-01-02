#!/usr/bin/env python3
"""
interactive_demo.py - Interactive University Demo for Smart Virtual Device Driver (SVD)

Communicates directly with the real /dev/mini character device using Linux
system calls (os.open, os.read, os.write, os.lseek, fcntl.ioctl, os.close).

How to run (requires root permissions for /dev/mini):
    sudo python3 demo/interactive_demo.py
"""

import fcntl
import os
import struct
import sys

DEVICE_PATH = "/dev/mini"

# ---------------------------------------------------------------------------
# Linux x86_64 IOCTL encoding (matches <asm-generic/ioctl.h> & include/mini_ioctl.h)
# ---------------------------------------------------------------------------
_IOC_NRBITS = 8
_IOC_TYPEBITS = 8
_IOC_SIZEBITS = 14

_IOC_NRSHIFT = 0
_IOC_TYPESHIFT = _IOC_NRSHIFT + _IOC_NRBITS       # 8
_IOC_SIZESHIFT = _IOC_TYPESHIFT + _IOC_TYPEBITS   # 16
_IOC_DIRSHIFT = _IOC_SIZESHIFT + _IOC_SIZEBITS    # 30

_IOC_NONE = 0
_IOC_READ = 2


def _ioc(direction: int, magic: str, nr: int, size: int) -> int:
    return (
        (direction << _IOC_DIRSHIFT)
        | (size << _IOC_SIZESHIFT)
        | (ord(magic) << _IOC_TYPESHIFT)
        | (nr << _IOC_NRSHIFT)
    )


def _io(magic: str, nr: int) -> int:
    return _ioc(_IOC_NONE, magic, nr, 0)


def _ior(magic: str, nr: int, size: int) -> int:
    return _ioc(_IOC_READ, magic, nr, size)


# Struct formats matching include/mini_ioctl.h
U32_STRUCT = struct.Struct("=I")      # __u32 (4 bytes)
STATS_STRUCT = struct.Struct("=4Q")   # 4 x __u64 (32 bytes)

# IOCTL commands from include/mini_ioctl.h
MINI_IOCTL_MAGIC = "M"
MINI_IOCTL_CLEAR = _io(MINI_IOCTL_MAGIC, 0)
MINI_IOCTL_GET_SIZE = _ior(MINI_IOCTL_MAGIC, 1, U32_STRUCT.size)
MINI_IOCTL_GET_CAPACITY = _ior(MINI_IOCTL_MAGIC, 2, U32_STRUCT.size)
MINI_IOCTL_GET_STATS = _ior(MINI_IOCTL_MAGIC, 3, STATS_STRUCT.size)


def ioctl_get_u32(fd: int, cmd: int) -> int:
    buf = bytearray(U32_STRUCT.size)
    fcntl.ioctl(fd, cmd, buf, True)
    (value,) = U32_STRUCT.unpack(buf)
    return value


def ioctl_get_stats(fd: int) -> tuple[int, int, int, int]:
    buf = bytearray(STATS_STRUCT.size)
    fcntl.ioctl(fd, MINI_IOCTL_GET_STATS, buf, True)
    return STATS_STRUCT.unpack(buf)


def handle_write(fd: int) -> None:
    cur_pos = os.lseek(fd, 0, os.SEEK_CUR)
    print(f"\n[Write] Current file offset is {cur_pos}.")
    message = input("Enter message to write to /dev/mini: ")
    payload = message.encode("utf-8")

    try:
        written = os.write(fd, payload)
        new_pos = os.lseek(fd, 0, os.SEEK_CUR)
        print(f"-> os.write() wrote {written} byte(s) into kernel buffer.")
        print(f"-> New file offset: {new_pos}")
    except OSError as exc:
        print(f"-> Write failed: {exc}")


def handle_read(fd: int) -> None:
    cur_pos = os.lseek(fd, 0, os.SEEK_CUR)
    capacity = ioctl_get_u32(fd, MINI_IOCTL_GET_CAPACITY)
    print(f"\n[Read] Reading from current file offset {cur_pos} (up to {capacity} bytes)...")

    try:
        data = os.read(fd, capacity)
        new_pos = os.lseek(fd, 0, os.SEEK_CUR)
        if not data:
            print("-> os.read() returned 0 bytes (EOF - end of stored data).")
            print("   Tip: Use Option 3 (Seek) with SEEK_SET = 0 to read from the beginning.")
            return

        text = data.decode("utf-8", errors="replace")
        print(f"-> os.read() returned {len(data)} byte(s).")
        print(f"-> Text view : {text!r}")
        print(f"-> Raw bytes : {data!r}")
        print(f"-> New file offset: {new_pos}")
    except OSError as exc:
        print(f"-> Read failed: {exc}")


def handle_seek(fd: int) -> None:
    print("\n[Seek] Choose reference point (whence):")
    print("  1. SEEK_SET (from beginning of buffer)")
    print("  2. SEEK_CUR (relative to current offset)")
    print("  3. SEEK_END (relative to end of stored data)")
    choice = input("Select whence [1-3]: ").strip()

    whence_map = {
        "1": ("SEEK_SET", os.SEEK_SET),
        "2": ("SEEK_CUR", os.SEEK_CUR),
        "3": ("SEEK_END", os.SEEK_END),
    }
    if choice not in whence_map:
        print("-> Invalid selection.")
        return

    whence_name, whence = whence_map[choice]
    raw_offset = input(f"Enter byte offset for {whence_name}: ").strip()
    try:
        offset = int(raw_offset, 10)
    except ValueError:
        print("-> Invalid integer offset.")
        return

    try:
        new_pos = os.lseek(fd, offset, whence)
        print(f"-> os.lseek({offset}, {whence_name}) succeeded.")
        print(f"-> Resulting file offset: {new_pos}")
    except OSError as exc:
        print(f"-> Seek failed ({whence_name}, offset={offset}): {exc}")


def handle_buffer_info(fd: int) -> None:
    print("\n[Buffer Info] Querying kernel driver via IOCTL...")
    try:
        used = ioctl_get_u32(fd, MINI_IOCTL_GET_SIZE)
        capacity = ioctl_get_u32(fd, MINI_IOCTL_GET_CAPACITY)
        cur_pos = os.lseek(fd, 0, os.SEEK_CUR)
        print(f"-> Used space     : {used} byte(s)  (MINI_IOCTL_GET_SIZE)")
        print(f"-> Total capacity : {capacity} byte(s)  (MINI_IOCTL_GET_CAPACITY)")
        print(f"-> Free space     : {max(0, capacity - used)} byte(s)")
        print(f"-> Current offset : {cur_pos}")
    except OSError as exc:
        print(f"-> IOCTL failed: {exc}")


def handle_stats(fd: int) -> None:
    print("\n[Statistics] Querying usage counters via MINI_IOCTL_GET_STATS...")
    try:
        total_reads, total_writes, bytes_read, bytes_written = ioctl_get_stats(fd)
        print(f"-> Total reads   : {total_reads}")
        print(f"-> Total writes  : {total_writes}")
        print(f"-> Bytes read    : {bytes_read}")
        print(f"-> Bytes written : {bytes_written}")
    except OSError as exc:
        print(f"-> IOCTL GET_STATS failed: {exc}")


def handle_clear(fd: int) -> None:
    print("\n[Clear] Clearing kernel buffer via MINI_IOCTL_CLEAR...")
    try:
        fcntl.ioctl(fd, MINI_IOCTL_CLEAR)
        size = ioctl_get_u32(fd, MINI_IOCTL_GET_SIZE)
        cur_pos = os.lseek(fd, 0, os.SEEK_CUR)
        print("-> MINI_IOCTL_CLEAR completed.")
        print(f"-> Verified used space = {size} byte(s), file offset = {cur_pos}.")
        if size == 0:
            print("-> Confirmed: buffer is empty.")
        else:
            print("-> Warning: buffer size is non-zero after clear!")
    except OSError as exc:
        print(f"-> IOCTL CLEAR failed: {exc}")


def print_menu() -> None:
    print("\n" + "=" * 56)
    print("  Smart Virtual Device Driver (SVD) - Interactive Demo")
    print("=" * 56)
    print("  1. Write data to device")
    print("  2. Read data from device")
    print("  3. Seek device position")
    print("  4. Get buffer information")
    print("  5. Display device statistics")
    print("  6. Clear device")
    print("  7. Exit")
    print("-" * 56)


def main() -> int:
    print(f"Opening {DEVICE_PATH} with O_RDWR...")
    try:
        fd = os.open(DEVICE_PATH, os.O_RDWR)
    except FileNotFoundError:
        print(f"Error: {DEVICE_PATH} not found.")
        print("Make sure mini_driver.ko is loaded (e.g. sudo insmod mini_driver.ko).")
        return 1
    except PermissionError:
        print(f"Error: Permission denied opening {DEVICE_PATH}.")
        print("Run this demo with sudo:")
        print("    sudo python3 demo/interactive_demo.py")
        return 1
    except OSError as exc:
        print(f"Error opening {DEVICE_PATH}: {exc}")
        return 1

    print(f"Connected to {DEVICE_PATH} (fd={fd}).")

    try:
        while True:
            print_menu()
            try:
                choice = input("Choose an option [1-7]: ").strip()
            except EOFError:
                print("\nEOF received. Exiting...")
                break

            if choice == "1":
                handle_write(fd)
            elif choice == "2":
                handle_read(fd)
            elif choice == "3":
                handle_seek(fd)
            elif choice == "4":
                handle_buffer_info(fd)
            elif choice == "5":
                handle_stats(fd)
            elif choice == "6":
                handle_clear(fd)
            elif choice == "7":
                print("\nClosing /dev/mini and exiting...")
                break
            else:
                print("-> Please enter a valid option from 1 to 7.")
    except KeyboardInterrupt:
        print("\nInterrupted. Closing /dev/mini...")
    finally:
        os.close(fd)
        print("Device file descriptor closed.")

    return 0


if __name__ == "__main__":
    sys.exit(main())

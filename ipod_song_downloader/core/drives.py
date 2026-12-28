"""Removable drive detection, music folder helpers and safe eject (Windows)."""
from __future__ import annotations

import ctypes
import logging
import os
import shutil
import subprocess
from dataclasses import dataclass
from pathlib import Path

log = logging.getLogger(__name__)

MUSIC_FOLDER = "music"
IPOD_FOLDER = "ipod"
DRIVE_REMOVABLE = 2


@dataclass
class DriveInfo:
    letter: str            # "E:"
    label: str
    total: int             # bytes
    free: int              # bytes
    fstype: str
    root: Path

    @property
    def display(self) -> str:
        label = f" ({self.label})" if self.label else ""
        return f"{self.letter}{label}  {fmt_size(self.free)} free / {fmt_size(self.total)}"


def fmt_size(n: int) -> str:
    value = float(max(0, n))
    for unit in ("B", "KB", "MB", "GB", "TB"):
        if value < 1024 or unit == "TB":
            return f"{value:.0f} {unit}" if unit == "B" else f"{value:.1f} {unit}"
        value /= 1024
    return f"{value:.1f} TB"


def _win_volume_info(root: str) -> tuple[str, str, int, int]:
    kernel32 = ctypes.windll.kernel32
    label_buf = ctypes.create_unicode_buffer(256)
    fs_buf = ctypes.create_unicode_buffer(256)
    serial = ctypes.c_ulong()
    max_comp = ctypes.c_ulong()
    flags = ctypes.c_ulong()
    ok = kernel32.GetVolumeInformationW(
        ctypes.c_wchar_p(root), label_buf, 256,
        ctypes.byref(serial), ctypes.byref(max_comp), ctypes.byref(flags),
        fs_buf, 256,
    )
    free = ctypes.c_ulonglong()
    total = ctypes.c_ulonglong()
    ok2 = kernel32.GetDiskFreeSpaceExW(ctypes.c_wchar_p(root), ctypes.byref(free), ctypes.byref(total), None)
    return (
        label_buf.value if ok else "",
        fs_buf.value if ok else "",
        total.value if ok2 else 0,
        free.value if ok2 else 0,
    )


def list_removable_drives() -> list[DriveInfo]:
    """Return USB/removable drives. Uses psutil when available, Windows API otherwise."""
    result: list[DriveInfo] = []
    # Optional test hook: treat a folder as a removable card for automated end-to-end tests.
    test_dir = os.environ.get("IPOD_SONG_DOWNLOADER_TEST_DRIVE")
    if test_dir and Path(test_dir).is_dir():
        try:
            usage = shutil.disk_usage(test_dir)
            result.append(DriveInfo("<TEST>\\", "Test SD Card", usage.total, usage.free,
                                    "FAT32", Path(test_dir)))
            return result
        except OSError:
            pass
    try:
        import psutil
        for p in psutil.disk_partitions(all=False):
            if "removable" not in p.opts.lower():
                continue
            letter = p.device.rstrip("\\")
            if len(letter) != 2 or not letter.endswith(":"):
                continue
            try:
                usage = psutil.disk_usage(p.mountpoint)
                total, free = usage.total, usage.free
            except OSError:
                continue
            label, fstype, wt, wf = _win_volume_info(letter + "\\")
            result.append(DriveInfo(letter, label, wt or total, wf or free, fstype or p.fstype, Path(letter + "\\")))
    except Exception as exc:
        log.debug("psutil drive scan failed (%s); using Win32 API", exc)
    if not result:
        kernel32 = ctypes.windll.kernel32
        for code in range(ord("A"), ord("Z") + 1):
            letter = f"{chr(code)}:"
            root = letter + "\\"
            if kernel32.GetDriveTypeW(ctypes.c_wchar_p(root)) != DRIVE_REMOVABLE:
                continue
            label, fstype, total, free = _win_volume_info(root)
            result.append(DriveInfo(letter, label, total, free, fstype, Path(root)))
    return result


def get_drive(letter: str) -> DriveInfo | None:
    for d in list_removable_drives():
        if d.letter.upper() == letter.upper():
            return d
    return None


def is_fat32(drive: DriveInfo) -> bool:
    return drive.fstype.upper().replace(" ", "") in ("FAT32", "FAT32EXFAT", "MS-DOSFAT32") or drive.fstype.upper() == "FAT32"


def music_dir(root: str | Path) -> Path:
    return Path(root) / MUSIC_FOLDER


def ensure_music_dir(root: str | Path) -> Path:
    """Create only <card>\\music. Never touches <card>\\ipod."""
    folder = music_dir(root)
    folder.mkdir(parents=True, exist_ok=True)
    return folder


def list_mp3s(root: str | Path) -> list[Path]:
    folder = music_dir(root)
    if not folder.is_dir():
        return []
    return sorted(p for p in folder.iterdir() if p.is_file() and p.suffix.lower() == ".mp3")


def count_songs(root: str | Path) -> int:
    return len(list_mp3s(root))


def eject_drive(letter: str) -> tuple[bool, str]:
    """Best-effort safe eject via IOCTL_STORAGE_EJECT_MEDIA, then Windows hotplug dialog."""
    kernel32 = ctypes.windll.kernel32
    handle = kernel32.CreateFileW(
        ctypes.c_wchar_p(f"\\\\.\\{letter}"),
        0,
        0x00000001 | 0x00000002,  # FILE_SHARE_READ | FILE_SHARE_WRITE
        None,
        3,  # OPEN_EXISTING
        0,
        None,
    )
    INVALID = ctypes.c_void_p(-1).value
    if handle not in (None, INVALID):
        try:
            returned = ctypes.c_ulong()
            # IOCTL_STORAGE_EJECT_MEDIA = CTL_CODE(IOCTL_STORAGE_BASE, 0x0202, METHOD_BUFFERED, FILE_READ_ACCESS)
            ok = kernel32.DeviceIoControl(
                ctypes.c_void_p(handle), 0x002D4808,
                None, 0, None, 0, ctypes.byref(returned), None,
            )
            if ok:
                return True, f"{letter} ejected safely."
        except Exception as exc:
            log.debug("Eject IOCTL error: %s", exc)
        finally:
            kernel32.CloseHandle(ctypes.c_void_p(handle))
    try:
        subprocess.Popen(["rundll32.exe", "shell32.dll", "Control_RunDLL", "hotplug.dll"])
        return True, "Opened Windows 'Safely Remove Hardware' — click Eject there."
    except Exception as exc:
        log.exception("Eject failed: %s", exc)
        return False, f"Could not eject automatically: {exc}"

"""Path helpers that work both from source and from a PyInstaller --onedir bundle."""
from __future__ import annotations

import os
import sys
from pathlib import Path

APP_NAME = "iPod Song Downloader"
APPDATA_DIR = Path(os.environ.get("APPDATA", str(Path.home() / "AppData" / "Roaming"))) / "iPodSongDownloader"
UPDATE_DIR = APPDATA_DIR / "yt_dlp_update"
SETTINGS_FILE = APPDATA_DIR / "settings.json"
LOG_FILE = APPDATA_DIR / "app.log"
TEMP_DIR = APPDATA_DIR / "tmp"
THUMB_CACHE_DIR = APPDATA_DIR / "thumbs"

VERSION = "1.0.0"


def app_dir() -> Path:
    """Folder containing the running program (bundle dir or source dir)."""
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parent.parent


def resource_path(name: str) -> Path:
    """Locate a bundled resource (icon, ffmpeg.exe)."""
    base = Path(getattr(sys, "_MEIPASS", "")) if getattr(sys, "frozen", False) and hasattr(sys, "_MEIPASS") else app_dir()
    candidates = [
        base / "resources" / name,
        base / name,
        app_dir() / "resources" / name,
        app_dir() / name,
    ]
    for p in candidates:
        if p.is_file():
            return p
    return candidates[0]


def ffmpeg_path() -> Path:
    return resource_path("ffmpeg.exe")


def icon_path() -> Path:
    return resource_path("icon.ico")


def ensure_appdata() -> None:
    for d in (APPDATA_DIR, UPDATE_DIR, TEMP_DIR, THUMB_CACHE_DIR):
        d.mkdir(parents=True, exist_ok=True)


def prefer_updated_ytdlp() -> str | None:
    """Add the user-updated yt-dlp copy to sys.path ahead of the bundled one.

    Returns the version string of the updated copy if present, else None.
    """
    ensure_appdata()
    pkg = UPDATE_DIR / "yt_dlp"
    if (pkg / "__init__.py").is_file():
        p = str(UPDATE_DIR)
        if p not in sys.path:
            sys.path.insert(0, p)
        try:
            import yt_dlp  # noqa: F401
            return getattr(getattr(yt_dlp, "version", None), "__version__", "updated")
        except Exception:
            sys.path.remove(p)
    return None

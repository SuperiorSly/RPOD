"""Self-update yt-dlp into %APPDATA%\\iPodSongDownloader without pip or a new installer."""
from __future__ import annotations

import io
import logging
import shutil
import zipfile
from pathlib import Path

import requests

from .paths import UPDATE_DIR, ensure_appdata, prefer_updated_ytdlp

log = logging.getLogger(__name__)

PYPI_URL = "https://pypi.org/pypi/yt-dlp/json"


def current_version() -> str:
    try:
        import yt_dlp
        return str(getattr(getattr(yt_dlp, "version", None), "__version__", "unknown"))
    except Exception:
        return "unknown"


def _version_tuple(v: str) -> tuple:
    parts = []
    for chunk in str(v or "").split("."):
        digits = "".join(c for c in chunk if c.isdigit())
        parts.append(int(digits) if digits else 0)
    return tuple(parts)


def latest_version(timeout: int = 8) -> str | None:
    try:
        r = requests.get(PYPI_URL, timeout=timeout)
        r.raise_for_status()
        return str(r.json()["info"]["version"])
    except Exception as exc:
        log.debug("yt-dlp version check failed: %s", exc)
        return None


def update_available() -> tuple[bool, str, str]:
    """Return (available, current_version, latest_version)."""
    cur = current_version()
    latest = latest_version()
    if not latest:
        return False, cur, cur
    return _version_tuple(latest) > _version_tuple(cur), cur, latest


def install_latest() -> str:
    """Download the official yt-dlp wheel and extract its yt_dlp package into APPDATA."""
    ensure_appdata()
    r = requests.get(PYPI_URL, timeout=12)
    r.raise_for_status()
    data = r.json()
    version = str(data["info"]["version"])
    wheel = None
    for f in data.get("urls") or []:
        if f.get("packagetype") == "bdist_wheel" and "py3-none-any" in str(f.get("filename", "")):
            wheel = f
            break
    if not wheel:
        raise RuntimeError("No suitable yt-dlp wheel found on PyPI.")
    blob = requests.get(wheel["url"], timeout=60)
    blob.raise_for_status()
    staging = UPDATE_DIR.parent / "yt_dlp_update_new"
    if staging.exists():
        shutil.rmtree(staging, ignore_errors=True)
    staging.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(io.BytesIO(blob.content)) as zf:
        for name in zf.namelist():
            if name.startswith("yt_dlp/") and not name.endswith("/"):
                target = staging / name
                target.parent.mkdir(parents=True, exist_ok=True)
                with zf.open(name) as src, open(target, "wb") as dst:
                    shutil.copyfileobj(src, dst)
    if not (staging / "yt_dlp" / "__init__.py").is_file():
        shutil.rmtree(staging, ignore_errors=True)
        raise RuntimeError("Downloaded yt-dlp package was invalid.")
    old = UPDATE_DIR.parent / "yt_dlp_update_old"
    if old.exists():
        shutil.rmtree(old, ignore_errors=True)
    if UPDATE_DIR.exists():
        UPDATE_DIR.rename(old)
    try:
        staging.rename(UPDATE_DIR)
    except Exception:
        if old.exists():
            old.rename(UPDATE_DIR)
        raise
    if old.exists():
        shutil.rmtree(old, ignore_errors=True)
    prefer_updated_ytdlp()
    return version

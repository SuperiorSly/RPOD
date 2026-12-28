"""ID3v2.3 tagging via mutagen plus finished-MP3 duration check."""
from __future__ import annotations

import logging
from pathlib import Path

from mutagen.id3 import APIC, ID3, ID3NoHeaderError, TALB, TDRC, TIT2, TLEN, TPE1, TPE2
from mutagen.mp3 import MP3

from .metadata import ALBUM_LIMIT, ARTIST_LIMIT, SONG_LIMIT, truncate

log = logging.getLogger(__name__)


def _encoding(text: str) -> int:
    """0 = ISO-8859-1 for plain Latin, 3 = UTF-16 for other characters."""
    try:
        text.encode("latin-1")
        return 0
    except UnicodeEncodeError:
        return 3


def _t(klass, text: str, limit: int | None = None):
    value = truncate(text, limit) if limit else (text or "")
    return klass(encoding=_encoding(value), text=[value] if value else [])


def _cover_apic(cover_bytes: bytes) -> APIC | None:
    if not cover_bytes:
        return None
    try:
        return APIC(encoding=0, mime="image/jpeg", type=3, desc="Cover", data=cover_bytes)
    except Exception as exc:
        log.warning("Could not build APIC: %s", exc)
        return None


def write_tags(
    path: str | Path,
    title: str,
    artist: str,
    album: str = "",
    year: str = "",
    duration_sec: float | None = None,
    cover_bytes: bytes | None = None,
) -> None:
    """Write only the iPod tags: TIT2, TPE1, TPE2, TALB, TLEN, TDRC, APIC."""
    p = Path(path)
    try:
        tags = ID3(p)
    except (ID3NoHeaderError, Exception):
        tags = ID3()
    # Remove all existing frames (including ffmpeg's TSSE) so only the iPod tags remain.
    for frame in list(tags.keys()):
        del tags[frame]
    t = truncate(title, SONG_LIMIT)
    a = truncate(artist, ARTIST_LIMIT)
    al = truncate(album, ALBUM_LIMIT)
    tags.add(_t(TIT2, t))
    tags.add(_t(TPE1, a))
    tags.add(_t(TPE2, a))
    if al:
        tags.add(_t(TALB, al))
    if duration_sec and duration_sec > 0:
        tags.add(TLEN(encoding=0, text=str(int(round(duration_sec * 1000)))))
    if year and len(year) >= 4 and year[:4].isdigit():
        tags.add(TDRC(encoding=0, text=year[:4]))
    apic = _cover_apic(cover_bytes or b"")
    if apic:
        tags.add(apic)
    tags.save(p, v2_version=3)


def read_tags(path: str | Path) -> dict:
    """Return title, artist, album, year, duration, size, cover (bytes or None)."""
    p = Path(path)
    try:
        mp3 = MP3(p)
    except Exception as exc:
        log.warning("Could not read MP3 %s: %s", p, exc)
        return {"path": p, "title": p.stem, "artist": "", "album": "", "year": "",
                "duration": 0.0, "size": p.stat().st_size if p.exists() else 0, "cover": None}
    tags = mp3.tags
    def first(key: str) -> str:
        if not tags:
            return ""
        try:
            return str(tags.get(key, [""])[0] or "")
        except Exception:
            return ""
    cover = None
    if tags:
        try:
            pics = tags.getall("APIC")
            if pics:
                cover = pics[0].data
        except Exception:
            pass
    return {
        "path": p,
        "title": first("TIT2") or p.stem,
        "artist": first("TPE1") or first("TPE2"),
        "album": first("TALB"),
        "year": first("TDRC")[:4],
        "duration": float(mp3.info.length or 0),
        "size": p.stat().st_size,
        "cover": cover,
    }


def check_mp3_duration(path: str | Path, expected_sec: float, tolerance: float = 1.0) -> tuple[bool, float]:
    """Read the finished MP3 with mutagen.mp3 and compare to expected duration."""
    try:
        actual = float(MP3(path).info.length or 0)
    except Exception as exc:
        log.warning("Duration check failed for %s: %s", path, exc)
        return False, 0.0
    if expected_sec <= 0:
        return actual > 0, actual
    return abs(actual - expected_sec) <= tolerance, actual

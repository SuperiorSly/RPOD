"""Download best audio with yt-dlp, convert with bundled ffmpeg, tag and place on card."""
from __future__ import annotations

import logging
import os
import re
import shutil
import subprocess
import threading
from pathlib import Path

from .drives import count_songs, ensure_music_dir, list_mp3s
from .metadata import (
    album_lookup, cover_to_baseline_jpeg, fetch_image, format_duration,
    parse_ytdlp_info, safe_filename,
)
from .paths import TEMP_DIR, ensure_appdata, ffmpeg_path
from .tagging import check_mp3_duration, read_tags, write_tags

log = logging.getLogger(__name__)

ESTIMATED_BITRATE_BPS = 192_000
SAFETY_MARGIN = 2 * 1024 * 1024


class DownloadError(Exception):
    pass


class CancelledError(DownloadError):
    pass


def friendly_error(exc: Exception) -> str:
    s = str(exc)
    low = s.lower()
    if isinstance(exc, CancelledError):
        return "Download cancelled."
    if any(k in low for k in ("unable to download webpage", "tunnel", "connection", "timed out",
                              "name or service", "network is unreachable", "no internet")):
        return "No internet connection or the site could not be reached."
    if any(k in low for k in ("video unavailable", "private video", "sign in to confirm",
                              "removed", "not available", "403", "404", "410")):
        return "This song/video is unavailable. Try another result."
    if any(k in low for k in ("there is not enough space", "no space left", "disk full", "card full")):
        return "SD card is full. Free some space and retry."
    if any(k in low for k in ("not found", "file not found")) and "ffmpeg" not in low:
        return "The SD card was removed during the download. Insert it and retry."
    return s[:300] or "Unknown download error."


def resolve_details(info: dict, lookup_album: bool = False) -> dict:
    """Fill details from yt-dlp metadata, title split, and optional album lookup."""
    d = parse_ytdlp_info(info)
    if lookup_album and d["artist"] and d["title"]:
        try:
            alb = album_lookup(d["artist"], d["title"])
            if alb.get("album") and (not d["album"] or lookup_album == "always"):
                d["album"] = alb["album"]
            if not d["year"] and alb.get("year"):
                d["year"] = alb["year"]
            if alb.get("cover_url"):
                d["cover_url"] = alb["cover_url"]
                d["album_art"] = True
        except Exception as exc:
            log.debug("Album lookup failed: %s", exc)
    return d


def estimate_size(duration_sec: float) -> int:
    return int(max(10.0, float(duration_sec or 180)) * ESTIMATED_BITRATE_BPS / 8) + SAFETY_MARGIN


def _check_card(root: Path, duration_sec: float) -> None:
    if not root or not root.is_dir():
        raise DownloadError("The SD card was removed. Insert the card and retry.")
    try:
        free = shutil.disk_usage(root).free
    except OSError as exc:
        raise DownloadError("The SD card was removed or is unreadable.") from exc
    if free < estimate_size(duration_sec):
        raise DownloadError("SD card is full. Free some space and retry.")


def check_duplicate(root: str | Path, title: str, artist: str) -> Path | None:
    """Return an existing MP3 path if the same title + artist is already on the card."""
    t = (title or "").strip().casefold()
    a = (artist or "").strip().casefold()
    if not t:
        return None
    for p in list_mp3s(root):
        try:
            tags = read_tags(p)
        except Exception:
            continue
        if tags["title"].strip().casefold() == t and (not a or tags["artist"].strip().casefold() == a):
            return p
    return None


def make_unique_path(folder: Path, filename: str) -> Path:
    candidate = folder / filename
    if not candidate.exists():
        return candidate
    stem = Path(filename).stem
    i = 2
    while True:
        candidate = folder / f"{stem} ({i}){Path(filename).suffix}"
        if not candidate.exists():
            return candidate
        i += 1


def _run_ffmpeg(args: list[str], cancel: threading.Event | None = None) -> None:
    ff = ffmpeg_path()
    if not ff.is_file():
        raise DownloadError("Bundled ffmpeg.exe is missing from the installation.")
    log.debug("ffmpeg: %s", " ".join([str(ff)] + args))
    proc = subprocess.Popen(
        [str(ff), "-hide_banner", "-loglevel", "error", "-y"] + args,
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    try:
        err = proc.communicate(timeout=900)[1] if cancel is None else None
        if cancel is not None:
            while proc.poll() is None:
                if cancel.is_set():
                    proc.kill()
                    proc.wait()
                    raise CancelledError()
                try:
                    err = proc.communicate(timeout=0.5)[1]
                except subprocess.TimeoutExpired:
                    continue
        if proc.returncode != 0:
            raise DownloadError(f"Audio conversion failed: {(err or '').strip()[:250]}")
    except subprocess.TimeoutExpired:
        proc.kill()
        raise DownloadError("Audio conversion timed out.")


QUALITY_BITRATES = {"192 kbps CBR": "192k", "128 kbps CBR": "128k", "256 kbps CBR": "256k"}


def convert_to_mp3(src: Path, dst: Path, normalize: bool = False,
                   cancel: threading.Event | None = None, quality: str = "192 kbps CBR") -> None:
    """Convert to MP3 44.1 kHz stereo CBR (192 kbps default), Xing/Info header on, no extra tags/silence."""
    if cancel and cancel.is_set():
        raise CancelledError()
    filters = ["aresample=44100"]
    if normalize:
        filters.append("loudnorm=I=-16:TP=-1.5:LRA=11")
    bitrate = QUALITY_BITRATES.get(quality, "192k")
    args = ["-i", str(src), "-vn", "-map", "0:a:0",
            "-af", ",".join(filters),
            "-c:a", "libmp3lame", "-b:a", bitrate, "-ar", "44100", "-ac", "2",
            "-write_xing", "1", "-map_metadata", "-1", "-write_id3v1", "0",
            str(dst)]
    _run_ffmpeg(args, cancel)


def download_song(
    url: str,
    details: dict,
    card_root: str | Path,
    progress_cb=None,
    cancel: threading.Event | None = None,
    normalize: bool = False,
    allow_duplicate: bool = False,
    quality: str = "192 kbps CBR",
) -> dict:
    """Download one song into a PC temp folder, tag it, then move it to <card>\\music."""
    import yt_dlp

    ensure_appdata()
    root = Path(card_root)
    cancel = cancel or threading.Event()

    def report(phase: str, pct: float):
        if progress_cb:
            try:
                progress_cb(phase, max(0.0, min(100.0, pct)))
            except Exception:
                pass

    report("Checking card", 1)
    title = (details.get("title") or "Unknown song").strip()
    artist = (details.get("artist") or "").strip()
    album = (details.get("album") or "").strip()
    year = (details.get("year") or "").strip()
    expected_duration = float(details.get("duration") or 0)

    _check_card(root, expected_duration)
    if not allow_duplicate:
        dup = check_duplicate(root, title, artist)
        if dup:
            raise DownloadError(f"Already on the card: {dup.name}. Delete it first or choose to download anyway.")

    work = TEMP_DIR / f"job_{threading.get_ident()}_{os.getpid()}"
    if work.exists():
        shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True, exist_ok=True)
    try:
        report("Downloading", 2)
        def hook(d: dict):
            if cancel.is_set():
                raise CancelledError()
            if d.get("status") == "downloading":
                total = d.get("total_bytes") or d.get("total_bytes_estimate") or 0
                done = d.get("downloaded_bytes") or 0
                pct = (done / total * 70) if total else 20
                report("Downloading", 2 + pct)
            elif d.get("status") == "finished":
                report("Downloading", 72)

        opts = {
            "format": "bestaudio/best",
            "outtmpl": str(work / "source.%(ext)s"),
            "noplaylist": True,
            "quiet": True,
            "no_warnings": True,
            "skip_download": False,
            "socket_timeout": 15,
            "retries": 2,
            "progress_hooks": [hook],
            "ffmpeg_location": str(ffmpeg_path().parent),
            "overwrites": True,
            "extract_flat": False,
        }
        try:
            with yt_dlp.YoutubeDL(opts) as ydl:
                info = ydl.extract_info(url, download=True)
                if cancel.is_set():
                    raise CancelledError()
                if not info:
                    raise DownloadError("No audio found at this link.")
                full = parse_ytdlp_info(info)
                # Prefer editable details supplied by the user, but fill missing fields from the real info
                if not title or title == "Unknown song":
                    title = full["title"]
                if not artist:
                    artist = full["artist"]
                if not album:
                    album = full["album"]
                if not year:
                    year = full["year"]
                expected_duration = expected_duration or full["duration"] or float(info.get("duration") or 0)
                info_url = str(info.get("thumbnail") or "")
                thumb_list = info.get("thumbnails") or []
                if not info_url and thumb_list:
                    info_url = str(thumb_list[-1].get("url") or "")
                cover_url = details.get("cover_url") or info_url or details.get("thumbnail") or ""
                if (details.get("auto_album_cover") and not details.get("album_art")
                        and not details.get("cover_bytes") and not details.get("cover_path")
                        and artist and title):
                    try:
                        alb = album_lookup(artist, title)
                        if alb.get("cover_url"):
                            cover_url = alb["cover_url"]
                        if not album and alb.get("album"):
                            album = alb["album"]
                        if not year and alb.get("year"):
                            year = alb["year"]
                    except Exception as exc:
                        log.debug("Auto album cover lookup failed: %s", exc)
        except CancelledError:
            raise
        except DownloadError:
            raise
        except Exception as exc:
            raise DownloadError(friendly_error(exc)) from exc

        src_files = [p for p in work.glob("source.*") if p.is_file() and p.suffix.lower() != ".part"]
        if not src_files:
            raise DownloadError("No audio file was downloaded.")
        src = max(src_files, key=lambda p: p.stat().st_size)

        report("Converting", 75)
        tmp_mp3 = work / "ready.mp3"
        convert_to_mp3(src, tmp_mp3, normalize=normalize, cancel=cancel, quality=quality)

        ok, actual_duration = check_mp3_duration(tmp_mp3, expected_duration)
        if not ok:
            log.warning("Duration mismatch for %s: expected %.1f, actual %.1f", title, expected_duration, actual_duration)
        if actual_duration > 0:
            expected_duration = actual_duration

        report("Tagging", 90)
        cover_path = work / "cover.jpg"
        cover_bytes = None
        custom = details.get("cover_bytes")
        custom_path = details.get("cover_path")
        if custom or custom_path:
            raw = custom or (Path(custom_path).read_bytes() if Path(custom_path).is_file() else None)
        else:
            raw = fetch_image(cover_url, timeout=6) if cover_url else None
        if raw and cover_to_baseline_jpeg(raw, cover_path):
            cover_bytes = cover_path.read_bytes()
        write_tags(tmp_mp3, title, artist, album, year, actual_duration, cover_bytes)

        report("Copying to card", 95)
        if not root.is_dir():
            raise DownloadError("The SD card was removed during the download. Insert it and retry.")
        music = ensure_music_dir(root)
        target = make_unique_path(music, safe_filename(artist, title))
        try:
            shutil.move(str(tmp_mp3), str(target))
        except OSError as exc:
            raise DownloadError("Could not write to the SD card (card full or removed).") from exc

        report("Done", 100)
        return {
            "path": target,
            "title": title,
            "artist": artist,
            "album": album,
            "duration": actual_duration,
            "duration_text": format_duration(actual_duration),
        }
    finally:
        shutil.rmtree(work, ignore_errors=True)


# ---- 30-second PC audio preview -------------------------------------------------
_preview_proc: subprocess.Popen | None = None


def stop_preview() -> None:
    global _preview_proc
    if _preview_proc and _preview_proc.poll() is None:
        try:
            _preview_proc.kill()
            _preview_proc.wait(timeout=3)
        except Exception:
            pass
    _preview_proc = None


def preview_30s(url_or_path: str, is_local: bool = False) -> None:
    """Convert a 30-second WAV sample and play it on the PC using Windows winsound."""
    import winsound

    stop_preview()
    ensure_appdata()
    wav = TEMP_DIR / "preview.wav"
    ff = ffmpeg_path()
    source = url_or_path
    if not is_local:
        import yt_dlp
        opts = {"quiet": True, "no_warnings": True, "skip_download": True,
                "format": "bestaudio/best", "socket_timeout": 12, "noplaylist": True}
        try:
            with yt_dlp.YoutubeDL(opts) as ydl:
                info = ydl.extract_info(url_or_path, download=False)
            formats = [f for f in (info.get("formats") or []) if f.get("url") and (f.get("acodec") or "none") != "none"]
            source = str(info.get("url") or (formats[-1]["url"] if formats else ""))
            if not source:
                raise DownloadError("No playable audio stream found.")
        except DownloadError:
            raise
        except Exception as exc:
            raise DownloadError(friendly_error(exc)) from exc
    args = ["-i", source, "-t", "30", "-vn", "-map", "0:a:0",
            "-ac", "2", "-ar", "44100", "-y", str(wav)]
    proc = subprocess.run(
        [str(ff), "-hide_banner", "-loglevel", "error"] + args,
        stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        timeout=60,
    )
    if proc.returncode != 0 or not wav.is_file():
        raise DownloadError("Could not make a preview: " + (proc.stderr or "").strip()[:200])
    try:
        winsound.PlaySound(str(wav), winsound.SND_FILENAME | winsound.SND_ASYNC)
    except Exception as exc:
        log.warning("Preview playback failed: %s", exc)

"""Title/artist parsing, MusicBrainz lookup, cover conversion and iPod filename rules."""
from __future__ import annotations

import difflib
import io
import json
import logging
import re
import threading
import time
import unicodedata
from pathlib import Path

import requests
from PIL import Image

from .paths import APPDATA_DIR, THUMB_CACHE_DIR, ensure_appdata

log = logging.getLogger(__name__)

SONG_LIMIT = 38
ARTIST_LIMIT = 30
ALBUM_LIMIT = 38
PATH_LIMIT = 70  # "/music/Artist - Title.mp3"
MUSIC_PREFIX = "/music/"
EXT = ".mp3"

USER_AGENT = "iPodSongDownloader/1.0 (https://github.com/SuperiorSly/RPOD; personal music library tool)"
_mb_lock = threading.Lock()
_last_mb_req = 0.0

CLUTTER = [
    r"\(\s*official\s*(music\s*)?video\s*\)",
    r"\[\s*official\s*(music\s*)?video\s*\]",
    r"\(\s*official\s*audio\s*\)",
    r"\[\s*official\s*audio\s*\]",
    r"\(\s*audio\s*\)",
    r"\[\s*audio\s*\]",
    r"\(\s*lyrics?\s*\)",
    r"\[\s*lyrics?\s*\]",
    r"\(\s*with\s*lyrics\s*\)",
    r"\(\s*official\s*lyric\s*video\s*\)",
    r"\(\s*hd\s*\)", r"\[\s*hd\s*\]", r"\bhd\b",
    r"\(\s*4k\s*\)", r"\[\s*4k\s*\]", r"\b4k\b",
    r"\(\s*visualizer\s*\)", r"\(\s*live\s*\)",
    r"\(\s*remaster(ed)?\s*\)",
    r"\bvevo\b", r"\bofficial\b",
]
CLUTTER_RE = [re.compile(p, re.IGNORECASE) for p in CLUTTER]
FEAT_RE = re.compile(r"\b(ft\.?|feat\.?|featuring)\s+", re.IGNORECASE)
FORBIDDEN_RE = re.compile(r'[<>:"/\\|?*\x00-\x1f]')
NON_LATIN_RE = re.compile(r"[^\x20-\x7e]")


def truncate(text: str, limit: int) -> str:
    """Cut to limit characters, no ellipsis."""
    return (text or "").strip()[:limit]


def clean_clutter(text: str) -> str:
    """Remove video-title clutter and tidy whitespace."""
    s = (text or "").strip()
    for rx in CLUTTER_RE:
        s = rx.sub(" ", s)
    s = FEAT_RE.sub("feat. ", s)
    s = re.sub(r"\s*[-–—]\s*", " - ", s)
    s = re.sub(r"\s+", " ", s)
    s = re.sub(r"^\s*[-–—|]+\s*|\s*[-–—|]+\s*$", "", s)
    return s.strip()


def clean_channel(channel: str) -> str:
    """Remove '- Topic', 'VEVO', 'Official' suffixes from a channel name."""
    s = (channel or "").strip()
    s = re.sub(r"\s*-\s*topic\s*$", "", s, flags=re.IGNORECASE)
    for rx in CLUTTER_RE:
        s = rx.sub(" ", s)
    s = re.sub(r"\s*\|\s*", " ", s)
    return re.sub(r"\s+", " ", s).strip()


def split_title_artist(raw_title: str, channel: str = "") -> tuple[str, str]:
    """Return (title, artist) from a yt-dlp title + channel name."""
    cleaned = clean_clutter(raw_title)
    artist = clean_channel(channel)
    if " - " in cleaned:
        left, right = cleaned.split(" - ", 1)
        left, right = left.strip(), right.strip()
        if left and right:
            # "Artist - Title" is the common form; if left is clearly a song and right a channel, keep simple.
            return truncate(right, SONG_LIMIT), truncate(left or artist, ARTIST_LIMIT)
    return truncate(cleaned, SONG_LIMIT), truncate(artist, ARTIST_LIMIT)


def parse_ytdlp_info(info: dict) -> dict:
    """Extract song details from a yt-dlp info dict, in the required priority order."""
    title = str(info.get("track") or "").strip()
    artist = str(info.get("artist") or "").strip()
    album = str(info.get("album") or "").strip()
    year = info.get("release_year") or ""
    if not year and info.get("upload_date") and len(str(info["upload_date"])) >= 4:
        year = str(info["upload_date"])[:4]

    if not (title and artist):
        raw = str(info.get("title") or "")
        channel = str(info.get("channel") or info.get("uploader") or "")
        split_title, split_artist = split_title_artist(raw, channel)
        title = title or split_title
        artist = artist or split_artist
        title = clean_clutter(title)

    duration = float(info.get("duration") or 0)
    thumb = str(info.get("thumbnail") or "")
    thumbs = info.get("thumbnails") or []
    if not thumb and thumbs:
        thumb = str(thumbs[-1].get("url") or "")

    return {
        "title": truncate(title, SONG_LIMIT),
        "artist": truncate(artist, ARTIST_LIMIT),
        "album": truncate(album, ALBUM_LIMIT),
        "year": str(year)[:4] if str(year).isdigit() else "",
        "duration": duration,
        "thumbnail": thumb,
        "url": str(info.get("webpage_url") or info.get("url") or ""),
        "id": str(info.get("id") or ""),
        "source": str(info.get("extractor_key") or info.get("extractor") or ""),
    }


def format_duration(seconds: float | None) -> str:
    if not seconds or seconds < 0:
        return "0:00"
    s = int(round(seconds))
    return f"{s // 60}:{s % 60:02d}"


def _latin_filename(text: str) -> str:
    """Keep plain Latin letters/digits/space/dash/underscore; transliterate accents."""
    s = unicodedata.normalize("NFKD", text or "")
    s = "".join(ch for ch in s if not unicodedata.combining(ch))
    s = FORBIDDEN_RE.sub("", s)
    s = re.sub(r"[^A-Za-z0-9 _-]+", " ", s)
    return re.sub(r"\s+", " ", s).strip(" -_")


def safe_filename(artist: str, title: str) -> str:
    """Build '<safe artist> - <safe title>.mp3' with '/music/...' <= 70 chars."""
    a = _latin_filename(artist)
    t = _latin_filename(title)
    if NON_LATIN_RE.search(artist or "") and not a:
        a = ""  # non-Latin artist: keep in tags, use only song name in file name
    if not t:
        t = "song"
    base = f"{a} - {t}" if a else t
    max_base = PATH_LIMIT - len(MUSIC_PREFIX) - len(EXT)
    if len(base) > max_base:
        # shorten the title first, then the artist if still needed
        if a:
            room = max_base - len(a) - 3
            t = t[:max(1, room)].rstrip()
            base = f"{a} - {t}" if t else a
        if len(base) > max_base:
            base = base[:max_base].rstrip()
    return FORBIDDEN_RE.sub("", base) + EXT


def _mb_request(url: str, params: dict | None = None) -> dict | None:
    global _last_mb_req
    with _mb_lock:
        wait = 1.05 - (time.monotonic() - _last_mb_req)
        if wait > 0:
            time.sleep(wait)
        _last_mb_req = time.monotonic()
    try:
        r = requests.get(url, params=params, headers={"User-Agent": USER_AGENT}, timeout=3)
        r.raise_for_status()
        return r.json()
    except Exception as exc:
        log.debug("MusicBrainz request failed: %s", exc)
        return None


def musicbrainz_lookup(artist: str, title: str) -> dict:
    """At most 1 request/sec. Returns {'album', 'year', 'cover_url'} (may be empty)."""
    out: dict = {"album": "", "year": "", "cover_url": ""}
    if not artist or not title:
        return out
    query = f'recording:"{title}" AND artist:"{artist}"'
    data = _mb_request(
        "https://musicbrainz.org/ws/2/recording/",
        {"query": query, "fmt": "json", "limit": 5},
    )
    if not data:
        return out
    recordings = data.get("recordings") or []
    if not recordings:
        # retry with a looser query
        data = _mb_request(
            "https://musicbrainz.org/ws/2/recording/",
            {"query": f"{artist} {title}", "fmt": "json", "limit": 5},
        )
        recordings = (data or {}).get("recordings") or []
    for rec in recordings:
        rels = rec.get("release-groups") or rec.get("releases") or []
        if not rels:
            continue
        best = rels[0]
        out["album"] = truncate(str(best.get("title") or ""), ALBUM_LIMIT)
        date = str(best.get("first-release-date") or best.get("date") or "")
        if len(date) >= 4 and date[:4].isdigit():
            out["year"] = date[:4]
        mbid = best.get("id")
        # Cover Art Archive: try release-group front, then release front
        cover = None
        if mbid:
            ca = _mb_request(f"https://coverartarchive.org/release-group/{mbid}/front-500")
            if ca and ca.get("image"):
                cover = ca["image"]
        if not cover:
            # One extra attempt is enough; coverartarchive redirect gives the image directly.
            for rel in (rec.get("releases") or [])[:1]:
                rid = rel.get("id")
                if rid:
                    ca = _mb_request(f"https://coverartarchive.org/release/{rid}/front-500")
                    if ca and ca.get("image"):
                        cover = ca["image"]
        if cover:
            out["cover_url"] = cover
        break
    return out


def cover_to_baseline_jpeg(source: bytes | str | Path, out_path: str | Path, size: int = 300, quality: int = 85) -> bool:
    """Crop centered square, resize to 300x300 and save as baseline (non-progressive) JPEG."""
    try:
        if isinstance(source, (str, Path)):
            img = Image.open(source)
        else:
            img = Image.open(io.BytesIO(source))
        with img:
            img = img.convert("RGB")
            w, h = img.size
            side = min(w, h)
            left = (w - side) // 2
            top = (h - side) // 2
            img = img.crop((left, top, left + side, top + side))
            if img.size != (size, size):
                img = img.resize((size, size), Image.Resampling.LANCZOS)
            out = Path(out_path)
            out.parent.mkdir(parents=True, exist_ok=True)
            img.save(out, format="JPEG", quality=quality, progressive=False, subsampling=0)
        return True
    except Exception as exc:
        log.warning("Cover conversion failed: %s", exc)
        return False


def fetch_image(url: str, timeout: float = 5) -> bytes | None:
    if not url:
        return None
    try:
        r = requests.get(url, headers={"User-Agent": USER_AGENT}, timeout=timeout)
        r.raise_for_status()
        return r.content
    except Exception as exc:
        log.debug("Image download failed: %s", exc)
        return None


def cached_thumb(key: str) -> bytes | None:
    """Read a cached small thumbnail (disk cache makes repeat searches instant)."""
    safe = re.sub(r"[^A-Za-z0-9_-]", "_", key)[:80]
    if not safe:
        return None
    try:
        p = THUMB_CACHE_DIR / f"{safe}.jpg"
        return p.read_bytes() if p.is_file() and p.stat().st_size > 100 else None
    except OSError:
        return None


def save_thumb(key: str, raw: bytes) -> None:
    safe = re.sub(r"[^A-Za-z0-9_-]", "_", key)[:80]
    if not safe or not raw or len(raw) < 100:
        return
    try:
        ensure_appdata()
        (THUMB_CACHE_DIR / f"{safe}.jpg").write_bytes(raw)
    except OSError:
        pass


def itunes_lookup(artist: str, title: str) -> dict:
    """Fast album + cover lookup via the iTunes Search API (no key, no rate limit).

    Returns {'album', 'year', 'cover_url', 'artist', 'title'} or {} on miss.
    """
    artist = (artist or "").strip()
    title = (title or "").strip()
    if not title:
        return {}
    term = f"{artist} {title}".strip()
    results = []
    for attempt in range(2):
        try:
            r = requests.get(
                "https://itunes.apple.com/search",
                params={"term": term, "entity": "song", "limit": 8},
                headers={"User-Agent": USER_AGENT},
                timeout=4,
            )
            r.raise_for_status()
            results = r.json().get("results") or []
            break
        except Exception as exc:
            log.debug("iTunes lookup failed (attempt %d): %s", attempt + 1, exc)
            if attempt == 0:
                time.sleep(0.15)
    if not results:
        return {}

    def norm(s: str) -> str:
        s = (s or "").casefold()
        s = re.sub(r"\([^)]*\)|\[[^\]]*\]", " ", s)
        return re.sub(r"[^a-z0-9]+", " ", s).strip()

    want_t = norm(title)
    want_a = norm(artist)
    best = None
    best_score = 0.0
    for item in results:
        got_t = norm(str(item.get("trackName") or ""))
        got_a = norm(str(item.get("artistName") or ""))
        if not got_t:
            continue
        ts = difflib.SequenceMatcher(None, want_t, got_t).ratio()
        as_ = difflib.SequenceMatcher(None, want_a, got_a).ratio() if want_a else 0.0
        score = ts * 0.7 + as_ * 0.3
        if score > best_score:
            best_score, best = score, item
    if not best or best_score < 0.42:
        return {}

    art = str(best.get("artworkUrl100") or "")
    if "/100x100bb.jpg" in art:
        art = art.replace("/100x100bb.jpg", "/400x400bb.jpg")
    year = str(best.get("releaseDate") or "")[:4]
    return {
        "album": truncate(str(best.get("collectionName") or ""), ALBUM_LIMIT),
        "year": year if year.isdigit() else "",
        "cover_url": art,
        "artist": clean_channel(str(best.get("artistName") or "")),
        "title": clean_clutter(str(best.get("trackName") or "")),
    }


_ALBUM_CACHE: dict[str, dict] = {}
_ALBUM_CACHE_FILE = APPDATA_DIR / "album_cache.json"


def _load_album_cache() -> dict:
    global _ALBUM_CACHE
    if _ALBUM_CACHE:
        return _ALBUM_CACHE
    try:
        raw = json.loads(_ALBUM_CACHE_FILE.read_text(encoding="utf-8"))
        if isinstance(raw, dict):
            _ALBUM_CACHE = {k: v for k, v in raw.items() if isinstance(v, dict)}
    except Exception:
        pass
    return _ALBUM_CACHE


def album_lookup(artist: str, title: str) -> dict:
    """Find the album and its cover: fast iTunes first, MusicBrainz/Cover Art Archive fallback."""
    cache_key = " ".join(re.sub(r"[^a-z0-9]+", " ", f"{artist} {title}".casefold()).split())
    cache = _load_album_cache()
    if cache_key in cache:
        return cache[cache_key]

    out: dict = {"album": "", "year": "", "cover_url": "", "source": ""}
    it = itunes_lookup(artist, title)
    if it:
        out.update({k: it.get(k, "") for k in ("album", "year", "cover_url")})
        out["source"] = "iTunes"
    if not out["cover_url"] or not out["album"]:
        mb = musicbrainz_lookup(artist, title)
        if not out["album"] and mb.get("album"):
            out["album"] = mb["album"]
        if not out["year"] and mb.get("year"):
            out["year"] = mb["year"]
        if not out["cover_url"] and mb.get("cover_url"):
            out["cover_url"] = mb["cover_url"]
            out["source"] = "Cover Art Archive"

    # Cache successful lookups on disk so re-picking a song is instant.
    if out.get("cover_url"):
        cache[cache_key] = out
        if len(cache) > 500:
            for k in list(cache)[:100]:
                cache.pop(k, None)
        try:
            ensure_appdata()
            _ALBUM_CACHE_FILE.write_text(json.dumps(cache), encoding="utf-8")
        except Exception:
            pass
    return out

"""Search songs across YouTube, SoundCloud, Bandcamp, Internet Archive and direct links."""
from __future__ import annotations

import html
import json
import logging
import re
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass, field
from urllib.parse import quote_plus

import requests

from .metadata import (
    USER_AGENT, cached_thumb, clean_clutter, fetch_image, format_duration,
    parse_ytdlp_info, save_thumb,
)

log = logging.getLogger(__name__)

SOURCES = ["YouTube", "SoundCloud", "Bandcamp", "Internet Archive", "Paste a link"]
ALL_SOURCES = "Search all sources"


class SearchError(Exception):
    pass


@dataclass
class SearchResult:
    url: str
    title: str
    channel: str
    duration: float = 0.0
    views: int | None = None
    thumbnail: str = ""
    thumbnail_small: str = ""   # small, fast-loading thumbnail (e.g. YouTube mqdefault)
    video_id: str = ""
    display_title: str = ""     # clean, simple title shown in the results list
    source: str = "YouTube"
    info: dict = field(default_factory=dict, repr=False)

    @property
    def duration_text(self) -> str:
        return format_duration(self.duration)

    @property
    def views_text(self) -> str:
        if self.views is None:
            return ""
        v = int(self.views)
        if v >= 1_000_000_000:
            return f"{v / 1e9:.1f}B views"
        if v >= 1_000_000:
            return f"{v / 1e6:.1f}M views"
        if v >= 1_000:
            return f"{v / 1e3:.1f}K views"
        return f"{v} views"


def _thumb(entries: dict) -> str:
    thumbs = entries.get("thumbnails") or []
    if thumbs:
        return str(thumbs[-1].get("url") or "")
    return str(entries.get("thumbnail") or "")


def fetch_thumb(video_id: str) -> bytes | None:
    """Fast cached YouTube list thumbnail (mqdefault, ~10 KB), fallback to hqdefault."""
    if not video_id:
        return None
    raw = cached_thumb(video_id)
    if raw:
        return raw
    for quality in ("mqdefault", "hqdefault"):
        raw = fetch_image(f"https://i.ytimg.com/vi/{video_id}/{quality}.jpg", timeout=4)
        if raw:
            save_thumb(video_id, raw)
            return raw
    return None


def _compact_display_title(raw_title: str, channel: str) -> str:
    """Clean YouTube title, removing a duplicated 'Channel - ' prefix."""
    t = clean_clutter(raw_title)
    c = clean_clutter(channel)
    if c and t.casefold().startswith(c.casefold() + " - "):
        t = t[len(c) + 3:].strip()
    return t or "Untitled"


def _entries_to_results(entries: list[dict], label: str, limit: int) -> list[SearchResult]:
    out: list[SearchResult] = []
    for e in entries[:limit]:
        if not e:
            continue
        info = dict(e)
        parsed = parse_ytdlp_info(info)
        url = str(e.get("webpage_url") or e.get("url") or "")
        channel = str(e.get("channel") or e.get("uploader") or parsed["artist"] or "")
        raw_title = str(e.get("title") or parsed["title"] or "Unknown")
        title = clean_clutter(raw_title)
        # Extract YouTube video id for a fast direct thumbnail URL.
        video_id = str(e.get("id") or "")
        if not video_id and ("youtube.com/watch?v=" in url or "youtu.be/" in url):
            m = re.search(r"(?:[?&]v=|youtu\.be/)([a-zA-Z0-9_-]{6,})", url)
            if m:
                video_id = m.group(1)
        thumbnail_small = f"https://i.ytimg.com/vi/{video_id}/mqdefault.jpg" if video_id else ""
        out.append(SearchResult(
            url=url,
            title=title,
            display_title=_compact_display_title(raw_title, channel),
            channel=channel,
            duration=float(e.get("duration") or 0),
            views=e.get("view_count"),
            thumbnail=_thumb(e),
            thumbnail_small=thumbnail_small,
            video_id=video_id,
            source=label,
            info=info,
        ))
    return out


def _ytdlp_extract(target: str, label: str, limit: int = 10, flat: bool = True,
                   noplaylist: bool = True) -> list[SearchResult]:
    import yt_dlp

    opts = {
        "quiet": True,
        "no_warnings": True,
        "noplaylist": noplaylist,
        "noprogress": True,
        "playlistend": limit,
        "skip_download": True,
        "socket_timeout": 8,
        "retries": 0,
        "extract_flat": "in_playlist" if flat else False,
    }
    try:
        with yt_dlp.YoutubeDL(opts) as ydl:
            data = ydl.extract_info(target, download=False)
    except Exception as exc:
        msg = str(exc)
        if any(k in msg.lower() for k in ("unable to download webpage", "tunnel", "connection", "timed out", "name or service")):
            msg = "No internet connection or the site could not be reached."
        raise SearchError(f"{label} search failed: {msg}") from exc
    if not data:
        return []
    entries = [e for e in (data.get("entries") or [data]) if e]
    return _entries_to_results(entries, label, limit)


def _ytdlp_search(query: str, prefix: str, label: str, limit: int = 10, flat: bool = True) -> list[SearchResult]:
    return _ytdlp_extract(f"{prefix}{limit}:{query}", label, limit, flat)


def _bandcamp_search(query: str, limit: int = 10) -> list[SearchResult]:
    try:
        r = requests.get(
            "https://bandcamp.com/search",
            params={"q": query},
            headers={"User-Agent": USER_AGENT},
            timeout=12,
        )
        r.raise_for_status()
        body = r.text
    except Exception as exc:
        raise SearchError(f"Bandcamp search failed: {exc}") from exc
    # Bandcamp search results have <div class="searchresult ..."> with data-tralbum JSON
    blocks = re.findall(r'<div class="searchresult[^"]*"[^>]*>(.*?)</div>\s*</div>', body, re.S | re.I)
    out: list[SearchResult] = []
    seen: set[str] = set()
    for block in blocks[:40]:
        m = re.search(r'href="(https://[^"]+\.bandcamp\.com/track/[^"?]+)', block)
        if not m:
            continue
        url = html.unescape(m.group(1))
        if url in seen:
            continue
        seen.add(url)
        title_m = re.search(r'class="heading"[^>]*>\s*(.*?)\s*</', block, re.S | re.I)
        artist_m = re.search(r'class="subhead"[^>]*>\s*(.*?)\s*</', block, re.S | re.I)
        title = html.unescape(re.sub(r"<[^>]+>", "", title_m.group(1))).strip() if title_m else ""
        artist = html.unescape(re.sub(r"<[^>]+>", "", artist_m.group(1))).strip() if artist_m else ""
        out.append(SearchResult(url=url, title=clean_clutter(title), channel=artist,
                                thumbnail="", source="Bandcamp"))
        if len(out) >= limit:
            break
    if not out:
        # fallback: pick track links from the page
        for url in list(dict.fromkeys(html.unescape(u) for u in re.findall(
                r'https://[a-z0-9-]+\.bandcamp\.com/track/[a-z0-9-]+', body)))[:limit]:
            parts = url.split("/")
            out.append(SearchResult(url=url, title=parts[-1].replace("-", " ").title(),
                                    channel=parts[2].replace("-", " ").title(),
                                    thumbnail="", source="Bandcamp"))
    return out


def _archive_search(query: str, limit: int = 10) -> list[SearchResult]:
    q = f'(title:("{query}") OR creator:("{query}")) AND mediatype:(audio)'
    try:
        r = requests.get(
            "https://archive.org/advancedsearch.php",
            params={"q": q, "fl[]": ["identifier", "title", "creator", "downloads"],
                    "rows": limit, "page": 1, "output": "json"},
            headers={"User-Agent": USER_AGENT},
            timeout=12,
        )
        r.raise_for_status()
        docs = (r.json().get("response") or {}).get("docs") or []
    except Exception as exc:
        raise SearchError(f"Internet Archive search failed: {exc}") from exc
    out: list[SearchResult] = []
    for d in docs:
        ident = str(d.get("identifier") or "")
        if not ident:
            continue
        title = d.get("title")
        if isinstance(title, list):
            title = title[0] if title else ""
        creator = d.get("creator")
        if isinstance(creator, list):
            creator = ", ".join(str(c) for c in creator[:3])
        out.append(SearchResult(
            url=f"https://archive.org/details/{ident}",
            title=clean_clutter(str(title or ident)),
            channel=str(creator or "Internet Archive"),
            views=int(d["downloads"]) if str(d.get("downloads", "")).isdigit() else None,
            thumbnail=f"https://archive.org/services/img/{ident}",
            source="Internet Archive",
        ))
    return out


def _direct_link(url: str) -> list[SearchResult]:
    if not url.lower().startswith(("http://", "https://")):
        raise SearchError("Paste a full link starting with http:// or https://")
    return _ytdlp_extract(url, "Paste a link", limit=1, flat=False, noplaylist=True)


def search(query: str, source: str, limit: int = 10) -> list[SearchResult]:
    """Run one source search. 'Search all sources' combines sources with source labels."""
    query = (query or "").strip()
    if not query:
        return []
    if source == ALL_SOURCES:
        tasks = ["YouTube", "SoundCloud", "Bandcamp", "Internet Archive"]
        results: list[SearchResult] = []
        errors: list[str] = []
        with ThreadPoolExecutor(max_workers=4) as pool:
            futs = {pool.submit(search, query, s, limit): s for s in tasks}
            for fut in as_completed(futs):
                try:
                    results.extend(fut.result())
                except SearchError as exc:
                    errors.append(str(exc))
                    log.warning(str(exc))
        if errors and not results:
            raise SearchError(" | ".join(errors))
        return results

    if source == "YouTube":
        return _ytdlp_search(query, "ytsearch", "YouTube", limit)
    if source == "SoundCloud":
        return _ytdlp_search(query, "scsearch", "SoundCloud", limit)
    if source == "Bandcamp":
        return _bandcamp_search(query, limit)
    if source == "Internet Archive":
        return _archive_search(query, limit)
    if source == "Paste a link":
        return _direct_link(query)
    raise SearchError(f"Unknown source: {source}")


def fetch_full_info(url: str) -> dict:
    """Extract full metadata for one URL (used when a result is clicked / before download)."""
    import yt_dlp
    opts = {"quiet": True, "no_warnings": True, "skip_download": True,
            "socket_timeout": 12, "retries": 1, "noplaylist": True}
    with yt_dlp.YoutubeDL(opts) as ydl:
        return ydl.extract_info(url, download=False) or {}

"""Unit and fake-drive integration tests for iPod Song Downloader."""
from __future__ import annotations

import math
import struct
import sys
import wave
from pathlib import Path

import pytest
from mutagen.id3 import ID3, Encoding
from mutagen.mp3 import MP3
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from core import download, drives, metadata, tagging  # noqa: E402


def make_wav(path: Path, seconds: float = 2.0, rate: int = 44100) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    n = int(seconds * rate)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(rate)
        block = bytearray()
        for i in range(n):
            v = int(12000 * math.sin(2 * math.pi * 440 * i / rate))
            block += struct.pack("<hh", v, v)
        w.writeframes(bytes(block))
    return path


def make_progressive_jpeg(path: Path, size=(640, 480)) -> Path:
    img = Image.new("RGB", size, (120, 40, 200))
    for x in range(0, size[0], 20):
        for y in range(0, size[1], 20):
            img.putpixel((x, y), (x % 255, y % 255, 90))
    path.parent.mkdir(parents=True, exist_ok=True)
    img.save(path, format="JPEG", progressive=True, quality=90)
    return path


def is_progressive_jpeg(data: bytes) -> bool:
    """SOF2 (0xFFC2) means progressive; SOF0 (0xFFC0) means baseline."""
    i = 2
    while i < len(data) - 9:
        if data[i] != 0xFF:
            i += 1
            continue
        marker = data[i + 1]
        if marker in (0xD8, 0xD9, 0x01) or 0xD0 <= marker <= 0xD7:
            i += 2
            continue
        seglen = struct.unpack(">H", data[i + 2:i + 4])[0]
        if marker in (0xC0, 0xC1, 0xC2, 0xC3):
            return marker in (0xC2, 0xC3)
        i += 2 + seglen
    return False


# ---- title / artist splitting and clean-up ----------------------------
@pytest.mark.parametrize("raw,channel,expected", [
    ("Artist - Song Name (Official Music Video)", "Artist",
     ("Song Name", "Artist")),
    ("Queen - Bohemian Rhapsody [Lyrics] (HD)", "Queen - Topic",
     ("Bohemian Rhapsody", "Queen")),
    ("Some Song (Official Audio) 4K", "Singer VEVO",
     ("Some Song", "Singer")),
    ("Drake feat. Rihanna - Work (Official Video)", "Drake",
     ("Work", "Drake feat. Rihanna")),
    ("Just a Title (Remastered) [HD]", "Some Channel Official",
     ("Just a Title", "Some Channel")),
])
def test_split_title_artist(raw, channel, expected):
    title, artist = metadata.split_title_artist(raw, channel)
    assert (title, artist) == expected


def test_parse_ytdlp_prefers_native_fields():
    d = metadata.parse_ytdlp_info({
        "track": "Bohemian Rhapsody", "artist": "Queen", "album": "A Night at the Opera",
        "release_year": 1975, "duration": 354, "title": "Queen - Bohemian Rhapsody (Official Video)",
    })
    assert d["title"] == "Bohemian Rhapsody"
    assert d["artist"] == "Queen"
    assert d["album"] == "A Night at the Opera"
    assert d["year"] == "1975"


# ---- filename rules --------------------------------------------------
@pytest.mark.parametrize("artist,title,expected", [
    ("AC/DC", "Highway: To Hell? *", "ACDC - Highway To Hell.mp3"),
    ("محمد", "Ya Llama", "Ya Llama.mp3"),  # non-Latin artist omitted from filename
    ("محمد", "أغنية", "song.mp3"),
    ("Björk", "Jóga", "Bjork - Joga.mp3"),
    ("Very Long Artist Name", "A" * 100, None),
])
def test_safe_filename(artist, title, expected):
    name = metadata.safe_filename(artist, title)
    assert all(c.isalnum() or c in " _-." for c in name)
    assert name.endswith(".mp3")
    assert len("/music/" + name) <= metadata.PATH_LIMIT
    if expected:
        assert name == expected


def test_70_char_path_limit():
    name = metadata.safe_filename("A" * 40, "B" * 80)
    assert len("/music/" + name) <= 70
    assert name.startswith("A" * 40 + " - ")


# ---- tag limits ------------------------------------------------------
def test_tag_length_limits_and_utf16(tmp_path):
    p = tmp_path / "song.mp3"
    tagging.write_tags(p, "T" * 60, "А" * 50, "A" * 70, "2020", 123.4, None)
    tags = ID3(p)
    assert tags.version == (2, 3, 0)
    assert str(tags["TIT2"]) == "T" * 38
    assert str(tags["TPE1"]) == "А" * 30
    assert str(tags["TPE2"]) == str(tags["TPE1"])
    assert str(tags["TALB"]) == "A" * 38
    assert "..." not in str(tags["TIT2"])
    assert tags["TIT2"].encoding == 0
    assert tags["TPE1"].encoding == Encoding.UTF16  # UTF-16 for non-Latin
    assert str(tags["TLEN"]) == "123400"
    assert str(tags["TDRC"]) == "2020"


# ---- no song limit --------------------------------------------------
def test_no_song_limit(tmp_path):
    music = drives.ensure_music_dir(tmp_path)
    for i in range(135):
        (music / f"song_{i}.mp3").write_bytes(b"x")
    assert drives.count_songs(tmp_path) == 135
    download._check_card(tmp_path, 180)  # no artificial song cap
    assert not hasattr(drives, "MAX_SONGS")


# ---- cover to baseline JPEG -----------------------------------------
def test_cover_baseline_jpeg(tmp_path):
    src = make_progressive_jpeg(tmp_path / "progressive.jpg")
    out = tmp_path / "cover.jpg"
    assert is_progressive_jpeg(src.read_bytes())
    assert metadata.cover_to_baseline_jpeg(src.read_bytes(), out)
    data = out.read_bytes()
    assert not is_progressive_jpeg(data)
    with Image.open(out) as img:
        assert img.format == "JPEG"
        assert img.size == (300, 300)


# ---- duration check on a finished MP3 --------------------------------
def test_mp3_conversion_and_duration(tmp_path):
    wav = make_wav(tmp_path / "in.wav", 3.0)
    mp3 = tmp_path / "out.mp3"
    download.convert_to_mp3(wav, mp3)
    ok, actual = tagging.check_mp3_duration(mp3, 3.0)
    assert ok
    assert abs(actual - 3.0) <= 1.0
    info = MP3(mp3).info
    assert info.sample_rate == 44100
    assert info.channels == 2
    assert abs(info.bitrate - 192000) <= 1000  # Xing/Info header bytes add a few bits
    assert not tagging.check_mp3_duration(mp3, 30.0)[0]


# ---- fake removable drive full flow ----------------------------------
def test_full_flow_on_fake_removable_drive(tmp_path, monkeypatch):
    card = tmp_path / "fake_card"
    music = drives.ensure_music_dir(card)
    ipod = card / "ipod"
    ipod.mkdir()
    (ipod / "index.bin").write_bytes(b"DO NOT TOUCH")

    wav = make_wav(tmp_path / "source.wav", 2.0)
    cover = make_progressive_jpeg(tmp_path / "art.jpg")

    class FakeYDL:
        def __init__(self, opts):
            self.opts = opts
        def __enter__(self):
            return self
        def __exit__(self, *a):
            return False
        def extract_info(self, url, download=True):
            target = Path(self.opts["outtmpl"].replace("%(ext)s", "wav"))
            target.write_bytes(wav.read_bytes())
            for hook in self.opts.get("progress_hooks", []):
                hook({"status": "finished", "downloaded_bytes": target.stat().st_size})
            return {"id": "fake1", "title": "Artist - Song", "duration": 2.0,
                    "webpage_url": url, "thumbnail": "http://local/art.jpg"}

    monkeypatch.setattr("yt_dlp.YoutubeDL", FakeYDL)
    monkeypatch.setattr(download, "fetch_image", lambda _url, **_kw: cover.read_bytes())

    res = download.download_song(
        "https://example.invalid/watch?v=fake1",
        {"title": "Song Title", "artist": "Test Artist", "album": "Test Album",
         "year": "2024", "duration": 2.0, "thumbnail": "http://local/art.jpg"},
        card,
    )
    assert res["path"].is_file()
    assert res["path"].name == "Test Artist - Song Title.mp3"
    assert res["path"].parent == music
    assert (ipod / "index.bin").read_bytes() == b"DO NOT TOUCH"

    tags = tagging.read_tags(res["path"])
    assert tags["title"] == "Song Title"
    assert tags["artist"] == "Test Artist"
    assert tags["album"] == "Test Album"
    assert abs(tags["duration"] - 2.0) <= 1.0
    assert tags["cover"]
    assert not is_progressive_jpeg(tags["cover"])
    with Image.open(__import__("io").BytesIO(tags["cover"])) as img:
        assert img.size == (300, 300)
    id3 = ID3(res["path"])
    assert str(id3["TPE2"]) == "Test Artist"
    assert str(id3["TLEN"]).isdigit()
    allowed = {"TIT2", "TPE1", "TPE2", "TALB", "TLEN", "TDRC", "APIC:Cover"}
    assert set(id3.keys()) <= allowed

    # duplicate warning and explicit allow-duplicate
    with pytest.raises(download.DownloadError, match="Already on the card"):
        download.download_song("https://example.invalid/watch?v=fake1",
                               {"title": "Song Title", "artist": "Test Artist", "duration": 2.0}, card)
    res2 = download.download_song("https://example.invalid/watch?v=fake1",
                                  {"title": "Song Title", "artist": "Test Artist", "duration": 2.0},
                                  card, allow_duplicate=True)
    assert res2["path"].name == "Test Artist - Song Title (2).mp3"
    assert drives.count_songs(card) == 2
    assert sorted(p.name for p in card.iterdir()) == ["ipod", "music"]


# ---- album cover lookup & fast YouTube thumbnails --------------------
def test_itunes_album_lookup(monkeypatch):
    from core import search as search_mod

    class FakeResp:
        def raise_for_status(self):
            pass
        def json(self):
            return {"results": [{
                "trackName": "Shape of You (Official Music Video)",
                "artistName": "Ed Sheeran",
                "collectionName": "÷ (Deluxe)",
                "releaseDate": "2017-01-06T00:00:00Z",
                "artworkUrl100": "https://example.invalid/art/100x100bb.jpg",
            }]}

    monkeypatch.setattr(metadata.requests, "get", lambda *a, **kw: FakeResp())
    alb = metadata.album_lookup("Ed Sheeran", "Shape of You")
    assert alb["album"] == "÷ (Deluxe)"
    assert alb["year"] == "2017"
    assert alb["cover_url"].endswith("/400x400bb.jpg")
    assert alb["source"] == "iTunes"

    results = search_mod._entries_to_results([{
        "id": "abc1234567",
        "url": "https://www.youtube.com/watch?v=abc1234567",
        "title": "Ed Sheeran - Shape of You (Official Music Video)",
        "channel": "Ed Sheeran",
        "duration": 264,
        "thumbnails": [{"url": "https://i.ytimg.com/vi/abc1234567/maxresdefault.jpg"}],
    }], "YouTube", 10)
    assert len(results) == 1
    r = results[0]
    assert r.video_id == "abc1234567"
    assert r.thumbnail_small == "https://i.ytimg.com/vi/abc1234567/mqdefault.jpg"
    assert "Official Music Video" not in r.display_title
    assert "Shape of You" in r.display_title

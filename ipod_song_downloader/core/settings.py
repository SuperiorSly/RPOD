"""User settings stored in %APPDATA%\\iPodSongDownloader\\settings.json."""
from __future__ import annotations

import json
import logging
from dataclasses import asdict, dataclass

from .paths import SETTINGS_FILE, ensure_appdata

log = logging.getLogger(__name__)


@dataclass
class Settings:
    source: str = "YouTube"
    quality: str = "192 kbps CBR"
    normalize_volume: bool = False
    lookup_album: bool = True
    album_cover_auto: bool = True
    legal_accepted: bool = False
    last_drive: str = ""
    desktop_shortcut_offer_seen: bool = False


def load_settings() -> Settings:
    ensure_appdata()
    try:
        raw = json.loads(SETTINGS_FILE.read_text(encoding="utf-8"))
        if isinstance(raw, dict):
            known = {f for f in Settings.__dataclass_fields__}
            return Settings(**{k: v for k, v in raw.items() if k in known})
    except Exception as exc:
        log.warning("Could not read settings: %s", exc)
    return Settings()


def save_settings(s: Settings) -> None:
    ensure_appdata()
    try:
        SETTINGS_FILE.write_text(json.dumps(asdict(s), indent=2), encoding="utf-8")
    except Exception as exc:
        log.exception("Could not save settings: %s", exc)

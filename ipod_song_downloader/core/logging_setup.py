"""Logging to %APPDATA%\\iPodSongDownloader\\app.log."""
from __future__ import annotations

import logging
from logging.handlers import RotatingFileHandler

from .paths import LOG_FILE, ensure_appdata


def setup_logging() -> None:
    ensure_appdata()
    root = logging.getLogger()
    if root.handlers:
        return
    root.setLevel(logging.INFO)
    fh = RotatingFileHandler(LOG_FILE, maxBytes=2 * 1024 * 1024, backupCount=2, encoding="utf-8")
    fh.setFormatter(logging.Formatter("%(asctime)s %(levelname)s %(name)s: %(message)s"))
    root.addHandler(fh)

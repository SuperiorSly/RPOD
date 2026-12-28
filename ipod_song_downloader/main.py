"""Entry point for iPod Song Downloader."""
from __future__ import annotations

import logging
import sys
import traceback
from pathlib import Path

# Ensure the package directory is importable both from source and from PyInstaller.
ROOT = Path(__file__).resolve().parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from core.logging_setup import setup_logging  # noqa: E402
from core.paths import prefer_updated_ytdlp  # noqa: E402


def _selftest():
    """Optional headless check used to verify an installed copy (real search + download)."""
    import json
    import os

    from core import download, search
    from core.download import resolve_details
    from core.metadata import parse_ytdlp_info

    card = os.environ.get("IPOD_SONG_DOWNLOADER_TEST_DRIVE", "")
    if not card:
        raise SystemExit("Set IPOD_SONG_DOWNLOADER_TEST_DRIVE to a test folder.")
    query = os.environ.get("IPOD_SONG_DOWNLOADER_TEST_QUERY", "Für Elise Beethoven")
    results = search.search(query, "YouTube", limit=3)
    if not results:
        raise SystemExit("Search returned no results.")
    res = results[0]
    full = search.fetch_full_info(res.url)
    details = resolve_details(full, False)
    details["title"] = details["title"] or res.title
    details["artist"] = details["artist"] or res.channel
    details["duration"] = details["duration"] or res.duration
    out = download.download_song(res.url, details, card)
    print(json.dumps({
        "query": query,
        "results": len(results),
        "first_title": res.title,
        "file": str(out["path"]),
        "duration": out["duration"],
    }))


def main():
    setup_logging()
    log = logging.getLogger(__name__)
    prefer_updated_ytdlp()
    try:
        if "--selftest" in sys.argv:
            _selftest()
            return
        from ui.app import App
        app = App()
        app.mainloop()
    except Exception:
        tb = traceback.format_exc()
        log.error("Fatal startup error:\n%s", tb)
        try:
            import tkinter.messagebox as mb
            mb.showerror("iPod Song Downloader", "The program could not start.\nDetails were saved to app.log.")
        except Exception:
            print(tb, file=sys.stderr)
        raise


if __name__ == "__main__":
    main()

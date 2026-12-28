"""Main window for iPod Song Downloader."""
from __future__ import annotations

import io
import logging
import queue
import threading
import webbrowser
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

import customtkinter as ctk
from PIL import Image

from core import drives, download, search, yt_dlp_update
from core.download import friendly_error
from core.logging_setup import setup_logging
from core.metadata import (
    PATH_LIMIT, SONG_LIMIT, ARTIST_LIMIT, ALBUM_LIMIT, album_lookup,
    cached_thumb, cover_to_baseline_jpeg, fetch_image, format_duration,
    parse_ytdlp_info, safe_filename, truncate,
)
from core.paths import APPDATA_DIR, LOG_FILE, VERSION, icon_path, prefer_updated_ytdlp
from core.settings import Settings, load_settings, save_settings
from core.search import ALL_SOURCES, SOURCES
from core.tagging import read_tags, write_tags
from .details_panel import DetailsPanel
from .dialogs import FORMAT_TEXT, ask_legal, ask_text, ask_yes_no, show_message

log = logging.getLogger(__name__)


@dataclass
class Job:
    url: str
    details: dict
    status: str = "Waiting"
    pct: float = 0.0
    error: str = ""
    cancel: threading.Event = field(default_factory=threading.Event)
    frame: ctk.CTkFrame | None = None
    bar: ctk.CTkProgressBar | None = None
    status_label: ctk.CTkLabel | None = None
    action_btn: ctk.CTkButton | None = None
    out_path: Path | None = None


class App(ctk.CTk):
    def __init__(self):
        super().__init__()
        setup_logging()
        self.updated_version = prefer_updated_ytdlp()
        self.settings: Settings = load_settings()
        self.ui_queue: queue.Queue = queue.Queue()
        self.jobs: list[Job] = []
        self.jobs_lock = threading.Lock()
        self.queue_running = False
        self.drives: list[drives.DriveInfo] = []
        self.card_letter: str | None = None
        self.results: dict[str, list[search.SearchResult]] = {"Search": [], "Search all sources": []}
        self.selected_result: search.SearchResult | None = None
        self.detail_gen = 0
        self._auto_values: tuple[str, str, str] = ("", "", "")
        self.editing_path: Path | None = None
        self.thumb_cache: dict[str, ctk.CTkImage] = {}
        self.thumb_refs: dict[str, object] = {}
        self.thumb_executor = ThreadPoolExecutor(max_workers=8, thread_name_prefix="thumb")
        self.thumb_pending: set[str] = set()

        ctk.set_appearance_mode("dark")
        # Midnight blue theme: easy on the eyes, soft contrast.
        self._setup_midnight_theme()
        self.title(f"iPod Song Downloader  v{VERSION}")
        self.geometry("1200x780")
        self.minsize(1020, 680)
        try:
            ico = icon_path()
            if ico.is_file():
                self.iconbitmap(str(ico))
        except Exception as exc:
            log.debug("Icon load failed: %s", exc)

        self.grid_columnconfigure(0, weight=1)
        self.grid_rowconfigure(2, weight=1)
        self._build_top()
        self._build_card_bar()
        self._build_main()
        self._build_bottom()
        self._refresh_drives()
        self.after(100, self._poll_ui)
        self.after(2000, self._poll_drives)
        self.after(250, self._startup_tasks)
        self.protocol("WM_DELETE_WINDOW", self._on_close)

    # ------------------------- midnight blue theme -------------------------
    def _setup_midnight_theme(self):
        """Apply a calm midnight blue color theme to CustomTkinter widgets."""
        ctk.set_default_color_theme("blue")
        mgr = ctk.ThemeManager
        mgr.theme["CTk"]["fg_color"] = ("#0c0d1a", "#0c0d1a")
        mgr.theme["CTkToplevel"]["fg_color"] = ("#0c0d1a", "#0c0d1a")
        mgr.theme["CTkFrame"]["fg_color"] = ("#121426", "#121426")
        mgr.theme["CTkFrame"]["top_fg_color"] = ("#0f1120", "#0f1120")
        mgr.theme["CTkFrame"]["border_color"] = ("#2a3b5c", "#2a3b5c")
        mgr.theme["CTkScrollableFrame"]["fg_color"] = ("#0f1120", "#0f1120")
        mgr.theme["CTkSegmentedButton"]["fg_color"] = ("#121426", "#121426")
        mgr.theme["CTkSegmentedButton"]["unselected_color"] = ("#1a1c2e", "#1a1c2e")
        mgr.theme["CTkSegmentedButton"]["unselected_hover_color"] = ("#2a3b5c", "#2a3b5c")
        mgr.theme["CTkSegmentedButton"]["selected_color"] = ("#2a3b5c", "#2a3b5c")
        mgr.theme["CTkSegmentedButton"]["selected_hover_color"] = ("#3a4f7c", "#3a4f7c")
        mgr.theme["CTkSegmentedButton"]["text_color"] = ("#e8eaf2", "#e8eaf2")
        mgr.theme["CTkButton"]["fg_color"] = ("#2a3b5c", "#2a3b5c")
        mgr.theme["CTkButton"]["hover_color"] = ("#3a4f7c", "#3a4f7c")
        mgr.theme["CTkButton"]["text_color"] = ("#ffffff", "#ffffff")
        mgr.theme["CTkEntry"]["fg_color"] = ("#1a1c2e", "#1a1c2e")
        mgr.theme["CTkEntry"]["border_color"] = ("#3a4f7c", "#3a4f7c")
        mgr.theme["CTkEntry"]["text_color"] = ("#e8eaf2", "#e8eaf2")
        mgr.theme["CTkComboBox"]["fg_color"] = ("#1a1c2e", "#1a1c2e")
        mgr.theme["CTkComboBox"]["button_color"] = ("#2a3b5c", "#2a3b5c")
        mgr.theme["CTkComboBox"]["button_hover_color"] = ("#3a4f7c", "#3a4f7c")
        mgr.theme["CTkComboBox"]["border_color"] = ("#3a4f7c", "#3a4f7c")
        mgr.theme["CTkComboBox"]["text_color"] = ("#e8eaf2", "#e8eaf2")
        mgr.theme["CTkCheckBox"]["fg_color"] = ("#2a3b5c", "#2a3b5c")
        mgr.theme["CTkCheckBox"]["hover_color"] = ("#3a4f7c", "#3a4f7c")
        mgr.theme["CTkCheckBox"]["border_color"] = ("#3a4f7c", "#3a4f7c")
        mgr.theme["CTkCheckBox"]["text_color"] = ("#e8eaf2", "#e8eaf2")
        mgr.theme["CTkProgressBar"]["fg_color"] = ("#1a1c2e", "#1a1c2e")
        mgr.theme["CTkProgressBar"]["border_color"] = ("#3a4f7c", "#3a4f7c")
        mgr.theme["CTkProgressBar"]["progress_color"] = ("#4a6fa5", "#4a6fa5")
        mgr.theme["CTkLabel"]["text_color"] = ("#e8eaf2", "#e8eaf2")
        mgr.theme["CTkScrollbar"]["button_color"] = ("#2a3b5c", "#2a3b5c")
        mgr.theme["CTkScrollbar"]["button_hover_color"] = ("#3a4f7c", "#3a4f7c")
        mgr.theme["CTkScrollbar"]["fg_color"] = ("#0f1120", "#0f1120")

    # ------------------------- UI construction -------------------------
    def _build_top(self):
        top = ctk.CTkFrame(self, fg_color="#121426", corner_radius=10)
        top.grid(row=0, column=0, sticky="ew", padx=12, pady=(12, 6))
        top.grid_columnconfigure(1, weight=1)
        ctk.CTkLabel(top, text="♪  iPod Song Downloader", font=ctk.CTkFont(size=17, weight="bold")).grid(
            row=0, column=0, padx=(16, 12), pady=(10, 2), sticky="w")
        self.loading_var = ctk.StringVar(value="")
        ctk.CTkLabel(top, textvariable=self.loading_var, font=ctk.CTkFont(size=12),
                     text_color="#7bb3d8").grid(row=0, column=2, padx=12, pady=(10, 2), sticky="e")
        # Non-blocking startup update ask; never stalls cover/thumbnail loading.
        self.update_btn = ctk.CTkButton(top, text="Update now?", width=110, height=26,
                                        fg_color="#b58a2a", hover_color="#cfa143",
                                        command=self._manual_update)
        self.update_btn.grid(row=0, column=3, padx=(0, 16), pady=(10, 2), sticky="e")
        self.update_btn.grid_remove()

        self.source_var = ctk.StringVar(value=self.settings.source if self.settings.source in SOURCES + [ALL_SOURCES] else "YouTube")
        self.source_combo = ctk.CTkComboBox(top, variable=self.source_var,
                                            values=SOURCES + [ALL_SOURCES], width=175)
        self.source_combo.grid(row=1, column=0, padx=(16, 8), pady=(0, 12), sticky="w")
        self.source_combo.configure(command=self._save_source)

        self.query_var = ctk.StringVar()
        self.query_entry = ctk.CTkEntry(top, textvariable=self.query_var,
                                        placeholder_text="Search for a song or artist, or paste a link...")
        self.query_entry.grid(row=1, column=1, padx=4, pady=(0, 12), sticky="ew")
        self.query_entry.bind("<Return>", lambda _e: self.do_search())
        ctk.CTkButton(top, text="Search", width=110, command=self.do_search).grid(
            row=1, column=2, padx=(8, 16), pady=(0, 12), sticky="e")

    def _build_card_bar(self):
        bar = ctk.CTkFrame(self, fg_color="#121426", corner_radius=10)
        bar.grid(row=1, column=0, sticky="ew", padx=12, pady=4)
        bar.grid_columnconfigure(3, weight=1)

        ctk.CTkLabel(bar, text="SD card:", font=ctk.CTkFont(size=13, weight="bold")).grid(
            row=0, column=0, padx=(14, 6), pady=10, sticky="w")
        self.drive_var = ctk.StringVar(value="No removable drive found")
        self.drive_combo = ctk.CTkComboBox(bar, variable=self.drive_var, values=[], width=340,
                                           command=self._on_drive_selected)
        self.drive_combo.grid(row=0, column=1, padx=4, pady=10, sticky="w")
        ctk.CTkButton(bar, text="Refresh", width=85, command=lambda: self._refresh_drives(refresh_library=True)).grid(
            row=0, column=2, padx=6, pady=10, sticky="w")
        ctk.CTkButton(bar, text="Eject safely", width=110, fg_color="#2a3b5c", command=self._eject).grid(
            row=0, column=3, padx=6, pady=10, sticky="w")

        self.count_var = ctk.StringVar(value="0 songs")
        ctk.CTkLabel(bar, textvariable=self.count_var, font=ctk.CTkFont(size=13, weight="bold")).grid(
            row=0, column=4, padx=(8, 14), pady=10, sticky="e")
        self.free_var = ctk.StringVar(value="")
        ctk.CTkLabel(bar, textvariable=self.free_var, font=ctk.CTkFont(size=12),
                     text_color="#8a94b0").grid(row=0, column=5, padx=(0, 14), pady=10, sticky="e")

        self.free_bar = ctk.CTkProgressBar(bar, height=8)
        self.free_bar.grid(row=1, column=0, columnspan=6, padx=14, pady=(0, 8), sticky="ew")
        self.free_bar.set(0)

        self.banner_var = ctk.StringVar(value="")
        self.banner = ctk.CTkLabel(bar, textvariable=self.banner_var, font=ctk.CTkFont(size=12, weight="bold"),
                                   text_color="#e8c06a")
        self.banner.grid(row=2, column=0, columnspan=4, padx=14, pady=(0, 8), sticky="w")
        self.format_btn = ctk.CTkButton(bar, text="How to format", width=130, height=24,
                                        fg_color="#b58a2a", command=lambda: show_message(
                                            self, "How to format your SD card", FORMAT_TEXT, 560, 380))
        self.format_btn.grid(row=2, column=4, columnspan=2, padx=10, pady=(0, 8), sticky="e")
        self.format_btn.grid_remove()

    def _build_main(self):
        body = ctk.CTkFrame(self, fg_color="transparent")
        body.grid(row=2, column=0, sticky="nsew", padx=12, pady=4)
        body.grid_columnconfigure(0, weight=1)
        body.grid_columnconfigure(1, weight=0)
        body.grid_rowconfigure(0, weight=1)

        self.tabs = ctk.CTkTabview(body, corner_radius=10)
        self.tabs.grid(row=0, column=0, sticky="nsew")
        for name in ("Search", "Search all sources", "On the card", "Queue", "Settings"):
            self.tabs.add(name)
        self.tabs.set("Search")

        self.results_frames = {}
        for name in ("Search", "Search all sources"):
            f = self._make_results_tab(self.tabs.tab(name), show_source=(name == ALL_SOURCES))
            self.results_frames[name] = f
        self.library_frame = self._make_library_tab(self.tabs.tab("On the card"))
        self.queue_frame = self._make_queue_tab(self.tabs.tab("Queue"))
        self._make_settings_tab(self.tabs.tab("Settings"))

        self.details = DetailsPanel(
            body,
            on_download=self._download_from_details,
            on_save=self._save_card_details,
            on_change_cover=self._choose_new_cover,
            on_cover_pref_change=self._on_cover_pref_change,
            fg_color="#121426",
            corner_radius=10,
        )
        self.details.grid(row=0, column=1, sticky="nsew", padx=(12, 0))
        self.details.album_cover_var.set(self.settings.album_cover_auto)

    def _make_results_tab(self, tab, show_source: bool):
        tab.grid_columnconfigure(0, weight=1)
        tab.grid_rowconfigure(1, weight=1)
        head = ctk.CTkFrame(tab, fg_color="transparent")
        head.grid(row=0, column=0, sticky="ew", padx=10, pady=(10, 4))
        info = ctk.CTkLabel(head, text="Results will appear here.", font=ctk.CTkFont(size=12),
                            text_color="#8a94b0")
        info.pack(side="left")
        varsel = ctk.BooleanVar(value=False)
        def toggle_all():
            for item in self.results_frames[ALL_SOURCES if show_source else "Search"]["vars"]:
                item.set(varsel.get())
        ctk.CTkCheckBox(head, text="Select all", variable=varsel, command=toggle_all,
                        width=100).pack(side="right", padx=6)
        ctk.CTkButton(head, text="Download selected", width=145, command=lambda: self._download_selected(
            ALL_SOURCES if show_source else "Search")).pack(side="right", padx=6)
        scroll = ctk.CTkScrollableFrame(tab, fg_color="transparent")
        scroll.grid(row=1, column=0, sticky="nsew", padx=10, pady=(0, 10))
        scroll.grid_columnconfigure(0, weight=1)
        return {"scroll": scroll, "info": info, "vars": [], "sel": varsel, "show_source": show_source}

    def _make_library_tab(self, tab):
        tab.grid_columnconfigure(0, weight=1)
        tab.grid_rowconfigure(1, weight=1)
        head = ctk.CTkFrame(tab, fg_color="transparent")
        head.grid(row=0, column=0, sticky="ew", padx=10, pady=(10, 4))
        self.library_info = ctk.CTkLabel(head, text="Select an SD card to see songs on it.",
                                         font=ctk.CTkFont(size=12), text_color="#8a94b0")
        self.library_info.pack(side="left")
        ctk.CTkButton(head, text="Refresh list", width=110, command=self.refresh_library).pack(side="right")
        scroll = ctk.CTkScrollableFrame(tab, fg_color="transparent")
        scroll.grid(row=1, column=0, sticky="nsew", padx=10, pady=(0, 10))
        scroll.grid_columnconfigure(0, weight=1)
        return scroll

    def _make_queue_tab(self, tab):
        tab.grid_columnconfigure(0, weight=1)
        tab.grid_rowconfigure(2, weight=1)
        head = ctk.CTkFrame(tab, fg_color="transparent")
        head.grid(row=0, column=0, sticky="ew", padx=10, pady=(10, 4))
        self.overall_var = ctk.StringVar(value="No downloads yet.")
        ctk.CTkLabel(head, textvariable=self.overall_var, font=ctk.CTkFont(size=13, weight="bold")).pack(side="left")
        ctk.CTkButton(head, text="Clear finished", width=115, fg_color="#2a3b5c", command=self._clear_finished).pack(side="right", padx=6)
        ctk.CTkButton(head, text="Cancel all", width=100, fg_color="#7a2a2a", command=self._cancel_all).pack(side="right", padx=6)
        self.overall_bar = ctk.CTkProgressBar(tab, height=10)
        self.overall_bar.grid(row=1, column=0, sticky="ew", padx=10, pady=(0, 6))
        self.overall_bar.set(0)
        scroll = ctk.CTkScrollableFrame(tab, fg_color="transparent")
        scroll.grid(row=2, column=0, sticky="nsew", padx=10, pady=(0, 10))
        scroll.grid_columnconfigure(0, weight=1)
        return scroll

    def _make_settings_tab(self, tab):
        tab.grid_columnconfigure(0, weight=1)
        card = ctk.CTkFrame(tab, fg_color="#121426", corner_radius=10)
        card.grid(row=0, column=0, sticky="ew", padx=14, pady=14)
        card.grid_columnconfigure(1, weight=1)
        ctk.CTkLabel(card, text="Settings", font=ctk.CTkFont(size=17, weight="bold")).grid(
            row=0, column=0, columnspan=2, sticky="w", padx=16, pady=(14, 10))

        ctk.CTkLabel(card, text="Output quality").grid(row=1, column=0, sticky="w", padx=16, pady=8)
        self.quality_var = ctk.StringVar(value=self.settings.quality if self.settings.quality in download.QUALITY_BITRATES else "192 kbps CBR")
        q = ctk.CTkComboBox(card, variable=self.quality_var, values=list(download.QUALITY_BITRATES.keys()), width=220,
                            command=lambda _v: self._save_settings())
        q.grid(row=1, column=1, sticky="w", pady=8)

        self.norm_var = ctk.BooleanVar(value=self.settings.normalize_volume)
        ctk.CTkCheckBox(card, text="Normalize volume (ffmpeg loudnorm)", variable=self.norm_var,
                        command=self._save_settings).grid(row=2, column=0, columnspan=2, sticky="w", padx=16, pady=8)

        self.lookup_settings_var = ctk.BooleanVar(value=self.settings.album_cover_auto)
        ctk.CTkCheckBox(card, text="Find album covers automatically (not video thumbnails)",
                        variable=self.lookup_settings_var, command=self._sync_lookup).grid(
            row=3, column=0, columnspan=2, sticky="w", padx=16, pady=8)

        ctk.CTkLabel(card, text="Updates", font=ctk.CTkFont(size=15, weight="bold")).grid(
            row=4, column=0, columnspan=2, sticky="w", padx=16, pady=(20, 4))
        self.version_var = ctk.StringVar(value=f"yt-dlp {yt_dlp_update.current_version()}")
        ctk.CTkLabel(card, textvariable=self.version_var).grid(row=5, column=0, columnspan=2, sticky="w", padx=16)
        ctk.CTkButton(card, text="Update downloader", width=180, command=self._manual_update).grid(
            row=6, column=0, columnspan=2, sticky="w", padx=16, pady=(8, 16))
        ctk.CTkLabel(card, text=f"Settings & log: {APPDATA_DIR}", font=ctk.CTkFont(size=11),
                     text_color="#8a94b0").grid(row=7, column=0, columnspan=2, sticky="w", padx=16, pady=(0, 14))

    def _build_bottom(self):
        self.status_var = ctk.StringVar(value="Insert the SD card into the reader, then search for a song.")
        ctk.CTkLabel(self, textvariable=self.status_var, font=ctk.CTkFont(size=12),
                     text_color="#8a94b0", anchor="w").grid(row=3, column=0, sticky="ew", padx=16, pady=(4, 10))

    # ------------------------- async helpers -------------------------
    def call_later(self, fn, *args):
        self.ui_queue.put((fn, args))

    def run_async(self, fn, on_ok=None, on_err=None):
        def wrapper():
            try:
                res = fn()
            except Exception as exc:
                log.exception("Background task failed: %s", exc)
                if on_err:
                    self.call_later(on_err, exc)
                else:
                    self.call_later(self._show_error, friendly_error(exc))
            else:
                if on_ok:
                    self.call_later(on_ok, res)
        threading.Thread(target=wrapper, daemon=True).start()

    def _poll_ui(self):
        try:
            while True:
                fn, args = self.ui_queue.get_nowait()
                try:
                    fn(*args)
                except Exception as exc:
                    if "application has been destroyed" in str(exc) or "invalid command name" in str(exc):
                        continue
                    log.exception("UI update failed: %s", exc)
        except queue.Empty:
            pass
        self.after(80, self._poll_ui)

    def _show_error(self, msg: str):
        self.loading_var.set("")
        self.status_var.set(msg)
        show_message(self, "Error", msg, 500, 200)

    def _status(self, msg: str):
        self.status_var.set(msg)

    # ------------------------- startup -------------------------
    def _startup_tasks(self):
        if not self.settings.legal_accepted:
            ok = ask_legal(self)
            if ok:
                self.settings.legal_accepted = True
                save_settings(self.settings)
        if self.updated_version:
            self.version_var.set(f"yt-dlp {self.updated_version} (updated)")
        self.run_async(yt_dlp_update.update_available, self._startup_update_check, lambda _e: None)

    def _startup_update_check(self, res: tuple[bool, str, str]):
        available, cur, latest = res
        if not available:
            return
        # Ask without a modal popup so covers and thumbnails keep loading smoothly.
        self.loading_var.set(f"yt-dlp {cur} → {latest} available")
        self.update_btn.grid()
        self._status(f"yt-dlp {latest} is available. Click 'Update now?' to keep YouTube downloads working.")

    def _on_close(self):
        download.stop_preview()
        for j in self.jobs:
            j.cancel.set()
        try:
            self.thumb_executor.shutdown(wait=False, cancel_futures=True)
        except Exception:
            pass
        self.destroy()

    # ------------------------- drives -------------------------
    def _current_drive(self) -> drives.DriveInfo | None:
        if not self.card_letter:
            return None
        d = drives.get_drive(self.card_letter)
        if not d:
            self._refresh_drives()
            return None
        return d

    def _poll_drives(self):
        before = tuple(d.letter for d in self.drives)
        self._refresh_drives()
        now = tuple(d.letter for d in self.drives)
        if before != now:
            log.info("Removable drives changed: %s -> %s", before, now)
            self.refresh_library()
        self.after(2000, self._poll_drives)

    def _refresh_drives(self, refresh_library: bool = False):
        self.drives = drives.list_removable_drives()
        values = [d.display for d in self.drives]
        self.drive_combo.configure(values=values or ["No removable drive found"])
        prev = self.card_letter
        if len(self.drives) == 1:
            self.card_letter = self.drives[0].letter
        elif prev and any(d.letter == prev for d in self.drives):
            self.card_letter = prev
        elif self.drives:
            self.card_letter = self.drives[0].letter
        else:
            self.card_letter = None
        selected = next((d for d in self.drives if d.letter == self.card_letter), None)
        self.drive_var.set(selected.display if selected else "No removable drive found")
        if selected and self.settings.last_drive != selected.letter:
            self.settings.last_drive = selected.letter
            save_settings(self.settings)

        if not selected:
            self.banner_var.set("Insert the SD card into the reader")
            self.format_btn.grid_remove()
            self.free_var.set("")
            self.free_bar.set(0)
            self.count_var.set("0 songs")
        else:
            self.banner_var.set("")
            if not drives.is_fat32(selected):
                self.banner_var.set(f"Warning: {selected.letter} is {selected.fstype or 'unknown'} — the iPod needs FAT32")
                self.format_btn.grid()
            else:
                self.format_btn.grid_remove()
            total = max(1, selected.total)
            self.free_bar.set(selected.free / total)
            self.free_var.set(f"{drives.fmt_size(selected.free)} free of {drives.fmt_size(selected.total)}")
            try:
                cnt = drives.count_songs(selected.root)
            except OSError:
                cnt = 0
            self.count_var.set(f"{cnt} songs")
        if refresh_library:
            self.refresh_library()

    def _on_drive_selected(self, value: str):
        d = next((x for x in self.drives if x.display == value), None)
        if d:
            self.card_letter = d.letter
            self._refresh_drives(refresh_library=True)

    def _eject(self):
        d = self._current_drive()
        if not d:
            return
        ok, msg = drives.eject_drive(d.letter)
        show_message(self, "Eject SD card", msg, 460, 160)
        self._refresh_drives(refresh_library=True)

    # ------------------------- search -------------------------
    def _save_source(self, _value=None):
        self.settings.source = self.source_var.get()
        save_settings(self.settings)

    def do_search(self):
        query = self.query_var.get().strip()
        source = self.source_var.get()
        if not query:
            self._status("Type a song name, artist, or paste a link first.")
            return
        self._save_source()
        self.tabs.set("Search" if source != ALL_SOURCES else ALL_SOURCES)
        self.loading_var.set("Searching...")
        self._status(f"Searching {source} for '{query}'...")
        self.run_async(lambda: search.search(query, source),
                       lambda res: self._show_results(source, res),
                       lambda e: (self.loading_var.set(""),
                                  self._show_error(friendly_error(e))))

    def _show_results(self, source: str, results: list[search.SearchResult]):
        self.loading_var.set("")
        tabname = "Search" if source != ALL_SOURCES else ALL_SOURCES
        self.results[tabname] = results
        f = self.results_frames[tabname]
        for w in f["scroll"].winfo_children():
            w.destroy()
        f["vars"] = []
        f["sel"].set(False)
        f["info"].configure(text=f"{len(results)} results from {source}" if results else "No results found. Try another search.")
        for res in results:
            self._add_result_row(f, res)
        self._status(f"{len(results)} results from {source}. Click a result to edit its details before downloading.")

    def _thumb_image(self, url: str, video_id: str = "", size=(56, 56)):
        if not url and not video_id:
            return None
        key = f"{video_id or url}:{size}"
        if key in self.thumb_cache:
            return self.thumb_cache[key]
        # Disk cache hit: show immediately without waiting for a network request.
        if video_id:
            raw = cached_thumb(video_id)
            if raw:
                self._cache_thumb(key, raw, size)
                return self.thumb_cache.get(key)
        if key not in self.thumb_pending:
            self.thumb_pending.add(key)
            self.thumb_executor.submit(self._load_thumb, key, url, size, video_id)
        return None

    def _load_thumb(self, key: str, url: str, size, video_id: str):
        try:
            if video_id:
                raw = search.fetch_thumb(video_id)
            else:
                raw = fetch_image(url, timeout=4)
            if raw:
                self.call_later(self._cache_thumb, key, raw, size)
        finally:
            self.thumb_pending.discard(key)

    def _cache_thumb(self, key: str, raw: bytes | None, size):
        if not raw:
            return
        try:
            img = Image.open(io.BytesIO(raw)).convert("RGB")
            w, h = img.size
            side = min(w, h)
            img = img.crop(((w - side) // 2, (h - side) // 2, (w + side) // 2, (h + side) // 2)).resize(size, Image.Resampling.LANCZOS)
            self.thumb_cache[key] = ctk.CTkImage(light_image=img, dark_image=img, size=size)
            for lbl, k in list(self.thumb_refs.items()):
                if k == key:
                    try:
                        lbl.configure(image=self.thumb_cache[key], text="")
                    except Exception:
                        pass
        except Exception:
            pass

    def _add_result_row(self, f: dict, res: search.SearchResult):
        row = ctk.CTkFrame(f["scroll"], fg_color="#121426", corner_radius=8)
        row.pack(fill="x", padx=2, pady=4)
        row.grid_columnconfigure(2, weight=1)

        thumb = ctk.CTkLabel(row, text="♪", width=56, height=56, fg_color="#1a1c33", corner_radius=6)
        thumb.grid(row=0, column=0, padx=(10, 8), pady=8)
        # Fast cached YouTube mqdefault thumbnail (disk + memory cache).
        thumb_url = getattr(res, "thumbnail_small", "") or res.thumbnail
        video_id = getattr(res, "video_id", "") or ""
        key = f"{video_id or thumb_url}:{(56, 56)}"
        self.thumb_refs[str(id(thumb))] = key
        cached = self._thumb_image(thumb_url, video_id)
        if cached:
            thumb.configure(image=cached, text="")

        var = ctk.BooleanVar(value=False)
        f["vars"].append(var)
        ctk.CTkCheckBox(row, text="", variable=var, width=28).grid(row=0, column=1, padx=(0, 4))

        mid = ctk.CTkFrame(row, fg_color="transparent")
        mid.grid(row=0, column=2, sticky="ew", padx=4, pady=6)
        title_btn = ctk.CTkButton(mid, text=res.display_title or res.title, anchor="w", fg_color="transparent",
                                  hover_color="#1a1c33", font=ctk.CTkFont(size=13, weight="bold"))
        title_btn.pack(fill="x")
        title_btn.configure(command=lambda r=res: self.select_result(r, f))
        meta = "  •  ".join(x for x in (res.channel, res.duration_text, res.views_text) if x)
        if f["show_source"]:
            meta = f"[{res.source}]  " + meta
        ctk.CTkLabel(mid, text=meta, font=ctk.CTkFont(size=11), text_color="#8a94b0", anchor="w").pack(fill="x")

        ctk.CTkButton(row, text="Play 30 s", width=90, height=30, fg_color="#2a3b5c",
                      command=lambda r=res: self.run_async(lambda: download.preview_30s(r.url))).grid(
            row=0, column=3, padx=6, pady=8)
        ctk.CTkButton(row, text="Download", width=105, height=30,
                      command=lambda r=res: self._queue_one_from_result(r)).grid(row=0, column=4, padx=(0, 10), pady=8)

    def _start_album_cover_lookup(self, gen: int, artist: str, title: str):
        """Automatically find the album and its cover (iTunes first, Cover Art Archive fallback)."""
        def lookup():
            try:
                return album_lookup(artist, title)
            except Exception as exc:
                log.debug("Album lookup failed: %s", exc)
                return {}

        def apply(alb: dict):
            if gen != self.detail_gen or not alb:
                return
            if alb.get("album") and not self.details.album_var.get():
                self.details.album_var.set(truncate(alb["album"], ALBUM_LIMIT))
            if alb.get("year") and not self.details._year:
                self.details._year = alb["year"]
            self._auto_values = (self.details.title_var.get(), self.details.artist_var.get(), self.details.album_var.get())
            cover_url = alb.get("cover_url") or ""
            if not cover_url:
                self.details.set_status("No album cover found — using the video thumbnail.")
                return
            self.details._cover_url = cover_url

            def fetch():
                return fetch_image(cover_url, timeout=6)

            def show_cover(raw: bytes | None):
                if gen != self.detail_gen or not raw:
                    return
                self.details.set_album_cover(raw, cover_url)
                album = self.details.album_var.get()
                self.details.set_status(f"Album cover found{': ' + album if album else ''}.")

            self.run_async(fetch, show_cover, lambda _e: None)

        self.run_async(lookup, apply)

    def _on_cover_pref_change(self, use_album: bool):
        self.settings.album_cover_auto = use_album
        self.settings.lookup_album = use_album
        save_settings(self.settings)
        self.lookup_settings_var.set(use_album)
        if use_album and self.selected_result and not self.details._album_cover_raw:
            self._start_album_cover_lookup(self.detail_gen,
                                           self.details.artist_var.get() or self.selected_result.channel,
                                           self.details.title_var.get() or self.selected_result.title)

    def select_result(self, res: search.SearchResult, _f=None):
        self.detail_gen += 1
        gen = self.detail_gen
        self.selected_result = res
        self.editing_path = None
        self.details.set_mode("search")
        d = parse_ytdlp_info(res.info)
        details = {
            "title": d["title"] or res.display_title or res.title,
            "artist": d["artist"] or res.channel,
            "album": d["album"],
            "year": d["year"],
            "duration": res.duration or d["duration"],
            "thumbnail": res.thumbnail_small or res.thumbnail,
            "album_cover": self.settings.album_cover_auto,
        }
        self.details.set_details(details, status="Finding album cover..." if self.settings.album_cover_auto else "Loading details...")
        self._auto_values = (self.details.title_var.get(), self.details.artist_var.get(), self.details.album_var.get())

        # Fast video thumbnail (used when album cover is off or unavailable).
        thumb_url = res.thumbnail_small or res.thumbnail
        def get_thumb():
            if res.video_id:
                return search.fetch_thumb(res.video_id)
            return fetch_image(thumb_url, timeout=4)
        self.run_async(get_thumb,
                       lambda raw: gen == self.detail_gen and raw and self.details.set_thumbnail(raw, thumb_url),
                       lambda _e: None)

        # Automatically identify the album and use its cover instead of the video thumbnail.
        if self.details.album_cover_var.get():
            self._start_album_cover_lookup(gen, details["artist"], details["title"])

        from core.download import resolve_details
        def enrich_safe():
            try:
                full = search.fetch_full_info(res.url) if res.source != "Paste a link" else res.info
                return resolve_details(full, False)
            except Exception as exc:
                log.debug("Details enrichment failed: %s", exc)
                return None

        self.run_async(enrich_safe, lambda info: self._apply_enrichment(gen, info))
        self._status("Check the song details on the right, then click Download.")

    def _apply_enrichment(self, gen: int, info: dict | None):
        if gen != self.detail_gen or not info:
            return
        auto_t, auto_a, auto_al = self._auto_values
        if info.get("title") and (self.details.title_var.get() == auto_t or not self.details.title_var.get()):
            self.details.title_var.set(truncate(info["title"], SONG_LIMIT))
        if info.get("artist") and (self.details.artist_var.get() == auto_a or not self.details.artist_var.get()):
            self.details.artist_var.set(truncate(info["artist"], ARTIST_LIMIT))
        if info.get("album") and (self.details.album_var.get() == auto_al or not self.details.album_var.get()):
            self.details.album_var.set(truncate(info["album"], ALBUM_LIMIT))
        if info.get("duration"):
            self.details._duration = info["duration"]
            self.details.duration_var.set(format_duration(info["duration"]))
        if info.get("year"):
            self.details._year = info["year"]
        self._auto_values = (self.details.title_var.get(), self.details.artist_var.get(), self.details.album_var.get())
        # Do not replace an already found album cover with the video thumbnail.
        if not self.details.album_cover_var.get() and not self.details._thumb_raw:
            cover = info.get("thumbnail") or ""
            if cover:
                self.details._thumbnail = cover
                self.run_async(lambda: fetch_image(cover, timeout=4),
                               lambda raw: gen == self.detail_gen and raw and self.details.set_thumbnail(raw, cover),
                               lambda _e: None)
        self.details.set_status("Album cover ready — edit anything before downloading."
                                if self.details._album_cover_raw else
                                "Details ready — edit anything before downloading.")

    def _download_from_details(self):
        if self.selected_result:
            self.enqueue_downloads([(self.selected_result.url, self.details.get_details())])
        elif self.editing_path:
            self._save_card_details()

    def _download_selected(self, tabname: str):
        f = self.results_frames[tabname]
        chosen = [r for r, v in zip(self.results[tabname], f["vars"]) if v.get()]
        if not chosen:
            self._status("Tick the boxes next to the songs you want to download.")
            return
        items = []
        for res in chosen:
            d = parse_ytdlp_info(res.info)
            items.append((res.url, {
                "title": d["title"] or res.display_title or res.title,
                "artist": d["artist"] or res.channel,
                "album": d["album"],
                "year": d["year"],
                "duration": res.duration or d["duration"],
                "thumbnail": res.thumbnail_small or res.thumbnail,
                "auto_album_cover": self.settings.album_cover_auto,
            }))
        self.enqueue_downloads(items)

    def _queue_one_from_result(self, res: search.SearchResult):
        d = parse_ytdlp_info(res.info)
        details = {
            "title": d["title"] or res.display_title or res.title,
            "artist": d["artist"] or res.channel,
            "album": d["album"],
            "year": d["year"],
            "duration": res.duration or d["duration"],
            "thumbnail": res.thumbnail_small or res.thumbnail,
            "auto_album_cover": self.settings.album_cover_auto,
        }
        if self.selected_result and self.selected_result.url == res.url and self.details.title_var.get():
            details = self.details.get_details()
        self.enqueue_downloads([(res.url, details)])

    # ------------------------- download queue -------------------------
    def enqueue_downloads(self, items: list[tuple[str, dict]], allow_duplicate: bool = False):
        d = self._current_drive()
        if not d:
            show_message(self, "No SD card", "Insert the SD card into the reader first.", 420, 150)
            return
        self.tabs.set("Queue")
        accepted = []
        for url, det in items:
            if not allow_duplicate:
                try:
                    dup = download.check_duplicate(d.root, det.get("title", ""), det.get("artist", ""))
                except OSError:
                    dup = None
                if dup:
                    if not ask_yes_no(self, "Song already on the card",
                                      f"'{det.get('title')}' by '{det.get('artist')}' is already on the card as:\n{dup.name}\n\nDownload anyway?"):
                        continue
            accepted.append((url, det))
        if not accepted:
            self._status("Nothing added to the queue.")
            return
        for url, det in accepted:
            job = Job(url=url, details=det)
            with self.jobs_lock:
                self.jobs.append(job)
            self.call_later(self._add_job_row, job)
        self._update_overall()
        if not self.queue_running:
            self.queue_running = True
            threading.Thread(target=self._queue_loop, daemon=True).start()

    def _add_job_row(self, job: Job):
        row = ctk.CTkFrame(self.queue_frame, fg_color="#121426", corner_radius=8)
        row.pack(fill="x", padx=2, pady=4)
        row.grid_columnconfigure(0, weight=1)
        title = f"{job.details.get('artist', '')} - {job.details.get('title', '')}".strip(" -")
        ctk.CTkLabel(row, text=title or "Song", font=ctk.CTkFont(size=13, weight="bold"),
                     anchor="w").grid(row=0, column=0, sticky="ew", padx=12, pady=(8, 0))
        lbl = ctk.CTkLabel(row, text="Waiting", font=ctk.CTkFont(size=11), text_color="#8a94b0", anchor="w")
        lbl.grid(row=1, column=0, sticky="ew", padx=12, pady=(0, 4))
        bar = ctk.CTkProgressBar(row, height=8)
        bar.grid(row=2, column=0, sticky="ew", padx=12, pady=(0, 8))
        bar.set(0)
        btn = ctk.CTkButton(row, text="Cancel", width=80, height=26, fg_color="#2a3b5c",
                            command=lambda: self._cancel_job(job))
        btn.grid(row=0, column=1, rowspan=3, padx=10, pady=8)
        job.frame, job.bar, job.status_label, job.action_btn = row, bar, lbl, btn

    def _job_progress(self, job: Job, phase: str, pct: float):
        job.status, job.pct = phase, pct
        try:
            job.status_label.configure(text=f"{phase}  {int(pct)}%")
            job.bar.set(pct / 100)
        except Exception:
            pass

    def _job_done(self, job: Job, res: dict):
        job.status, job.pct = "Done", 100
        job.out_path = res["path"]
        self.call_later(self._finished_job, job, f"Done — {res['duration_text']} — {res['path'].name}")

    def _finished_job(self, job: Job, text: str):
        try:
            job.status_label.configure(text=text, text_color="#6fd08a")
            job.bar.set(1)
            job.action_btn.configure(text="Remove", command=lambda: self._remove_job(job))
        except Exception:
            pass
        self._update_overall()
        self.refresh_library()

    def _job_failed(self, job: Job, msg: str):
        job.status, job.error = "Error", msg
        self.call_later(self._failed_job_ui, job, msg)

    def _failed_job_ui(self, job: Job, msg: str):
        try:
            job.status_label.configure(text=f"Error: {msg}", text_color="#e88a8a")
            job.action_btn.configure(text="Retry", fg_color="#c07a2a",
                                     command=lambda: self._retry_job(job))
        except Exception:
            pass
        self._update_overall()

    def _cancelled_job_ui(self, job: Job):
        try:
            job.status_label.configure(text="Cancelled", text_color="#e8c06a")
            job.action_btn.configure(text="Retry", fg_color="#2a3b5c",
                                     command=lambda: self._retry_job(job))
        except Exception:
            pass
        self._update_overall()

    def _cancel_job(self, job: Job):
        if job.status in ("Done", "Error", "Cancelled"):
            self._remove_job(job)
            return
        job.cancel.set()
        if job.status == "Waiting":
            job.status, job.pct = "Cancelled", 0
            self._cancelled_job_ui(job)
        else:
            job.status = "Cancelling..."
            job.status_label.configure(text="Cancelling...")

    def _cancel_all(self):
        for j in list(self.jobs):
            if j.status not in ("Done", "Error", "Cancelled"):
                self._cancel_job(j)

    def _retry_job(self, job: Job):
        d = self._current_drive()
        if not d:
            show_message(self, "No SD card", "Insert the SD card into the reader first.", 420, 150)
            return
        job.cancel = threading.Event()
        job.status, job.pct, job.error = "Waiting", 0.0, ""
        job.status_label.configure(text="Waiting", text_color="#8a94b0")
        job.bar.set(0)
        job.action_btn.configure(text="Cancel", fg_color="#2a3b5c",
                                 command=lambda: self._cancel_job(job))
        self._update_overall()
        if not self.queue_running:
            self.queue_running = True
            threading.Thread(target=self._queue_loop, daemon=True).start()

    def _remove_job(self, job: Job):
        with self.jobs_lock:
            if job in self.jobs:
                self.jobs.remove(job)
        if job.frame:
            job.frame.destroy()
        self._update_overall()

    def _clear_finished(self):
        for j in list(self.jobs):
            if j.status in ("Done", "Error", "Cancelled"):
                self._remove_job(j)

    def _update_overall(self):
        with self.jobs_lock:
            jobs = list(self.jobs)
        done = sum(1 for j in jobs if j.status == "Done")
        failed = sum(1 for j in jobs if j.status == "Error")
        total = len(jobs)
        avg = (sum(j.pct for j in jobs) / (100 * total)) if total else 0
        self.overall_bar.set(avg)
        self.overall_var.set(f"Queue: {done} done, {failed} failed, {total} total")

    def _queue_loop(self):
        while True:
            with self.jobs_lock:
                job = next((j for j in self.jobs if j.status == "Waiting"), None)
            if job is None:
                self.queue_running = False
                self.call_later(self._update_overall)
                return
            job.status = "Starting"
            self.call_later(self._job_progress, job, "Starting", 0)
            d = self._current_drive()
            if not d:
                self.call_later(self._job_failed, job, "Insert the SD card into the reader and retry.")
                continue
            def progress(phase, pct):
                if job.cancel.is_set():
                    raise download.CancelledError()
                self.call_later(self._job_progress, job, phase, pct)
            try:
                res = download.download_song(
                    job.url, job.details, d.root,
                    progress_cb=progress,
                    cancel=job.cancel,
                    normalize=self.norm_var.get(),
                    quality=self.quality_var.get(),
                )
                self.call_later(self._job_done, job, res)
            except download.CancelledError:
                job.status = "Cancelled"
                self.call_later(self._cancelled_job_ui, job)
            except Exception as exc:
                log.exception("Download failed: %s", exc)
                self.call_later(self._job_failed, job, friendly_error(exc))
            self.call_later(self._update_overall)

    # ------------------------- library on card -------------------------
    def refresh_library(self):
        d = self._current_drive()
        if not d:
            self.library_info.configure(text="Insert the SD card into the reader to see songs on it.")
            for w in self.library_frame.winfo_children():
                w.destroy()
            self.call_later(self._refresh_drives)
            return
        self.run_async(lambda: self._read_library(d.root), lambda rows: self.call_later(self._render_library, rows, d))

    def _read_library(self, root: Path):
        out = []
        try:
            for p in drives.list_mp3s(root):
                try:
                    out.append(read_tags(p))
                except Exception as exc:
                    log.warning("Library read error %s: %s", p, exc)
        except OSError as exc:
            log.warning("Card unavailable during library read: %s", exc)
        return out

    def _render_library(self, rows: list[dict], d: drives.DriveInfo):
        for w in self.library_frame.winfo_children():
            w.destroy()
        self.library_info.configure(
            text=f"{len(rows)} songs  •  {drives.fmt_size(d.free)} free")
        if not rows:
            ctk.CTkLabel(self.library_frame, text="No MP3 songs in music\\ on this card yet.",
                         text_color="#8a94b0").pack(pady=30)
        for tags in rows:
            self._add_library_row(tags)

    def _add_library_row(self, tags: dict):
        row = ctk.CTkFrame(self.library_frame, fg_color="#121426", corner_radius=8)
        row.pack(fill="x", padx=2, pady=4)
        row.grid_columnconfigure(1, weight=1)
        cover_lbl = ctk.CTkLabel(row, text="♪", width=52, height=52, fg_color="#1a1c33", corner_radius=6)
        cover_lbl.grid(row=0, column=0, padx=(10, 8), pady=8)
        raw = tags.get("cover")
        if raw:
            try:
                img = Image.open(io.BytesIO(raw)).convert("RGB").resize((52, 52), Image.Resampling.LANCZOS)
                ci = ctk.CTkImage(light_image=img, dark_image=img, size=(52, 52))
                cover_lbl.configure(image=ci, text="")
                self.thumb_refs[str(id(cover_lbl))] = ci
            except Exception:
                pass
        info = ctk.CTkFrame(row, fg_color="transparent")
        info.grid(row=0, column=1, sticky="ew", padx=4, pady=6)
        ctk.CTkButton(info, text=tags["title"], anchor="w", fg_color="transparent", hover_color="#1a1c33",
                      font=ctk.CTkFont(size=13, weight="bold"),
                      command=lambda t=tags: self._edit_card_song(t)).pack(fill="x")
        meta = "  •  ".join(x for x in (tags["artist"], tags["album"], format_duration(tags["duration"]),
                                         drives.fmt_size(tags["size"])) if x)
        ctk.CTkLabel(info, text=meta, font=ctk.CTkFont(size=11), text_color="#8a94b0", anchor="w").pack(fill="x")
        ctk.CTkButton(row, text="Edit details", width=105, height=28,
                      command=lambda t=tags: self._edit_card_song(t)).grid(row=0, column=2, padx=4, pady=8)
        ctk.CTkButton(row, text="Play", width=65, height=28, fg_color="#2a3b5c",
                      command=lambda t=tags: self.run_async(lambda: download.preview_30s(str(t["path"]), is_local=True))
                      ).grid(row=0, column=3, padx=4, pady=8)
        ctk.CTkButton(row, text="Rename", width=80, height=28, fg_color="#2a3b5c",
                      command=lambda t=tags: self._rename_card_song(t)).grid(row=0, column=4, padx=4, pady=8)
        ctk.CTkButton(row, text="Delete", width=70, height=28, fg_color="#7a2a2a",
                      command=lambda t=tags: self._delete_card_song(t)).grid(row=0, column=5, padx=(4, 10), pady=8)

    def _edit_card_song(self, tags: dict):
        self.detail_gen += 1
        self.selected_result = None
        self.editing_path = tags["path"]
        self.details.set_mode("card")
        self.details.set_details(tags, cover_bytes=tags.get("cover"),
                                 status="Editing song on the card. Click 'Save details to file' when done.")

    def _save_card_details(self):
        p = self.editing_path
        if not p or not p.is_file():
            show_message(self, "Card error", "The song file is no longer on the card.", 420, 150)
            return
        d = self.details.get_details()
        try:
            write_tags(p, d["title"], d["artist"], d["album"], d["year"],
                       d["duration"], d.get("cover_bytes") or None)
        except Exception as exc:
            show_message(self, "Could not save tags", str(exc), 460, 180)
            return
        self.details.set_status("Saved tags to the file on the card.")
        self._status(f"Saved details for {d['title']}.")
        self.refresh_library()

    def _choose_new_cover(self):
        from tkinter import filedialog
        path = filedialog.askopenfilename(title="Choose a cover image",
                                          filetypes=[("Images", "*.jpg *.jpeg *.png *.webp")])
        if not path:
            return
        raw = Path(path).read_bytes()
        work = APPDATA_DIR / "tmp" / "chosen_cover.jpg"
        if cover_to_baseline_jpeg(raw, work):
            self.details.set_custom_cover(work.read_bytes())
            self.details.set_status("New cover selected (300x300 baseline JPEG).")
        else:
            show_message(self, "Cover error", "Could not read that image.", 420, 150)

    def _delete_card_song(self, tags: dict):
        p = tags["path"]
        if not ask_yes_no(self, "Delete song", f"Delete '{tags['title']}' from the SD card?\n({p.name})"):
            return
        try:
            p.unlink()
        except Exception as exc:
            show_message(self, "Delete failed", str(exc), 420, 160)
            return
        if self.editing_path == p:
            self.editing_path = None
            self.details.set_details({}, status="Select a result to see its details.")
        self._status("Song deleted from the card.")
        self.refresh_library()
        self._refresh_drives()

    def _rename_card_song(self, tags: dict):
        p = tags["path"]
        new_name = ask_text(self, "Rename file", "New file name (letters, digits, spaces, dash, underscore):", p.stem)
        if not new_name or new_name == p.stem:
            return
        safe = safe_filename(tags["artist"], new_name) if " - " not in new_name else safe_filename(
            new_name.split(" - ", 1)[0], new_name.split(" - ", 1)[1])
        if len("/music/" + safe) > PATH_LIMIT:
            show_message(self, "Name too long", f"The full path must be {PATH_LIMIT} characters or less.", 440, 150)
            return
        target = p.parent / safe
        if target.exists() and target != p:
            show_message(self, "Already exists", f"A file named {safe} already exists.", 440, 150)
            return
        try:
            p.rename(target)
        except Exception as exc:
            show_message(self, "Rename failed", str(exc), 440, 160)
            return
        self._status(f"Renamed to {safe}.")
        self.refresh_library()

    # ------------------------- settings & updates -------------------------
    def _save_settings(self):
        self.settings.quality = self.quality_var.get()
        self.settings.normalize_volume = self.norm_var.get()
        self.settings.album_cover_auto = self.lookup_settings_var.get()
        self.settings.lookup_album = self.lookup_settings_var.get()
        self.settings.source = self.source_var.get()
        save_settings(self.settings)

    def _sync_lookup(self):
        self._save_settings()
        self.details.album_cover_var.set(self.lookup_settings_var.get())
        if self.lookup_settings_var.get() and self.selected_result and not self.details._album_cover_raw:
            self._start_album_cover_lookup(self.detail_gen,
                                           self.details.artist_var.get() or self.selected_result.channel,
                                           self.details.title_var.get() or self.selected_result.title)

    def _manual_update(self):
        self.update_btn.grid_remove()
        self.loading_var.set("Updating yt-dlp...")
        self.run_async(yt_dlp_update.install_latest,
                       lambda v: (self.version_var.set(f"yt-dlp {v} (updated)"),
                                  self.loading_var.set(""),
                                  self._status(f"Updated downloader to yt-dlp {v}.")),
                       lambda e: (self.loading_var.set(""),
                                  self._show_error(f"Update failed: {friendly_error(e)}")))


def main():
    app = App()
    app.mainloop()
